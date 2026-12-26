# MINESCAE Multiplayer

MINESCAE multiplayer connects Nintendo DS clients to a TCP server running on Linux. The server generates chunks on demand using the same C++ generator as the game, distributes player positions, and synchronizes block changes.

The architecture consists of three optional components:

- **DS client:** connects to the coordinator, requests chunks, and sends player positions and block changes.
- **Coordinator:** accepts clients, generates and transmits chunks, and relays world events.
- **Block worker:** stores world changes in SQLite. It can run independently as a leader or use replicas for distributed replication.

The coordinator can run without a worker. In that configuration, changes are kept only in the coordinator's memory and are lost when the process exits.

## Requirements

On the machine running the services:

- Python 3.9 or newer;
- `g++` with C++11 support;
- Linux (the commands below use a standard shell and Python).

The Nintendo DS client is built with devkitPro/devkitARM and uses `libdswifi9`.

## 1. Coordinator

From the repository root, start the coordinator:

```sh
python3 server/server.py --role coordinator \
  --host 0.0.0.0 \
  --port 4242 \
  --max-players 8 \
  --blocks-host ""
```

`--blocks-host ""` explicitly disables the block worker. The coordinator keeps changes in memory while it is running.

### Standalone mode (one machine, no worker)

You can run MINESCAE multiplayer with **only one server machine**. A block worker is not required: the coordinator handles client connections, chunk generation, player positions, and block-change synchronization by itself.

Start only the coordinator:

```sh
python3 server/server.py --role coordinator \\
  --host 0.0.0.0 \\
  --port 4242 \\
  --max-players 8 \\
  --blocks-host ""
```

The empty `--blocks-host` value is important because the current default points to `192.168.1.104`. Without this option, the coordinator will try to connect to a worker at that address.

In standalone mode:

- No block-worker process or second computer is needed.
- All connected DS clients use the same coordinator and shared in-memory world changes.
- Block edits are kept in the coordinator's RAM only.
- **World changes are lost when the coordinator stops or restarts**, because no SQLite worker is writing them to disk.

Set `MULTIPLAYER_SERVER_IP` in `include/multiplayer_config.h` to the server machine's LAN IP address, then build and run the game as described in [Nintendo DS configuration](#4-nintendo-ds-configuration).

If you later want persistent world changes, you can run the coordinator and a leader worker on the **same physical machine**: start the worker separately and set the coordinator's `--blocks-host` to `127.0.0.1`. See [Block worker (persistence)](#2-block-worker-persistence).

The server uses seed `64315`, which matches the game. When the first chunk is requested, it compiles `server/chunk_generator.cpp` and the generator's shared source files into a temporary native library. The compiled result is reused as long as the source files remain unchanged.

Each chunk measures **16 × 256 × 16 blocks** (65,536 bytes). The coordinator maintains an LRU cache of up to 64 generated chunks and transmits each chunk in indexed 256-byte segments. Saved changes are applied to a chunk before it is sent.

Useful options:

| Option | Default | Description |
|---|---:|---|
| `--host` | `0.0.0.0` | Network interface the service listens on |
| `--port` | `4242` | TCP port used by DS clients |
| `--max-players` | `8` | Maximum number of clients (1 to 8) |
| `--blocks-host` | `192.168.1.104` | Block worker address; use `""` to disable it |
| `--blocks-port` | `4243` | Worker TCP port |
| `--position-interval` | `5` | Interval, in seconds, for position reports in the terminal |

**Warning:** the default value of `--blocks-host` points to `192.168.1.104`. If no worker is running at that address, pass `--blocks-host ""` or explicitly provide the correct address.

## 2. Block worker (persistence)

To preserve changes across restarts, run a leader worker in another terminal or on another machine:

```sh
python3 server/server.py --role blocks \
  --host 0.0.0.0 \
  --blocks-port 4243 \
  --worker-role leader \
  --worker-id worker-1 \
  --database server/worker.sqlite3
```

Point the coordinator to the leader's address:

```sh
python3 server/server.py --role coordinator \
  --host 0.0.0.0 \
  --port 4242 \
  --blocks-host 192.168.1.104 \
  --blocks-port 4243
```

Replace `192.168.1.104` with the actual IP address or hostname of the machine running the leader. The SQLite database is created at the path specified by `--database`; keep this file to preserve the world. SQLite uses WAL mode and transactions.

The coordinator loads a snapshot of the changes when it starts. If the worker is unavailable, the coordinator reports the problem and retries access during subsequent operations. In the meantime, it applies changes locally in memory. These fallback changes are not written to the worker's database.

## 3. Worker replica

The worker can also replicate events to one or more nodes. First, configure the leader with the address of each replica. For example, with the leader on port `4243` and a replica on port `4244`, start the leader as follows:

```sh
python3 server/server.py --role blocks \
  --host 0.0.0.0 \
  --blocks-port 4243 \
  --worker-role leader \
  --worker-id leader-1 \
  --database server/leader.sqlite3 \
  --replica 192.168.1.105:4244
```

On the replica machine:

```sh
python3 server/server.py --role blocks \
  --host 0.0.0.0 \
  --blocks-port 4244 \
  --worker-role replica \
  --worker-id replica-1 \
  --database server/replica.sqlite3 \
  --leader-host 192.168.1.104 \
  --leader-port 4243
```

Adjust addresses and ports to match your network. Each worker must use its own SQLite database file and a unique `--worker-id`.

When it starts, the replica requests a snapshot of the event history from the leader and applies the received events. After that, the leader forwards new events to its configured replicas. Events have a unique identifier and a Lamport logical timestamp; storage applies events idempotently and resolves conflicts using `(timestamp, origin, event_id)`.

The current replication model is **leader–replica**, not multi-leader. The leader continues to accept and commit a change even when a replica is unavailable; in that case, it logs the replication failure in the terminal. When the replica starts again, its initial snapshot allows it to recover events that are still present in the leader's history. The replica does not accept world changes sent by the coordinator.

## 4. Nintendo DS configuration

Edit `include/multiplayer_config.h`:

```cpp
#pragma once

#define MULTIPLAYER_SERVER_IP "192.168.1.104"
#define MULTIPLAYER_SERVER_PORT 4242
```

Use the **coordinator's** address, not the worker's address. If the DS and server are on the same network, use the computer's private IP address. Then rebuild the game:

```sh
make
```

The client initializes Wi-Fi, associates with the access point, opens a non-blocking TCP socket while connecting, and sends the `hello` packet. The server responds with a player ID. The server is configured to accept up to eight clients.

`dswifi9` has more limited compatibility than modern Wi-Fi clients. Use a **2.4 GHz** access point and a security configuration compatible with the Nintendo DS. If association fails, first check the Wi-Fi settings saved on the console itself.

## 5. Network and firewall

Allow TCP port `4242` for DS clients. If the worker runs on another machine, also allow the TCP port it uses (by default, `4243`) between the coordinator and the worker. For a replica, allow inbound connections to its listening port and allow it to reach the leader's port.

Example using UFW on a server with the default ports:

```sh
sudo ufw allow 4242/tcp
sudo ufw allow 4243/tcp
```

To play over the Internet, the coordinator must be publicly reachable. If it is behind a router, forward TCP port `4242` to the server computer. CGNAT may prevent port forwarding; in that case, use a VPS or another network with a publicly reachable address. Do not expose the worker's port to the Internet unless necessary: it should only be reachable by the services that need it.

## 6. Current protocol and limitations

The protocol between the DS and the coordinator uses binary TCP messages:

| Direction | Type | Code | Payload |
|---|---|---:|---|
| Client → server | Hello | `0x01` | Requests to join |
| Client → server | Player | `0x02` | X/Y/Z position |
| Client → server | Block (legacy) | `0x03` | Local block edit in chunk (0,0) |
| Client → server | World block | `0x04` | Block edit using global coordinates |
| Client → server | World ready | `0x05` | Notifies the server that the client is ready to receive the shared state |
| Client → server | Chunk request | `0x06` | Chunk X/Z coordinates |
| Server → client | Welcome | `0x81` | Player ID assigned by the server |
| Server → client | Player | `0x82` | Another player's position |
| Server → client | Block (legacy) | `0x83` | Block edit in chunk (0,0) |
| Server → client | Player left | `0x84` | Player disconnected |
| Server → client | World block | `0x85` | Global block edit |
| Server → client | Chunk data | `0x86` | 256-byte chunk segment |

Positions are transmitted as signed 16-bit integers in hundredths of a block. This limits each axis to approximately `-327.68` through `327.67` blocks; the client saturates values outside this range. Chunk coordinates are also signed 16-bit integers.

Global block edits use signed 16-bit X/Z coordinates, an unsigned 8-bit Y coordinate (`0–255`), and an 8-bit block ID. The client requests chunks as it moves; in multiplayer mode, local terrain generation is replaced by data sent by the server. The client sends position updates every three frames.

The legacy block-edit packet is still supported for compatibility with chunk `(0,0)`. Clients using the global protocol can synchronize edits at negative coordinates and in other chunks.

## 7. Tests

Run the protocol, coordinator, SQLite storage, and replication tests:

```sh
python3 -m unittest discover -s server -p 'test_*.py'
```

## Security and state

The DS game protocol does not provide authentication or encryption. Any device that can reach the coordinator's port may attempt to connect. Only use it on trusted networks.

World state persistence depends on the configuration:

- **Without a worker:** changes are kept only in the coordinator's memory and are lost when the process exits.
- **With a leader worker:** changes are written to the leader's SQLite database and survive restarts.
- **With a replica:** events are forwarded by the leader and stored in the replica's SQLite database; an unavailable replica does not prevent the leader from committing changes.
