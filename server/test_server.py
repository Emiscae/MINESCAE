import socket
import struct
import threading
import unittest

from server import (
    CLIENT_BLOCK,
    CLIENT_HELLO,
    CLIENT_PLAYER,
    SERVER_BLOCK,
    SERVER_PLAYER,
    SERVER_WELCOME,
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
    def test_extract_packets_keeps_incomplete_frame(self):
        packets, remainder = extract_packets(bytearray((CLIENT_HELLO, CLIENT_PLAYER, 1, 2)))
        self.assertEqual(packets, [bytes((CLIENT_HELLO,))])
        self.assertEqual(remainder, bytearray((CLIENT_PLAYER, 1, 2)))

    def test_extract_packets_reads_concatenated_frames(self):
        first = bytes((CLIENT_PLAYER,)) + struct.pack("<hhh", 100, 200, -300)
        second = bytes((CLIENT_BLOCK, 1, 2, 3, 0))
        packets, remainder = extract_packets(bytearray(first + second))
        self.assertEqual(packets, [first, second])
        self.assertEqual(remainder, bytearray())

    def test_extract_packets_rejects_unknown_type(self):
        with self.assertRaises(ValueError):
            extract_packets(bytearray((0xff,)))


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
        return client, header[1]

    def test_players_and_block_edits_reach_late_joiner(self):
        first, first_id = self.connect_player()
        first.sendall(bytes((CLIENT_PLAYER,)) + struct.pack("<hhh", 100, 6500, 500))
        first.sendall(bytes((CLIENT_BLOCK, 4, 63, 5, 3)))

        second, second_id = self.connect_player()
        self.assertNotEqual(first_id, second_id)
        player = receive_exact(second, 8)
        self.assertEqual(player[0:2], bytes((SERVER_PLAYER, first_id)))
        self.assertEqual(struct.unpack_from("<hhh", player, 2), (100, 6500, 500))
        self.assertEqual(receive_exact(second, 5), bytes((SERVER_BLOCK, 4, 63, 5, 3)))


if __name__ == "__main__":
    unittest.main()