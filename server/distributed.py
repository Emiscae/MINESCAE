#!/usr/bin/env python3
"""SQLite persistence and TCP replication primitives for MineDS block workers."""

import json
import socket
import sqlite3
import struct
import threading
import uuid
from dataclasses import dataclass
from typing import Dict, Iterable, List, Optional, Tuple

MAX_MESSAGE = 1_000_000
LEGACY_SNAPSHOT = 0x01
LEGACY_SET = 0x02
LEGACY_SNAPSHOT_RESULT = 0x81
LEGACY_SET_RESULT = 0x82
WORLD_SNAPSHOT = 0x03
WORLD_SET = 0x04
WORLD_SNAPSHOT_RESULT = 0x83
WORLD_SET_RESULT = 0x84
MSG_REGISTER = "register"
MSG_PING = "ping"
MSG_SNAPSHOT_REQUEST = "snapshot_request"
MSG_SNAPSHOT_RESULT = "snapshot_result"
MSG_REPLICATE_EVENT = "replicate_event"
MSG_EVENT_ACK = "event_ack"


def recv_exact(connection: socket.socket, length: int) -> bytes:
    chunks = bytearray()
    while len(chunks) < length:
        data = connection.recv(length - len(chunks))
        if not data:
            raise EOFError("connection closed")
        chunks.extend(data)
    return bytes(chunks)


def send_message(connection: socket.socket, payload: Dict) -> None:
    data = json.dumps(payload, sort_keys=True, separators=(",", ":")).encode("utf-8")
    if len(data) > MAX_MESSAGE:
        raise ValueError("worker message is too large")
    connection.sendall(struct.pack("!I", len(data)) + data)


def recv_message(connection: socket.socket) -> Dict:
    length = struct.unpack("!I", recv_exact(connection, 4))[0]
    if length == 0 or length > MAX_MESSAGE:
        raise ValueError("invalid worker message length")
    payload = json.loads(recv_exact(connection, length).decode("utf-8"))
    if not isinstance(payload, dict) or not isinstance(payload.get("op"), str):
        raise ValueError("invalid worker message")
    return payload


@dataclass(frozen=True)
class BlockEvent:
    event_id: str
    timestamp: int
    origin: str
    x: int
    y: int
    z: int
    block: int

    def to_dict(self) -> Dict:
        return {"event_id": self.event_id, "timestamp": self.timestamp,
                "origin": self.origin, "x": self.x, "y": self.y,
                "z": self.z, "block": self.block}

    @classmethod
    def from_dict(cls, value: Dict) -> "BlockEvent":
        required = ("event_id", "timestamp", "origin", "x", "y", "z", "block")
        if not isinstance(value, dict) or any(key not in value for key in required):
            raise ValueError("event is missing fields")
        event = cls(str(value["event_id"]), int(value["timestamp"]), str(value["origin"]),
                    int(value["x"]), int(value["y"]), int(value["z"]), int(value["block"]))
        event.validate()
        return event

    def validate(self) -> None:
        if not self.event_id or not self.origin:
            raise ValueError("event id and origin are required")
        if self.timestamp < 0:
            raise ValueError("timestamp must be non-negative")
        if not (-32768 <= self.x <= 32767 and 0 <= self.y < 128 and
            -32768 <= self.z <= 32767):
            raise ValueError("block coordinates are out of range")
        if not 0 <= self.block <= 255:
            raise ValueError("invalid block type")


class LamportClock:
    """Thread-safe Lamport logical clock."""

    def __init__(self, initial: int = 0) -> None:
        self.value = initial
        self._lock = threading.Lock()

    def send(self) -> int:
        with self._lock:
            self.value += 1
            return self.value

    def receive(self, received: int) -> int:
        with self._lock:
            self.value = max(self.value, int(received)) + 1
            return self.value


class BlockSQLiteStore:
    """Durable, transaction-based block and event store."""

    def __init__(self, db_path: str) -> None:
        self.db_path = db_path
        self._lock = threading.RLock()
        self.connection = sqlite3.connect(db_path, timeout=10, check_same_thread=False)
        self.connection.execute("PRAGMA journal_mode=WAL")
        self.connection.execute("PRAGMA synchronous=FULL")
        self.connection.executescript("""
            CREATE TABLE IF NOT EXISTS blocks (
                x INTEGER NOT NULL,
                y INTEGER NOT NULL,
                z INTEGER NOT NULL,
                block INTEGER NOT NULL,
                timestamp INTEGER NOT NULL,
                origin TEXT NOT NULL,
                event_id TEXT NOT NULL,
                PRIMARY KEY (x, y, z)
            );
            CREATE TABLE IF NOT EXISTS events (
                event_id TEXT PRIMARY KEY,
                timestamp INTEGER NOT NULL,
                origin TEXT NOT NULL,
                x INTEGER NOT NULL,
                y INTEGER NOT NULL,
                z INTEGER NOT NULL,
                block INTEGER NOT NULL
            );
            CREATE INDEX IF NOT EXISTS events_timestamp
                ON events(timestamp, origin, event_id);
        """)
        self.connection.commit()

    def close(self) -> None:
        with self._lock:
            self.connection.close()

    def max_timestamp(self) -> int:
        with self._lock:
            row = self.connection.execute("SELECT COALESCE(MAX(timestamp), 0) FROM events").fetchone()
            return int(row[0])

    def apply(self, event: BlockEvent) -> bool:
        """Idempotently apply an event; conflicts use (timestamp, origin, event_id)."""
        event.validate()
        with self._lock:
            if self.connection.execute("SELECT 1 FROM events WHERE event_id=?", (event.event_id,)).fetchone():
                return False
            existing = self.connection.execute(
                "SELECT timestamp, origin, event_id FROM blocks WHERE x=? AND y=? AND z=?",
                (event.x, event.y, event.z)).fetchone()
            incoming = (event.timestamp, event.origin, event.event_id)
            if existing is not None:
                current = (int(existing[0]), str(existing[1]), str(existing[2]))
                if incoming <= current:
                    return False
            try:
                self.connection.execute("BEGIN IMMEDIATE")
                self.connection.execute("""
                    INSERT INTO events(event_id,timestamp,origin,x,y,z,block)
                    VALUES(?,?,?,?,?,?,?)
                """, (event.event_id, event.timestamp, event.origin,
                      event.x, event.y, event.z, event.block))
                self.connection.execute("""
                    INSERT INTO blocks(x,y,z,block,timestamp,origin,event_id)
                    VALUES(?,?,?,?,?,?,?)
                    ON CONFLICT(x,y,z) DO UPDATE SET
                      block=excluded.block,timestamp=excluded.timestamp,
                      origin=excluded.origin,event_id=excluded.event_id
                """, (event.x, event.y, event.z, event.block,
                      event.timestamp, event.origin, event.event_id))
                self.connection.commit()
                return True
            except sqlite3.Error:
                self.connection.rollback()
                raise

    def blocks(self) -> Dict[Tuple[int, int, int], Tuple[int, int, int, int]]:
        with self._lock:
            rows = self.connection.execute("SELECT x,y,z,block FROM blocks WHERE y<128").fetchall()
            return {(int(x), int(y), int(z)): (int(x), int(y), int(z), int(block))
                    for x, y, z, block in rows}

    def events(self) -> List[Dict]:
        with self._lock:
            rows = self.connection.execute("""
                SELECT event_id,timestamp,origin,x,y,z,block FROM events WHERE y<128
                ORDER BY timestamp,origin,event_id
            """).fetchall()
            return [{"event_id": r[0], "timestamp": r[1], "origin": r[2],
                     "x": r[3], "y": r[4], "z": r[5], "block": r[6]} for r in rows]


class DistributedBlockStoreClient:
    """Coordinator-side reconnecting client for the leader worker."""

    def __init__(self, host: str, port: int, timeout: float = 3.0) -> None:
        self.host, self.port, self.timeout = host, port, timeout
        self.connection: Optional[socket.socket] = None
        self._lock = threading.RLock()

    def connect(self) -> None:
        with self._lock:
            if self.connection is not None:
                return
            connection = socket.create_connection((self.host, self.port), timeout=self.timeout)
            connection.settimeout(self.timeout)
            self.connection = connection

    def close(self) -> None:
        with self._lock:
            if self.connection is not None:
                try:
                    self.connection.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
                self.connection.close()
                self.connection = None

    def _request(self, payload: bytes) -> bytes:
        with self._lock:
            self.connect()
            try:
                self.connection.sendall(struct.pack("!I", len(payload)) + payload)
                length = struct.unpack("!I", recv_exact(self.connection, 4))[0]
                if length == 0 or length > MAX_MESSAGE:
                    raise ValueError("invalid block worker response")
                return recv_exact(self.connection, length)
            except (OSError, EOFError):
                self.close()
                raise

    def snapshot(self) -> Dict:
        response = self._request(bytes((LEGACY_SNAPSHOT,)))
        if len(response) < 3 or response[0] != LEGACY_SNAPSHOT_RESULT:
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

    def set_block(self, block: Tuple[int, int, int, int]) -> Optional[Tuple[int, int, int, int]]:
        response = self._request(bytes((LEGACY_SET, *block)))
        if len(response) != 6 or response[0] != LEGACY_SET_RESULT:
            raise ValueError("invalid block worker update response")
        if response[1] != 1:
            return None
        return tuple(response[2:])

    def snapshot_world(self) -> Dict:
        response = self._request(bytes((WORLD_SNAPSHOT,)))
        if len(response) < 3 or response[0] != WORLD_SNAPSHOT_RESULT:
            raise ValueError("invalid global block snapshot response")
        count = struct.unpack_from("<H", response, 1)[0]
        if len(response) != 3 + count * 6:
            raise ValueError("invalid global block snapshot size")
        blocks = {}
        for offset in range(3, len(response), 6):
            x, y, z, block = struct.unpack_from("<hBhB", response, offset)
            blocks[(x, y, z)] = (x, y, z, block)
        return blocks

    def set_block_world(self, block: Tuple[int, int, int, int]) -> Optional[Tuple[int, int, int, int]]:
        x, y, z, block_type = block
        response = self._request(bytes((WORLD_SET,)) + struct.pack("<hBhB", x, y, z, block_type))
        if len(response) != 8 or response[0] != WORLD_SET_RESULT:
            raise ValueError("invalid global block update response")
        if response[1] != 1:
            return None
        return struct.unpack_from("<hBhB", response, 2)


class DistributedBlockWorkerServer:
    """TCP block worker with SQLite, Lamport events and explicit-leader replication."""

    def __init__(self, host: str = "0.0.0.0", port: int = 4243,
                 node_id: str = "worker-1", role: str = "leader",
                 db_path: str = "worker.sqlite3", replicas: Iterable[str] = (),
                 leader_host: str = "127.0.0.1", leader_port: int = 4243,
                 timeout: float = 3.0) -> None:
        if role not in ("leader", "replica"):
            raise ValueError("role must be leader or replica")
        self.host, self.port, self.node_id, self.role = host, port, node_id, role
        self.replicas = list(replicas)
        self.leader_host, self.leader_port = leader_host, leader_port
        self.timeout = timeout
        self.store = BlockSQLiteStore(db_path)
        self.clock = LamportClock(self.store.max_timestamp())
        self._lock = threading.RLock()
        self._listener: Optional[socket.socket] = None
        self._stopping = threading.Event()

    def serve_forever(self) -> None:
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind((self.host, self.port))
        listener.listen(16)
        listener.settimeout(0.5)
        self._listener = listener
        if self.role == "replica":
            threading.Thread(target=self.sync_loop_once, daemon=True).start()
        print(f"MineDS {self.role} worker {self.node_id} listening on {self.host}:{self.port}", flush=True)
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
                connection.settimeout(self.timeout)
                threading.Thread(target=self._handle_connection,
                                 args=(connection, address), daemon=True).start()
        finally:
            listener.close()

    def stop(self) -> None:
        self._stopping.set()
        if self._listener is not None:
            try:
                self._listener.close()
            except OSError:
                pass
        self.store.close()

    def sync_loop_once(self) -> None:
        try:
            connection = socket.create_connection((self.leader_host, self.leader_port), timeout=self.timeout)
            connection.settimeout(self.timeout)
            try:
                send_message(connection, {"op": MSG_REGISTER, "node_id": self.node_id,
                                          "role": "replica", "lamport": self.clock.value})
                send_message(connection, {"op": MSG_SNAPSHOT_REQUEST, "node_id": self.node_id})
                registered = recv_message(connection)
                if registered.get("op") != "registered":
                    raise ValueError("leader did not register replica")
                snapshot = recv_message(connection)
                if snapshot.get("op") != MSG_SNAPSHOT_RESULT:
                    raise ValueError("invalid leader snapshot response")
                self.clock.receive(int(snapshot.get("lamport", 0)))
                count = 0
                for raw_event in snapshot.get("events", []):
                    event = BlockEvent.from_dict(raw_event)
                    if self.store.apply(event):
                        count += 1
                    self.clock.receive(event.timestamp)
                send_message(connection, {"op": "snapshot_applied", "node_id": self.node_id})
                print(f"Replica {self.node_id} synchronized {count} new events", flush=True)
            finally:
                connection.close()
        except (OSError, EOFError, ValueError, json.JSONDecodeError) as error:
            print(f"Initial snapshot synchronization failed: {error}", flush=True)

    def make_event(self, x: int, y: int, z: int, block: int) -> BlockEvent:
        timestamp = self.clock.send()
        return BlockEvent(str(uuid.uuid4()), timestamp, self.node_id, x, y, z, block)

    def apply_event(self, event: BlockEvent) -> bool:
        event.validate()
        self.clock.receive(event.timestamp)
        applied = self.store.apply(event)
        if applied:
            print(f"EVENTO DE BLOCO: ({event.x},{event.y},{event.z}) tipo {event.block} "
                  f"timestamp={event.timestamp} origem={event.origin}", flush=True)
        return applied

    def replicate_event(self, event: BlockEvent) -> bool:
        if self.role != "leader":
            return False
        if not self.replicas:
            return True
        successes = 0
        for replica in self.replicas:
            host, port_text = replica.rsplit(":", 1)
            port = int(port_text)
            connection = None
            try:
                connection = socket.create_connection((host, port), timeout=self.timeout)
                connection.settimeout(self.timeout)
                send_message(connection, {"op": MSG_REPLICATE_EVENT,
                                          "lamport": self.clock.value,
                                          "event": event.to_dict()})
                response = recv_message(connection)
                if (response.get("op") == MSG_EVENT_ACK and
                        response.get("event_id") == event.event_id and
                        response.get("success") is True):
                    successes += 1
            except (OSError, EOFError, ValueError, json.JSONDecodeError) as error:
                print(f"Replication to {replica} failed: {error}", flush=True)
            finally:
                if connection is not None:
                    connection.close()
        return successes == len(self.replicas)

    def _handle_connection(self, connection: socket.socket, address: Tuple[str, int]) -> None:
        print(f"Worker connection from {address[0]}:{address[1]}", flush=True)
        try:
            while not self._stopping.is_set():
                length_raw = recv_exact(connection, 4)
                length = struct.unpack("!I", length_raw)[0]
                if length == 0 or length > MAX_MESSAGE:
                    raise ValueError("invalid worker frame length")
                request = recv_exact(connection, length)

                if request and request[0] in (LEGACY_SNAPSHOT, LEGACY_SET):
                    connection.settimeout(None)
                if request and request[0] in (WORLD_SNAPSHOT, WORLD_SET):
                    connection.settimeout(None)

                if len(request) == 1 and request[0] == LEGACY_SNAPSHOT:
                    blocks = list(self.store.blocks().values())
                    payload = bytearray((LEGACY_SNAPSHOT_RESULT,))
                    payload.extend(struct.pack("<H", len(blocks)))
                    for block in blocks:
                        payload.extend(bytes(block))
                    connection.sendall(struct.pack("!I", len(payload)) + payload)
                    continue

                if len(request) == 5 and request[0] == LEGACY_SET:
                    x, y, z, block = request[1:]
                    accepted = x < 16 and y < 128 and z < 16
                    if accepted:
                        if self.role != "leader":
                            accepted = False
                        else:
                            with self._lock:
                                event = self.make_event(x, y, z, block)
                                applied = self.store.apply(event)
                                if applied:
                                    action = "quebrado" if block == 0 else f"colocado tipo {block}"
                                    print(
                                        f"EVENTO DE BLOCO: {action} em ({x}, {y}, {z})",
                                        flush=True,
                                    )
                                    if not self.replicate_event(event):
                                        print("Bloco gravado no líder; replicação pendente", flush=True)
                                    accepted = True
                                else:
                                    accepted = True
                    response = bytes((LEGACY_SET_RESULT, int(accepted), x, y, z, block))
                    connection.sendall(struct.pack("!I", len(response)) + response)
                    continue

                if len(request) == 1 and request[0] == WORLD_SNAPSHOT:
                    blocks = list(self.store.blocks().values())
                    payload = bytearray((WORLD_SNAPSHOT_RESULT,))
                    payload.extend(struct.pack("<H", len(blocks)))
                    for x, y, z, block in blocks:
                        payload.extend(struct.pack("<hBhB", x, y, z, block))
                    connection.sendall(struct.pack("!I", len(payload)) + payload)
                    continue

                if len(request) == 7 and request[0] == WORLD_SET:
                    x, y, z, block = struct.unpack_from("<hBhB", request, 1)
                    accepted = 0 <= y < 128
                    if accepted:
                        if self.role != "leader":
                            accepted = False
                        else:
                            with self._lock:
                                event = self.make_event(x, y, z, block)
                                applied = self.store.apply(event)
                                if applied:
                                    action = "quebrado" if block == 0 else f"colocado tipo {block}"
                                    print(
                                        f"EVENTO DE BLOCO: {action} em ({x}, {y}, {z})",
                                        flush=True,
                                    )
                                    if not self.replicate_event(event):
                                        print("Bloco gravado no líder; replicação pendente", flush=True)
                    response = bytes((WORLD_SET_RESULT, int(accepted))) + struct.pack(
                        "<hBhB", x, y, z, block
                    )
                    connection.sendall(struct.pack("!I", len(response)) + response)
                    continue

                payload = json.loads(request.decode("utf-8"))
                if not isinstance(payload, dict) or not isinstance(payload.get("op"), str):
                    raise ValueError("invalid JSON worker request")
                op = payload["op"]
                if op == MSG_REGISTER:
                    send_message(connection, {"op": "registered", "node_id": self.node_id,
                                              "role": self.role, "lamport": self.clock.value})
                elif op == MSG_PING:
                    send_message(connection, {"op": "pong", "node_id": self.node_id,
                                              "lamport": self.clock.value, "role": self.role})
                elif op == MSG_SNAPSHOT_REQUEST:
                    send_message(connection, {"op": MSG_SNAPSHOT_RESULT,
                                              "node_id": self.node_id,
                                              "lamport": self.clock.value,
                                              "events": self.store.events()})
                elif op == "snapshot_applied":
                    send_message(connection, {"op": "snapshot_ack", "node_id": self.node_id})
                elif op == MSG_REPLICATE_EVENT:
                    if self.role != "replica":
                        send_message(connection, {"op": MSG_EVENT_ACK, "event_id": "",
                                                  "success": False, "reason": "not replica"})
                    else:
                        self.clock.receive(int(payload.get("lamport", 0)))
                        event = BlockEvent.from_dict(payload["event"])
                        with self._lock:
                            self.apply_event(event)
                        send_message(connection, {"op": MSG_EVENT_ACK,
                                                  "event_id": event.event_id,
                                                  "success": True,
                                                  "node_id": self.node_id,
                                                  "lamport": self.clock.value})
                else:
                    raise ValueError(f"unknown worker operation: {op}")
        except (EOFError, OSError, ValueError, json.JSONDecodeError) as error:
            if not self._stopping.is_set():
                print(f"Worker connection ended: {error}", flush=True)
        finally:
            connection.close()
