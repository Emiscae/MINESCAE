#!/usr/bin/env python3
"""MineDS relay with an optional remote block-state worker."""

import argparse
import ctypes
import hashlib
import os
import socket
import struct
import subprocess
import tempfile
import threading
import time
from collections import OrderedDict
from dataclasses import dataclass, field

try:
    from .distributed import DistributedBlockStoreClient, DistributedBlockWorkerServer
except ImportError:
    from distributed import DistributedBlockStoreClient, DistributedBlockWorkerServer

CLIENT_HELLO = 0x01
CLIENT_PLAYER = 0x02
CLIENT_BLOCK = 0x03
CLIENT_WORLD_BLOCK = 0x04
CLIENT_WORLD_READY = 0x05
CLIENT_CHUNK_REQUEST = 0x06
SERVER_WELCOME = 0x81
SERVER_PLAYER = 0x82
SERVER_BLOCK = 0x83
SERVER_PLAYER_LEFT = 0x84
SERVER_WORLD_BLOCK = 0x85
SERVER_CHUNK_DATA = 0x86

CHUNK_SIZE = 16
CHUNK_HEIGHT = 128
CHUNK_BYTES = CHUNK_SIZE * CHUNK_HEIGHT * CHUNK_SIZE
CHUNK_SEGMENT_BYTES = 256
CLIENT_SKIN = 0x07
SERVER_SKIN = 0x87
SKIN_SEGMENT_BYTES = 128
SKIN_SEGMENTS = 64 * 32 * 2 // SKIN_SEGMENT_BYTES
WORLD_SEED = 64315

WORKER_SNAPSHOT = 0x01
WORKER_SET_BLOCK = 0x02
WORKER_SNAPSHOT_RESULT = 0x81
WORKER_SET_BLOCK_RESULT = 0x82
WORKER_WORLD_SNAPSHOT = 0x03
WORKER_WORLD_SET = 0x04
WORKER_WORLD_SNAPSHOT_RESULT = 0x83
WORKER_WORLD_SET_RESULT = 0x84
MAX_WORKER_MESSAGE = 1_000_000

CLIENT_PACKET_LENGTHS = {
    CLIENT_HELLO: 1,
    CLIENT_PLAYER: 9,          # x, y, z, yaw (0..255 = volta), pitch (graus)
    CLIENT_BLOCK: 5,
    CLIENT_WORLD_BLOCK: 7,
    CLIENT_WORLD_READY: 1,
    CLIENT_CHUNK_REQUEST: 5,
    CLIENT_SKIN: 2 + SKIN_SEGMENT_BYTES,     # número do trecho + dados
}


def extract_packets(buffer):
    packets = []
    offset = 0
    while offset < len(buffer):
        packet_type = buffer[offset]
        packet_length = CLIENT_PACKET_LENGTHS.get(packet_type)
        if packet_length is None:
            raise ValueError(f"unknown client packet type: {packet_type:#x}")
        if len(buffer) - offset < packet_length:
            break
        packets.append(bytes(buffer[offset:offset + packet_length]))
        offset += packet_length
    return packets, bytearray(buffer[offset:])


def _recv_exact(connection, length):
    chunks = bytearray()
    while len(chunks) < length:
        data = connection.recv(length - len(chunks))
        if not data:
            raise EOFError("connection closed")
        chunks.extend(data)
    return bytes(chunks)


def _send_worker_message(connection, payload):
    if len(payload) > MAX_WORKER_MESSAGE:
        raise ValueError("worker message is too large")
    connection.sendall(struct.pack("!I", len(payload)) + payload)


def _recv_worker_message(connection):
    length = struct.unpack("!I", _recv_exact(connection, 4))[0]
    if length == 0 or length > MAX_WORKER_MESSAGE:
        raise ValueError("invalid worker message length")
    return _recv_exact(connection, length)


WATER_GET = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int)
WATER_SET = ctypes.CFUNCTYPE(None, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int)
WATER_DELAY = 0.25
LAVA_DELAY = 1.5


class HostChunkGenerator:
    def __init__(self, seed=WORLD_SEED):
        self.seed = seed
        self._lock = threading.Lock()
        self._library = None

    def _load_library(self):
        if self._library is not None:
            return self._library
        root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        sources = [
            os.path.join(root, "server", "chunk_generator.cpp"),
            os.path.join(root, "source", "chunk.cpp"),
            os.path.join(root, "source", "biome.cpp"),
            os.path.join(root, "source", "noise.cpp"),
            os.path.join(root, "source", "populate.cpp"),
            os.path.join(root, "source", "water.cpp"),
        ]
        build_inputs = sources + [
            os.path.join(root, "include", "chunk.h"),
            os.path.join(root, "include", "biome.h"),
            os.path.join(root, "include", "noise.h"),
            os.path.join(root, "include", "blocks.h"),
            os.path.join(root, "include", "water.h"),
            os.path.join(root, "source", "terrain.h"),
        ]
        digest = hashlib.sha256()
        for path in build_inputs:
            with open(path, "rb") as source:
                digest.update(source.read())
        library_path = os.path.join(tempfile.gettempdir(), f"mineds-chunks-{digest.hexdigest()[:16]}.so")
        if not os.path.exists(library_path):
            output_fd, temporary_library = tempfile.mkstemp(prefix="mineds-chunks-", suffix=".so")
            os.close(output_fd)
            command = [
                "g++", "-std=c++11", "-O2", "-shared", "-fPIC",
                f"-I{os.path.join(root, 'include')}",
                f"-I{os.path.join(root, 'source')}",
                *sources, "-o", temporary_library,
            ]
            try:
                subprocess.run(command, check=True, capture_output=True, text=True)
                os.replace(temporary_library, library_path)
            finally:
                if os.path.exists(temporary_library):
                    os.unlink(temporary_library)
        library = ctypes.CDLL(library_path)
        library.mineds_chunk_init.argtypes = [ctypes.c_uint64]
        library.mineds_chunk_init.restype = None
        library.mineds_generate_chunk.argtypes = [
            ctypes.c_int, ctypes.c_int, ctypes.POINTER(ctypes.c_uint8),
        ]
        library.mineds_generate_chunk.restype = None
        library.mineds_water_tick.argtypes = [
            ctypes.c_int, ctypes.c_int, ctypes.c_int, WATER_GET, WATER_SET,
        ]
        library.mineds_water_tick.restype = None
        library.mineds_chunk_init(self.seed)
        self._library = library
        return library

    def water_tick(self, x, y, z, get, set_block):
        with self._lock:
            library = self._load_library()
        library.mineds_water_tick(x, y, z, WATER_GET(get), WATER_SET(set_block))

    def generate(self, chunk_x, chunk_z):
        with self._lock:
            library = self._load_library()
            output = (ctypes.c_uint8 * CHUNK_BYTES)()
            library.mineds_generate_chunk(chunk_x, chunk_z, output)
            return bytes(output)


class BlockStoreClient:
    def __init__(self, host, port):
        self.host = host
        self.port = port
        self.connection = socket.create_connection((host, port), timeout=10)
        self._lock = threading.Lock()

    def _request(self, payload):
        with self._lock:
            _send_worker_message(self.connection, payload)
            return _recv_worker_message(self.connection)

    def snapshot(self):
        response = self._request(bytes((WORKER_SNAPSHOT,)))
        if len(response) < 3 or response[0] != WORKER_SNAPSHOT_RESULT:
            raise ValueError("invalid block worker snapshot response")
        count = struct.unpack_from("<H", response, 1)[0]
        if len(response) != 3 + count * 4:
            raise ValueError("invalid block worker snapshot size")
        blocks = {}
        for offset in range(3, len(response), 4):
            x, y, z, block = response[offset:offset + 4]
            if x >= 16 or y >= CHUNK_HEIGHT or z >= 16:
                raise ValueError("block worker returned an out-of-range block")
            blocks[(x, y, z)] = (x, y, z, block)
        return blocks

    def set_block(self, block):
        response = self._request(bytes((WORKER_SET_BLOCK, *block)))
        if len(response) != 6 or response[0] != WORKER_SET_BLOCK_RESULT:
            raise ValueError("invalid block worker update response")
        if response[1] != 1:
            return None
        return tuple(response[2:])

    def snapshot_world(self):
        response = self._request(bytes((WORKER_WORLD_SNAPSHOT,)))
        if len(response) < 3 or response[0] != WORKER_WORLD_SNAPSHOT_RESULT:
            raise ValueError("invalid global block worker snapshot response")
        count = struct.unpack_from("<H", response, 1)[0]
        if len(response) != 3 + count * 6:
            raise ValueError("invalid global block worker snapshot size")
        blocks = {}
        for offset in range(3, len(response), 6):
            x, y, z, block = struct.unpack_from("<hBhB", response, offset)
            blocks[(x, y, z)] = (x, y, z, block)
        return blocks

    def set_block_world(self, block):
        x, y, z, block_type = block
        response = self._request(
            bytes((WORKER_WORLD_SET,)) + struct.pack("<hBhB", x, y, z, block_type)
        )
        if len(response) != 8 or response[0] != WORKER_WORLD_SET_RESULT:
            raise ValueError("invalid global block worker update response")
        if response[1] != 1:
            return None
        return struct.unpack_from("<hBhB", response, 2)

    def close(self):
        try:
            self.connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        self.connection.close()


class BlockWorkerServer:
    def __init__(self, host="0.0.0.0", port=4243):
        self.host = host
        self.port = port
        self._blocks = {}
        self._lock = threading.Lock()
        self._listener = None
        self._stopping = threading.Event()

    def serve_forever(self):
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind((self.host, self.port))
        listener.listen(4)
        listener.settimeout(0.5)
        self._listener = listener
        address = listener.getsockname()
        print(f"MineDS block worker listening on {address[0]}:{address[1]}", flush=True)
        try:
            while not self._stopping.is_set():
                try:
                    connection, address = listener.accept()
                except socket.timeout:
                    continue
                except OSError:
                    if self._stopping.is_set():
                        break
                    raise
                connection.settimeout(None)
                threading.Thread(
                    target=self._handle_connection,
                    args=(connection, address),
                    daemon=True,
                ).start()
        finally:
            listener.close()

    def stop(self):
        self._stopping.set()
        if self._listener is not None:
            self._listener.close()

    def _handle_connection(self, connection, address):
        print(f"Coordinator connected from {address[0]}:{address[1]}", flush=True)
        try:
            while not self._stopping.is_set():
                request = _recv_worker_message(connection)
                if request == bytes((WORKER_SNAPSHOT,)):
                    with self._lock:
                        blocks = list(self._blocks.values())
                    payload = bytearray((WORKER_SNAPSHOT_RESULT,))
                    payload.extend(struct.pack("<H", len(blocks)))
                    for block in blocks:
                        payload.extend(block)
                    _send_worker_message(connection, payload)
                elif request == bytes((WORKER_WORLD_SNAPSHOT,)):
                    with self._lock:
                        blocks = list(self._blocks.values())
                    payload = bytearray((WORKER_WORLD_SNAPSHOT_RESULT,))
                    payload.extend(struct.pack("<H", len(blocks)))
                    for x, y, z, block in blocks:
                        payload.extend(struct.pack("<hBhB", x, y, z, block))
                    _send_worker_message(connection, payload)
                elif len(request) == 5 and request[0] == WORKER_SET_BLOCK:
                    x, y, z, block = request[1:]
                    accepted = x < 16 and y < CHUNK_HEIGHT and z < 16
                    if accepted:
                        with self._lock:
                            self._blocks[(x, y, z)] = (x, y, z, block)
                        if block == 0:
                            print(
                                f"EVENTO DE BLOCO: quebrado em ({x}, {y}, {z})",
                                flush=True,
                            )
                        else:
                            print(
                                f"EVENTO DE BLOCO: colocado tipo {block} em ({x}, {y}, {z})",
                                flush=True,
                            )
                    else:
                        print(
                            f"EVENTO DE BLOCO REJEITADO: tipo {block} em ({x}, {y}, {z})",
                            flush=True,
                        )
                    response = bytes((WORKER_SET_BLOCK_RESULT, int(accepted), x, y, z, block))
                    _send_worker_message(connection, response)
                elif len(request) == 7 and request[0] == WORKER_WORLD_SET:
                    x, y, z, block = struct.unpack_from("<hBhB", request, 1)
                    accepted = 0 <= y < CHUNK_HEIGHT
                    if accepted:
                        with self._lock:
                            self._blocks[(x, y, z)] = (x, y, z, block)
                    response = bytes((WORKER_WORLD_SET_RESULT, int(accepted))) + struct.pack(
                        "<hBhB", x, y, z, block
                    )
                    _send_worker_message(connection, response)
                else:
                    raise ValueError("invalid worker request")
        except (EOFError, OSError, ValueError) as error:
            if not self._stopping.is_set():
                print(f"Coordinator connection ended: {error}", flush=True)
        finally:
            connection.close()


@dataclass
class Peer:
    player_id: int
    connection: socket.socket
    address: tuple
    send_lock: threading.Lock = field(default_factory=threading.Lock)
    ready: bool = False
    world_protocol: bool = False


class RelayServer:
    def __init__(self, host="0.0.0.0", port=4242, max_players=8,
                 blocks_host=None, blocks_port=4243, position_interval=5,
                 seed=WORLD_SEED):
        self.host = host
        self.port = port
        self.max_players = max(1, min(max_players, 8))
        self._lock = threading.Lock()
        self._clients = {}
        self._positions = {}
        self._skins = {}          # id -> pacotes prontos da skin
        self._blocks = {}
        self._blocks_host = blocks_host
        self._blocks_port = blocks_port
        self._position_interval = max(0.1, position_interval)
        self.seed = seed
        self._chunk_generator = HostChunkGenerator(seed)
        self._generated_chunks = OrderedDict()
        self._chunk_cache_lock = threading.Lock()
        self._block_store = None
        self._water_queue = OrderedDict()  # (x, y, z) -> horário do próximo passo
        self._lava_queue = OrderedDict()
        self._water_lock = threading.RLock()
        self._listener = None
        self._stopping = threading.Event()
        self.ready = threading.Event()
        self.address = None

    def serve_forever(self):
        if self._blocks_host:
            self._block_store = DistributedBlockStoreClient(self._blocks_host, self._blocks_port)
            try:
                self._blocks = self._block_store.snapshot_world()
            except (EOFError, OSError, ValueError) as error:
                self._blocks = {}
                print(f"Block worker unavailable at startup; coordinator is retrying: {error}", flush=True)
            print(
                f"Using block worker at {self._blocks_host}:{self._blocks_port}",
                flush=True,
            )

        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind((self.host, self.port))
        listener.listen(self.max_players)
        listener.settimeout(0.5)
        self._listener = listener
        self.address = listener.getsockname()
        self.ready.set()
        print(f"MineDS server listening on {self.address[0]}:{self.address[1]}", flush=True)
        threading.Thread(target=self._report_positions, daemon=True).start()
        threading.Thread(target=self._run_water, daemon=True).start()

        try:
            while not self._stopping.is_set():
                try:
                    connection, address = listener.accept()
                except socket.timeout:
                    continue
                except OSError:
                    if self._stopping.is_set():
                        break
                    raise
                connection.settimeout(30)
                threading.Thread(
                    target=self._handle_connection,
                    args=(connection, address),
                    daemon=True,
                ).start()
        finally:
            listener.close()
            if self._block_store is not None:
                self._block_store.close()

    def stop(self):
        self._stopping.set()
        if self._listener is not None:
            self._listener.close()
        with self._lock:
            peers = list(self._clients.values())
        for peer in peers:
            try:
                peer.connection.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            peer.connection.close()

    def _report_positions(self):
        while not self._stopping.wait(self._position_interval):
            with self._lock:
                positions = sorted(self._positions.items())
            if positions:
                formatted = ", ".join(
                    f"jogador {player_id}: ({x / 100:.2f}, {y / 100:.2f}, {z / 100:.2f})"
                    for player_id, (x, y, z, *_) in positions
                )
                print(
                    f"Posições dos jogadores: {formatted}",
                    flush=True,
                )
            else:
                print("Nenhum jogador com posição registrada", flush=True)

    def _register(self, connection, address):
        with self._lock:
            player_id = next(
                (candidate for candidate in range(1, self.max_players + 1)
                 if candidate not in self._clients),
                None,
            )
            if player_id is None:
                return None

            peer = Peer(player_id, connection, address)
            peer.send_lock.acquire()
            self._clients[player_id] = peer
            initial_packets = [bytes((SERVER_WELCOME, player_id))]
        try:
            for packet in initial_packets:
                connection.sendall(packet)
        finally:
            peer.send_lock.release()
        print(f"Player {player_id} connected from {address[0]}:{address[1]}", flush=True)
        return peer

    def _ready_peer(self, peer, world_protocol):
        with self._lock:
            if self._clients.get(peer.player_id) is not peer or peer.ready:
                return
            peer.ready = True
            peer.world_protocol = world_protocol
            peer.send_lock.acquire()
            packets = [
                struct.pack("<BBhhhBb", SERVER_PLAYER, existing_id, *position)
                for existing_id, position in sorted(self._positions.items())
                if existing_id != peer.player_id
            ]
            packets += [skin for existing_id, skin in sorted(self._skins.items())
                        if existing_id != peer.player_id]
            for x, y, z, block in self._blocks.values():
                if world_protocol:
                    packets.append(bytes((SERVER_WORLD_BLOCK,)) + struct.pack("<hBhB", x, y, z, block))
                elif 0 <= x < 16 and 0 <= z < 16:
                    packets.append(bytes((SERVER_BLOCK, x, y, z, block)))
        try:
            for packet in packets:
                peer.connection.sendall(packet)
        finally:
            peer.send_lock.release()

    def _unregister(self, peer):
        with self._lock:
            if self._clients.get(peer.player_id) is not peer:
                return
            del self._clients[peer.player_id]
            self._positions.pop(peer.player_id, None)
            self._skins.pop(peer.player_id, None)
            recipients = list(self._clients.values())
        packet = bytes((SERVER_PLAYER_LEFT, peer.player_id))
        self._broadcast_to(recipients, packet)
        print(f"Player {peer.player_id} disconnected", flush=True)

    def _broadcast_to(self, peers, packet):
        for peer in peers:
            try:
                with peer.send_lock:
                    peer.connection.sendall(packet)
            except OSError:
                try:
                    peer.connection.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass

    def _handle_packet(self, peer, packet):
        packet_type = packet[0]
        if packet_type == CLIENT_PLAYER:
            position = struct.unpack_from("<hhhBb", packet, 1)
            update = struct.pack("<BBhhhBb", SERVER_PLAYER, peer.player_id, *position)
            with self._lock:
                if self._clients.get(peer.player_id) is not peer:
                    return
                self._positions[peer.player_id] = position
                recipients = [client for client in self._clients.values() if client is not peer and client.ready]
            self._broadcast_to(recipients, update)
        elif packet_type == CLIENT_BLOCK:
            x, y, z, block = packet[1:]
            if x >= 16 or y >= CHUNK_HEIGHT or z >= 16:
                return
            self._handle_block_edit(peer, x, y, z, block, world_protocol=False)
        elif packet_type == CLIENT_WORLD_BLOCK:
            x, y, z, block = struct.unpack_from("<hBhB", packet, 1)
            if y >= CHUNK_HEIGHT:
                return
            self._handle_block_edit(peer, x, y, z, block, world_protocol=True)
        elif packet_type == CLIENT_WORLD_READY:
            self._ready_peer(peer, True)
        elif packet_type == CLIENT_SKIN:
            self._handle_skin(peer, packet[1], bytes(packet[2:]))
        elif packet_type == CLIENT_CHUNK_REQUEST:
            chunk_x, chunk_z = struct.unpack_from("<hh", packet, 1)
            peer.world_protocol = True
            self._send_chunk(peer, chunk_x, chunk_z)

    def _handle_skin(self, peer, segment, data):
        """Junta a skin de um jogador; completa, repassa aos outros. Só fica na memória."""
        with self._lock:
            if self._clients.get(peer.player_id) is not peer:
                return
            if segment == 0:
                peer.skin_upload = bytearray()
            upload = getattr(peer, "skin_upload", None)
            if upload is None or segment != len(upload) // SKIN_SEGMENT_BYTES:
                return
            upload += data
            if segment != SKIN_SEGMENTS - 1:
                return
            packets = self._skin_packets(peer.player_id, bytes(upload))
            self._skins[peer.player_id] = packets
            peer.skin_upload = None
            recipients = [client for client in self._clients.values() if client is not peer and client.ready]
        self._broadcast_to(recipients, packets)

    @staticmethod
    def _skin_packets(player_id, skin):
        return b"".join(
            bytes((SERVER_SKIN, player_id, i)) + skin[i * SKIN_SEGMENT_BYTES:(i + 1) * SKIN_SEGMENT_BYTES]
            for i in range(SKIN_SEGMENTS))

    def _chunk_blocks(self, key):
        """Terreno gerado (sem edições), com cache."""
        with self._chunk_cache_lock:
            blocks = self._generated_chunks.get(key)
            if blocks is None:
                blocks = self._chunk_generator.generate(*key)
                self._generated_chunks[key] = blocks
                if len(self._generated_chunks) > 64:
                    self._generated_chunks.popitem(last=False)
            else:
                self._generated_chunks.move_to_end(key)
            return blocks

    def _get_block(self, x, y, z):
        if not (0 <= y < CHUNK_HEIGHT and -32768 <= x <= 32767 and -32768 <= z <= 32767):
            return -1
        with self._lock:
            edit = self._blocks.get((x, y, z))
        if edit is not None:
            return edit[3]
        blocks = self._chunk_blocks((x >> 4, z >> 4))
        return blocks[((x & 15) * CHUNK_HEIGHT + y) * CHUNK_SIZE + (z & 15)]

    def _schedule_water(self, x, y, z):
        """Uma mudança em (x, y, z) acorda o bloco e os 6 vizinhos."""
        due = time.monotonic() + WATER_DELAY
        with self._water_lock:
            for dx, dy, dz in ((0, 0, 0), (-1, 0, 0), (1, 0, 0), (0, -1, 0),
                               (0, 1, 0), (0, 0, -1), (0, 0, 1)):
                self._water_queue.setdefault((x + dx, y + dy, z + dz), due)

    def water_step(self, now):
        changes = []

        def set_block(x, y, z, block):
            with self._lock:
                self._blocks[(x, y, z)] = (x, y, z, block)
            changes.append((x, y, z, block))
            self._schedule_water(x, y, z)

        with self._water_lock:
            for queue, is_lava in ((self._water_queue, False), (self._lava_queue, True)):
                for _ in range(256):
                    if not queue:
                        break
                    position, due = next(iter(queue.items()))
                    if due > now:
                        break
                    del queue[position]
                    block = self._get_block(*position)
                    lava = block == 41 or 208 <= block <= 215
                    if is_lava and lava or not is_lava and (block == 9 or 200 <= block <= 207):
                        self._chunk_generator.water_tick(*position, self._get_block, set_block)
                    elif lava and not is_lava:     # a lava é mais lenta: vai para a fila dela
                        self._lava_queue.setdefault(position, due - WATER_DELAY + LAVA_DELAY)

        if changes:
            with self._lock:
                peers = [peer for peer in self._clients.values() if peer.ready and peer.world_protocol]
                # Envia o valor mais novo, caso um jogador tenha editado nesse meio tempo.
                latest = [self._blocks[change[:3]] for change in changes]
            data = b"".join(bytes((SERVER_WORLD_BLOCK,)) + struct.pack("<hBhB", *edit) for edit in latest)
            self._broadcast_to(peers, data)
        for change in changes:
            if self._block_store is not None:
                try:
                    self._block_store.set_block_world(change)
                except (EOFError, OSError, ValueError) as error:
                    print(f"Block worker request failed: {error}", flush=True)

    def _run_water(self):
        while not self._stopping.wait(0.05):
            try:
                self.water_step(time.monotonic())
            except (OSError, subprocess.CalledProcessError) as error:
                print(f"Water simulation failed: {error}", flush=True)

    def _send_chunk(self, peer, chunk_x, chunk_z):
        blocks = bytearray(self._chunk_blocks((chunk_x, chunk_z)))

        with self._lock:
            edits = [edit for edit in self._blocks.values()
                     if (edit[0] >> 4) == chunk_x and (edit[2] >> 4) == chunk_z]
        for x, y, z, block in edits:
            blocks[((x & 15) * CHUNK_HEIGHT + y) * CHUNK_SIZE + (z & 15)] = block

        with peer.send_lock:
            for segment in range(CHUNK_BYTES // CHUNK_SEGMENT_BYTES):
                start = segment * CHUNK_SEGMENT_BYTES
                packet = (
                    bytes((SERVER_CHUNK_DATA,))
                    + struct.pack("<hhB", chunk_x, chunk_z, segment)
                    + blocks[start:start + CHUNK_SEGMENT_BYTES]
                )
                peer.connection.sendall(packet)

    def _handle_block_edit(self, peer, x, y, z, block, world_protocol):
        if not peer.ready:
            if peer.connection is not None:
                self._ready_peer(peer, world_protocol)
        if self._block_store is not None:
            fallback = False
            try:
                if world_protocol or not hasattr(self._block_store, "set_block"):
                    result = self._block_store.set_block_world((x, y, z, block))
                else:
                    result = self._block_store.set_block((x, y, z, block))
            except (EOFError, OSError, ValueError) as error:
                print(f"Block worker request failed: {error}", flush=True)
                print("Coordinator is applying this block edit locally", flush=True)
                result = (x, y, z, block)
                fallback = True
            if result is None:
                return
            x, y, z, block = result
            if fallback:
                action = "quebrado" if block == 0 else f"colocado tipo {block}"
                print(f"EVENTO DE BLOCO (coordenador): {action} em ({x}, {y}, {z})", flush=True)
        update = bytes((SERVER_WORLD_BLOCK,)) + struct.pack("<hBhB", x, y, z, block)
        legacy_update = bytes((SERVER_BLOCK, x, y, z, block)) if 0 <= x < 16 and 0 <= z < 16 else None
        with self._lock:
            if self._clients.get(peer.player_id) is not peer:
                return
            self._blocks[(x, y, z)] = (x, y, z, block)
            recipients = [client for client in self._clients.values() if client is not peer and client.ready]
        self._schedule_water(x, y, z)
        for recipient in recipients:
            packet = update if recipient.world_protocol else legacy_update
            if packet is not None:
                self._broadcast_to([recipient], packet)

    def _handle_connection(self, connection, address):
        peer = None
        try:
            hello = connection.recv(1)

            if hello != bytes((CLIENT_HELLO,)):
                received = hello.hex() if hello else "EOF (conexão encerrada)"
                print(
                    f"Rejected connection from {address[0]}:{address[1]}: "
                    f"invalid hello (received={received})",
                    flush=True
                )
                return
            peer = self._register(connection, address)
            if peer is None:
                connection.sendall(bytes((SERVER_WELCOME, 0)))
                print(f"Rejected connection from {address[0]}:{address[1]}: server full", flush=True)
                return

            buffer = bytearray()
            while not self._stopping.is_set():
                data = connection.recv(4096)
                if not data:
                    print(f"Player {peer.player_id} closed the TCP connection", flush=True)
                    break
                buffer.extend(data)
                packets, buffer = extract_packets(buffer)
                for packet in packets:
                    if (packet[0] == CLIENT_PLAYER and not peer.ready and
                            not peer.world_protocol):
                        self._ready_peer(peer, False)
                    elif packet[0] == CLIENT_BLOCK and not peer.ready:
                        self._ready_peer(peer, False)
                    elif packet[0] == CLIENT_WORLD_BLOCK and not peer.ready:
                        self._ready_peer(peer, True)
                    if packet[0] != CLIENT_HELLO:
                        self._handle_packet(peer, packet)
        except socket.timeout:
            if peer is not None:
                print(f"Player {peer.player_id} timed out", flush=True)
        except ValueError as error:
            if peer is not None:
                print(f"Player {peer.player_id} sent an invalid packet: {error}", flush=True)
        except OSError as error:
            if peer is not None:
                print(f"Player {peer.player_id} socket error: {error}", flush=True)
        finally:
            if peer is not None:
                self._unregister(peer)
            connection.close()


def main():
    parser = argparse.ArgumentParser(description="MineDS multiplayer server and block worker")
    parser.add_argument("--role", choices=("coordinator", "blocks"), default="coordinator")
    parser.add_argument("--host", default="0.0.0.0", help="interface to listen on")
    parser.add_argument("--port", type=int, default=4242, help="TCP port for MineDS clients")
    parser.add_argument("--max-players", type=int, default=8, help="maximum clients (1-8)")
    parser.add_argument(
        "--blocks-host",
        default="192.168.1.104",
        help="IP/hostname of the remote block worker (default: 192.168.1.104)",
    )
    parser.add_argument("--blocks-port", type=int, default=4243, help="TCP port of the block worker")
    parser.add_argument(
        "--position-interval",
        type=float,
        default=5,
        help="seconds between player position reports",
    )
    parser.add_argument("--worker-role", choices=("leader", "replica"), default="leader")
    parser.add_argument("--worker-id", default="worker-1", help="unique distributed node identifier")
    parser.add_argument("--database", default="worker.sqlite3", help="worker SQLite database path")
    parser.add_argument("--replica", action="append", default=[], metavar="HOST:PORT",
                        help="replica address; repeat for every required replica")
    parser.add_argument("--leader-host", default="127.0.0.1")
    parser.add_argument("--leader-port", type=int, default=4243)
    parser.add_argument("--worker-timeout", type=float, default=3.0)
    args = parser.parse_args()

    if args.role == "blocks":
        worker = DistributedBlockWorkerServer(
            args.host, args.blocks_port,
            node_id=args.worker_id,
            role=args.worker_role,
            db_path=args.database,
            replicas=args.replica,
            leader_host=args.leader_host,
            leader_port=args.leader_port,
            timeout=args.worker_timeout,
        )
        try:
            worker.serve_forever()
        except KeyboardInterrupt:
            print("\nStopping block worker", flush=True)
        finally:
            worker.stop()
        return

    server = RelayServer(
        args.host,
        args.port,
        args.max_players,
        blocks_host=args.blocks_host,
        blocks_port=args.blocks_port,
        position_interval=args.position_interval,
    )
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nStopping MineDS server", flush=True)
    finally:
        server.stop()


if __name__ == "__main__":
    main()
