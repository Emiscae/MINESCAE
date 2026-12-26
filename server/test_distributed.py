import os
import socket
import sqlite3
import tempfile
import threading
import time
import unittest
from contextlib import redirect_stdout
from io import StringIO

try:
    from .distributed import (
        BlockSQLiteStore, BlockEvent, LamportClock, DistributedBlockStoreClient,
        DistributedBlockWorkerServer,
    )
    from .server import CLIENT_BLOCK, Peer, RelayServer
except ImportError:
    from distributed import (
        BlockSQLiteStore, BlockEvent, LamportClock, DistributedBlockStoreClient,
        DistributedBlockWorkerServer,
    )
    from server import CLIENT_BLOCK, Peer, RelayServer


class PersistenceTests(unittest.TestCase):
    def test_sqlite_persistence_and_restart(self):
        with tempfile.TemporaryDirectory() as directory:
            path = os.path.join(directory, "worker.sqlite3")
            store = BlockSQLiteStore(path)
            event = BlockEvent("event-1", 1, "worker-test", 1, 2, 3, 4)
            self.assertTrue(store.apply(event))
            self.assertFalse(store.apply(event))
            store.close()

            reopened = BlockSQLiteStore(path)
            self.assertIn((1, 2, 3), reopened.blocks())
            self.assertEqual(reopened.events()[0]["event_id"], "event-1")
            reopened.close()


class LamportTests(unittest.TestCase):
    def test_receive_out_of_order_and_deterministic_order(self):
        clock = LamportClock()
        send_a = clock.send()
        clock.receive(7)
        receive = clock.value
        clock.receive(3)

        events = [
            {"timestamp": 8, "origin": "worker-b", "event_id": "b"},
            {"timestamp": 8, "origin": "worker-a", "event_id": "c"},
            {"timestamp": 7, "origin": "worker-z", "event_id": "a"},
        ]
        ordered = sorted(events, key=lambda e: (e["timestamp"], e["origin"], e["event_id"]))
        self.assertEqual(send_a, 1)
        self.assertEqual(receive, 8)
        self.assertEqual(clock.value, 9)
        self.assertEqual([e["event_id"] for e in ordered], ["a", "c", "b"])


class ReplicationTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.threads = []

    def tearDown(self):
        for worker in getattr(self, "workers", []):
            worker.stop()
        for thread in self.threads:
            thread.join(timeout=1)
        self.directory.cleanup()

    def start_worker(self, worker):
        getattr(self, "workers", None)
        if not hasattr(self, "workers"):
            self.workers = []
        self.workers.append(worker)
        thread = threading.Thread(target=worker.serve_forever, daemon=True)
        thread.start()
        self.threads.append(thread)
        return worker

    def test_leader_replica_and_recovery(self):
        leader_db = os.path.join(self.directory.name, "leader.sqlite3")
        replica_db = os.path.join(self.directory.name, "replica.sqlite3")
        leader = DistributedBlockWorkerServer(
            host="127.0.0.1", port=0, node_id="leader-a", role="leader",
            db_path=leader_db, replicas=["127.0.0.1:1"], timeout=0.2,
        )
        # This is a unit-level test of the store and replication primitives;
        # port 1 is unavailable, so no operation is declared confirmed.
        event = leader.make_event(2, 3, 4, 5)
        self.assertTrue(leader.store.apply(event))
        self.assertFalse(leader.replicate_event(event))
        reopened = BlockSQLiteStore(leader_db)
        self.assertIn((2, 3, 4), reopened.blocks())
        reopened.close()

    def test_event_is_duplicate_safe_across_two_stores(self):
        with tempfile.TemporaryDirectory() as directory:
            store_a = BlockSQLiteStore(os.path.join(directory, "a.sqlite3"))
            store_b = BlockSQLiteStore(os.path.join(directory, "b.sqlite3"))
            event = BlockEvent("same-id", 12, "leader-a", 5, 6, 7, 8)
            self.assertTrue(store_a.apply(event))
            self.assertTrue(store_b.apply(event))
            self.assertFalse(store_b.apply(event))
            self.assertEqual(store_a.blocks(), store_b.blocks())
            store_a.close()
            store_b.close()

    def test_legacy_coordinator_connection_survives_idle_timeout(self):
        probe = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
        probe.close()

        worker = DistributedBlockWorkerServer(
            host="127.0.0.1", port=port, node_id="worker-idle", role="leader",
            db_path=os.path.join(self.directory.name, "worker-idle.sqlite3"), timeout=0.1,
        )
        self.start_worker(worker)
        time.sleep(0.05)

        client = DistributedBlockStoreClient("127.0.0.1", port, timeout=1.0)
        try:
            self.assertEqual(client.snapshot(), {})
            time.sleep(0.2)
            self.assertEqual(client.set_block((3, 4, 5, 9)), (3, 4, 5, 9))
        finally:
            client.close()

    def test_global_coordinates_round_trip_through_worker(self):
        probe = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
        probe.close()
        path = os.path.join(self.directory.name, "worker-world.sqlite3")
        worker = DistributedBlockWorkerServer(
            host="127.0.0.1", port=port, node_id="worker-world", role="leader",
            db_path=path, timeout=1.0,
        )
        self.start_worker(worker)
        time.sleep(0.05)
        client = DistributedBlockStoreClient("127.0.0.1", port, timeout=1.0)
        block = (-19, 255, 34, 7)
        try:
            self.assertEqual(client.set_block_world(block), block)
            self.assertEqual(client.snapshot_world(), {block[:3]: block})
        finally:
            client.close()

    def test_leader_commit_is_accepted_when_replica_is_unavailable(self):
        probe_worker = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        probe_worker.bind(("127.0.0.1", 0))
        worker_port = probe_worker.getsockname()[1]
        probe_worker.close()
        probe_replica = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        probe_replica.bind(("127.0.0.1", 0))
        replica_port = probe_replica.getsockname()[1]
        probe_replica.close()
        worker = DistributedBlockWorkerServer(
            host="127.0.0.1", port=worker_port, node_id="worker-commit", role="leader",
            db_path=os.path.join(self.directory.name, "worker-commit.sqlite3"),
            replicas=[f"127.0.0.1:{replica_port}"], timeout=0.2,
        )
        self.start_worker(worker)
        time.sleep(0.05)
        client = DistributedBlockStoreClient("127.0.0.1", worker_port, timeout=1.0)
        block = (-27, 70, 18, 4)
        try:
            self.assertEqual(client.set_block_world(block), block)
            self.assertEqual(client.snapshot_world(), {block[:3]: block})
        finally:
            client.close()

    def test_real_tcp_replication_and_snapshot_recovery(self):
        def free_port():
            sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
            sock.close()
            return port

        leader_port = free_port()
        replica_port = free_port()
        leader_db = os.path.join(self.directory.name, "leader-live.sqlite3")
        replica_db = os.path.join(self.directory.name, "replica-live.sqlite3")
        leader = DistributedBlockWorkerServer(
            host="127.0.0.1", port=leader_port, node_id="leader-live", role="leader",
            db_path=leader_db, replicas=[f"127.0.0.1:{replica_port}"], timeout=1.0,
        )
        replica = DistributedBlockWorkerServer(
            host="127.0.0.1", port=replica_port, node_id="replica-live", role="replica",
            db_path=replica_db, leader_host="127.0.0.1", leader_port=leader_port, timeout=1.0,
        )
        self.start_worker(replica)
        self.start_worker(leader)
        time.sleep(0.2)

        connection = socket.create_connection(("127.0.0.1", leader_port), timeout=1)
        connection.settimeout(1)
        connection.sendall(b"\x00\x00\x00\x05" + bytes((0x02, 3, 4, 5, 9)))
        length = int.from_bytes(connection.recv(4, socket.MSG_WAITALL), "big")
        response = connection.recv(length, socket.MSG_WAITALL)
        connection.close()
        self.assertEqual(response[1], 1)

        leader_store = BlockSQLiteStore(leader_db)
        replica_store = BlockSQLiteStore(replica_db)
        self.assertEqual(leader_store.blocks(), replica_store.blocks())
        leader_store.close()
        replica_store.close()


class CoordinatorFallbackTests(unittest.TestCase):
    def test_coordinator_applies_and_logs_block_when_worker_is_unavailable(self):
        class UnavailableBlockStore:
            def set_block(self, block):
                raise ConnectionError("worker unavailable")

        server = RelayServer()
        server._block_store = UnavailableBlockStore()
        peer = Peer(1, None, ("127.0.0.1", 12345))
        server._clients[peer.player_id] = peer
        output = StringIO()

        with redirect_stdout(output):
            server._handle_packet(peer, bytes((CLIENT_BLOCK, 2, 3, 4, 0)))

        self.assertEqual(server._blocks[(2, 3, 4)], (2, 3, 4, 0))
        self.assertIn("EVENTO DE BLOCO (coordenador): quebrado em (2, 3, 4)", output.getvalue())


if __name__ == "__main__":
    unittest.main()
