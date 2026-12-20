#!/usr/bin/env python3
"""MineDS relay with an optional remote block-state worker."""

import argparse
import socket
import struct
import threading
from dataclasses import dataclass, field

try:
    from .distributed import DistributedBlockStoreClient, DistributedBlockWorkerServer
except ImportError:
    from distributed import DistributedBlockStoreClient, DistributedBlockWorkerServer

CLIENT_HELLO = 0x01
CLIENT_PLAYER = 0x02
CLIENT_BLOCK = 0x03
SERVER_WELCOME = 0x81
SERVER_PLAYER = 0x82
SERVER_BLOCK = 0x83
SERVER_PLAYER_LEFT = 0x84

WORKER_SNAPSHOT = 0x01
WORKER_SET_BLOCK = 0x02
WORKER_SNAPSHOT_RESULT = 0x81
WORKER_SET_BLOCK_RESULT = 0x82
MAX_WORKER_MESSAGE = 1_000_000

CLIENT_PACKET_LENGTHS = {
    CLIENT_HELLO: 1,
    CLIENT_PLAYER: 7,
    CLIENT_BLOCK: 5,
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
            if x >= 16 or y >= 128 or z >= 16:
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
                elif len(request) == 5 and request[0] == WORKER_SET_BLOCK:
                    x, y, z, block = request[1:]
                    accepted = x < 16 and y < 128 and z < 16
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


class RelayServer:
    def __init__(self, host="0.0.0.0", port=4242, max_players=8,
                 blocks_host=None, blocks_port=4243, position_interval=5):
        self.host = host
        self.port = port
        self.max_players = max(1, min(max_players, 8))
        self._lock = threading.Lock()
        self._clients = {}
        self._positions = {}
        self._blocks = {}
        self._blocks_host = blocks_host
        self._blocks_port = blocks_port
        self._position_interval = max(0.1, position_interval)
        self._block_store = None
        self._listener = None
        self._stopping = threading.Event()
        self.ready = threading.Event()
        self.address = None

    def serve_forever(self):
        if self._blocks_host:
            self._block_store = DistributedBlockStoreClient(self._blocks_host, self._blocks_port)
            try:
                self._blocks = self._block_store.snapshot()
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
                    for player_id, (x, y, z) in positions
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
            initial_packets.extend(
                struct.pack("<BBhhh", SERVER_PLAYER, existing_id, *position)
                for existing_id, position in sorted(self._positions.items())
            )
            initial_packets.extend(
                bytes((SERVER_BLOCK, *block))
                for block in self._blocks.values()
            )
        try:
            for packet in initial_packets:
                connection.sendall(packet)
        finally:
            peer.send_lock.release()
        print(f"Player {player_id} connected from {address[0]}:{address[1]}", flush=True)
        return peer

    def _unregister(self, peer):
        with self._lock:
            if self._clients.get(peer.player_id) is not peer:
                return
            del self._clients[peer.player_id]
            self._positions.pop(peer.player_id, None)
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
            position = struct.unpack_from("<hhh", packet, 1)
            update = struct.pack("<BBhhh", SERVER_PLAYER, peer.player_id, *position)
            with self._lock:
                if self._clients.get(peer.player_id) is not peer:
                    return
                self._positions[peer.player_id] = position
                recipients = [client for client in self._clients.values() if client is not peer]
            self._broadcast_to(recipients, update)
        elif packet_type == CLIENT_BLOCK:
            x, y, z, block = packet[1:]
            if x >= 16 or y >= 128 or z >= 16:
                return
            if self._block_store is not None:
                fallback = False
                try:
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
                    print(
                        f"EVENTO DE BLOCO (coordenador): {action} em ({x}, {y}, {z})",
                        flush=True,
                    )
            update = bytes((SERVER_BLOCK, x, y, z, block))
            with self._lock:
                if self._clients.get(peer.player_id) is not peer:
                    return
                self._blocks[(x, y, z)] = (x, y, z, block)
                recipients = [client for client in self._clients.values() if client is not peer]
            self._broadcast_to(recipients, update)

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
