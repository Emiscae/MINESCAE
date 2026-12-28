import socket
import struct
import threading
import unittest

from server import (
    CLIENT_BLOCK,
    CLIENT_HELLO,
    CLIENT_PLAYER,
    CLIENT_WORLD_BLOCK,
    CLIENT_WORLD_READY,
    CLIENT_CHUNK_REQUEST,
    CHUNK_BYTES,
    CHUNK_HEIGHT,
    CHUNK_SEGMENT_BYTES,
    HostChunkGenerator,
    CLIENT_SKIN,
    SERVER_SKIN,
    SKIN_SEGMENT_BYTES,
    SKIN_SEGMENTS,
    SERVER_BLOCK,
    SERVER_CHUNK_DATA,
    SERVER_PLAYER,
    SERVER_WELCOME,
    SERVER_WORLD_BLOCK,
    Peer,
    RelayServer,
    extract_packets,
)


def receive_exact(connection, length):
    result = bytearray()
    while len(result) < length:
        part = connection.recv(length - len(result))
        if not part:
            raise AssertionError("connection closed before packet was complete")
        result.extend(part)
    return bytes(result)


class ProtocolTests(unittest.TestCase):
    def test_native_chunk_generator_is_repeatable(self):
        generator = HostChunkGenerator()
        first = generator.generate(0, 0)
        second = generator.generate(0, 0)
        self.assertEqual(len(first), CHUNK_BYTES)
        self.assertTrue(any(first))
        self.assertEqual(first, second)

    def test_extract_packets_keeps_incomplete_frame(self):
        packets, remainder = extract_packets(bytearray((CLIENT_HELLO, CLIENT_PLAYER, 1, 2)))
        self.assertEqual(packets, [bytes((CLIENT_HELLO,))])
        self.assertEqual(remainder, bytearray((CLIENT_PLAYER, 1, 2)))

    def test_extract_packets_reads_concatenated_frames(self):
        first = bytes((CLIENT_PLAYER,)) + struct.pack("<hhhBb", 100, 200, -300, 64, -10)
        second = bytes((CLIENT_BLOCK, 1, 2, 3, 0))
        packets, remainder = extract_packets(bytearray(first + second))
        self.assertEqual(packets, [first, second])
        self.assertEqual(remainder, bytearray())

    def test_extract_packets_rejects_unknown_type(self):
        with self.assertRaises(ValueError):
            extract_packets(bytearray((0xff,)))

    def test_world_client_waits_for_explicit_ready_before_snapshot(self):
        class SinkConnection:
            def sendall(self, packet):
                pass

        server = RelayServer()
        peer = Peer(1, SinkConnection(), ("127.0.0.1", 1), world_protocol=True)
        server._clients[peer.player_id] = peer
        server._handle_packet(peer, bytes((CLIENT_PLAYER,)) + struct.pack("<hhhBb", 100, 200, 300, 64, -10))

        self.assertFalse(peer.ready)
        self.assertEqual(server._positions[peer.player_id], (100, 200, 300, 64, -10))

        server._handle_packet(peer, bytes((CLIENT_WORLD_READY,)))
        self.assertTrue(peer.ready)
        self.assertTrue(peer.world_protocol)


class WaterTests(unittest.TestCase):
    def flat_server(self):
        class Flat:
            """Chão de pedra em y < 64, usando a água nativa de verdade."""
            def __init__(self):
                self.native = HostChunkGenerator()
                self.water_tick = self.native.water_tick

            def generate(self, chunk_x, chunk_z):
                return (bytes([1]) * (64 * 16) + bytes((CHUNK_HEIGHT - 64) * 16)) * 16

        server = RelayServer()
        server._chunk_generator = Flat()
        return server

    def run_water(self, server):
        for _ in range(200):
            server.water_step(float("inf"))

    def place(self, server, x, y, z, block):
        server._blocks[(x, y, z)] = (x, y, z, block)
        server._schedule_water(x, y, z)

    def test_source_spreads_seven_blocks_and_dries_up(self):
        server = self.flat_server()
        self.place(server, 0, 64, 0, 9)
        self.run_water(server)
        self.assertEqual(server._get_block(1, 64, 0), 200)
        self.assertEqual(server._get_block(7, 64, 0), 206)
        self.assertEqual(server._get_block(8, 64, 0), 0)
        self.place(server, 0, 64, 0, 0)
        self.run_water(server)
        for x in range(-8, 9):
            self.assertEqual(server._get_block(x, 64, 0), 0)

    def test_lava_spreads_three_blocks_and_hardens_against_water(self):
        server = self.flat_server()
        self.place(server, 0, 64, 0, 41)
        self.run_water(server)
        self.assertEqual([server._get_block(x, 64, 0) for x in (1, 2, 3, 4)], [209, 211, 213, 0])
        self.place(server, 3, 64, 0, 9)
        self.run_water(server)
        self.assertEqual(server._get_block(2, 64, 0), 13)  # lava corrente vira pedregulho
        self.place(server, 0, 65, 0, 9)
        self.run_water(server)
        self.assertEqual(server._get_block(0, 64, 0), 10)  # fonte vira obsidiana

    def test_two_sources_make_a_third(self):
        server = self.flat_server()
        self.place(server, 0, 64, 0, 9)
        self.place(server, 2, 64, 0, 9)
        self.run_water(server)
        self.assertEqual(server._get_block(1, 64, 0), 9)

    def test_flow_prefers_the_nearest_drop_and_falls(self):
        server = self.flat_server()
        server._blocks[(3, 63, 0)] = (3, 63, 0, 0)
        self.place(server, 0, 64, 0, 9)
        self.run_water(server)
        self.assertEqual(server._get_block(-1, 64, 0), 0)
        self.assertEqual(server._get_block(3, 63, 0), 207)


class RelayIntegrationTests(unittest.TestCase):
    def setUp(self):
        self.server = RelayServer("127.0.0.1", 0)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.assertTrue(self.server.ready.wait(2))
        self.clients = []

    def tearDown(self):
        for client in self.clients:
            client.close()
        self.server.stop()
        self.thread.join(2)

    def connect_player(self):
        client = socket.create_connection(self.server.address, timeout=2)
        client.settimeout(2)
        self.clients.append(client)
        client.sendall(bytes((CLIENT_HELLO,)))
        header = receive_exact(client, 2)
        self.assertEqual(header[0], SERVER_WELCOME)
        client.sendall(bytes((CLIENT_WORLD_READY,)))
        return client, header[1]

    def test_skin_reaches_connected_and_late_players(self):
        first, first_id = self.connect_player()
        second, _ = self.connect_player()
        skin = bytes(range(256)) * 16

        for i in range(SKIN_SEGMENTS):
            part = skin[i * SKIN_SEGMENT_BYTES:(i + 1) * SKIN_SEGMENT_BYTES]
            first.sendall(bytes((CLIENT_SKIN, i)) + part)

        def receive_skin(client):
            data = bytearray()
            for i in range(SKIN_SEGMENTS):
                header = receive_exact(client, 3)
                self.assertEqual(header, bytes((SERVER_SKIN, first_id, i)))
                data += receive_exact(client, SKIN_SEGMENT_BYTES)
            return bytes(data)

        self.assertEqual(receive_skin(second), skin)
        third, _ = self.connect_player()
        self.assertEqual(receive_skin(third), skin)

    def test_players_and_block_edits_reach_late_joiner(self):
        first, first_id = self.connect_player()
        first.sendall(bytes((CLIENT_PLAYER,)) + struct.pack("<hhhBb", 100, 6500, 500, 64, -10))
        first.sendall(bytes((CLIENT_BLOCK, 4, 63, 5, 3)))

        second, second_id = self.connect_player()
        self.assertNotEqual(first_id, second_id)
        player = receive_exact(second, 10)
        self.assertEqual(player[0:2], bytes((SERVER_PLAYER, first_id)))
        self.assertEqual(struct.unpack_from("<hhhBb", player, 2), (100, 6500, 500, 64, -10))
        self.assertEqual(receive_exact(second, 7), bytes((SERVER_WORLD_BLOCK, 4, 0, 63, 5, 0, 3)))

    def test_global_block_edits_reach_peers_and_late_joiners(self):
        first, _ = self.connect_player()
        second, _ = self.connect_player()
        edit = bytes((CLIENT_WORLD_BLOCK,)) + struct.pack("<hBhB", -19, 63, 34, 7)
        first.sendall(edit)

        expected = bytes((SERVER_WORLD_BLOCK,)) + struct.pack("<hBhB", -19, 63, 34, 7)
        self.assertEqual(receive_exact(second, len(expected)), expected)

        late_joiner, _ = self.connect_player()
        self.assertEqual(receive_exact(late_joiner, len(expected)), expected)

    def test_server_chunk_request_streams_segments_with_edits_applied(self):
        class FakeGenerator:
            def generate(self, chunk_x, chunk_z):
                return bytes([1]) * CHUNK_BYTES

        self.server._chunk_generator = FakeGenerator()
        self.server._blocks[(-1, 127, -17)] = (-1, 127, -17, 9)
        client = socket.create_connection(self.server.address, timeout=2)
        client.settimeout(2)
        self.clients.append(client)
        client.sendall(bytes((CLIENT_HELLO,)))
        self.assertEqual(receive_exact(client, 2)[0], SERVER_WELCOME)
        chunk_x, chunk_z = -1, -2
        client.sendall(bytes((CLIENT_CHUNK_REQUEST,)) + struct.pack("<hh", chunk_x, chunk_z))

        generated = bytearray()
        for segment in range(CHUNK_BYTES // CHUNK_SEGMENT_BYTES):
            packet = receive_exact(client, 6 + CHUNK_SEGMENT_BYTES)
            self.assertEqual(packet[0], SERVER_CHUNK_DATA)
            self.assertEqual(struct.unpack_from("<hhB", packet, 1), (chunk_x, chunk_z, segment))
            generated.extend(packet[6:])

        edit_offset = ((15 * CHUNK_HEIGHT + 127) * 16) + 15
        self.assertEqual(len(generated), CHUNK_BYTES)
        self.assertEqual(generated[edit_offset], 9)
        self.assertEqual(generated[edit_offset - 1], 1)


if __name__ == "__main__":
    unittest.main()