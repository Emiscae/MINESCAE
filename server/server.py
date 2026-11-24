#!/usr/bin/env python3
"""TCP relay server for the MineDS Nintendo DS client."""

import argparse
import socket
import struct
import threading
from dataclasses import dataclass, field

CLIENT_HELLO = 0x01
CLIENT_PLAYER = 0x02
CLIENT_BLOCK = 0x03
SERVER_WELCOME = 0x81
SERVER_PLAYER = 0x82
SERVER_BLOCK = 0x83
SERVER_PLAYER_LEFT = 0x84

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


@dataclass
class Peer:
    player_id: int
    connection: socket.socket
    address: tuple
    send_lock: threading.Lock = field(default_factory=threading.Lock)


class RelayServer:
    def __init__(self, host="0.0.0.0", port=4242, max_players=8):
        self.host = host
        self.port = port
        self.max_players = max(1, min(max_players, 8))
        self._lock = threading.Lock()
        self._clients = {}
        self._positions = {}
        self._blocks = {}
        self._listener = None
        self._stopping = threading.Event()
        self.ready = threading.Event()
        self.address = None

    def serve_forever(self):
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind((self.host, self.port))
        listener.listen(self.max_players)
        listener.settimeout(0.5)
        self._listener = listener
        self.address = listener.getsockname()
        self.ready.set()
        print(f"MineDS server listening on {self.address[0]}:{self.address[1]}", flush=True)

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
            if connection.recv(1) != bytes((CLIENT_HELLO,)):
                print(f"Rejected connection from {address[0]}:{address[1]}: invalid hello", flush=True)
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
    parser = argparse.ArgumentParser(description="MineDS multiplayer TCP relay")
    parser.add_argument("--host", default="0.0.0.0", help="interface to listen on")
    parser.add_argument("--port", type=int, default=4242, help="TCP port")
    parser.add_argument("--max-players", type=int, default=8, help="maximum clients (1-8)")
    args = parser.parse_args()
    server = RelayServer(args.host, args.port, args.max_players)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nStopping MineDS server", flush=True)
    finally:
        server.stop()


if __name__ == "__main__":
    main()