# MineDS Multiplayer

The DS client connects over TCP to a small Python relay on Linux. Players share the fixed-seed terrain, player positions, and block edits. The server supports up to eight connected DS clients and retains block edits for later joiners while it is running.

## Server

Python 3.9 or newer is required; the server uses only the standard library.

```sh
python3 server/server.py --host 0.0.0.0 --port 4242
```

Allow inbound TCP port `4242` in the Linux firewall. For example, with UFW:

```sh
sudo ufw allow 4242/tcp
```

## Nintendo DS

Edit `include/multiplayer_config.h` and set `MULTIPLAYER_SERVER_IP` to the server's IPv4 address, then rebuild with `make`. Use the server's private LAN address when the DS and PC are on the same network. For play over the Internet, use a publicly reachable server address and forward TCP port `4242` on the router to the Linux PC; a VPS is another option when the home connection is behind carrier-grade NAT.

The DS must have compatible Wi-Fi credentials saved in its firmware settings. `dswifi9` compatibility is limited compared with modern Wi-Fi clients; use a compatible 2.4 GHz access point and security mode if association fails.

## Protocol and limits

The wire protocol uses fixed-size binary TCP frames: the client sends a hello, position updates, and block edits; the server assigns a player ID and relays player, block, and disconnect events. Positions use signed 16-bit integers in hundredths of a block. Block coordinates are local to the 16 x 128 x 16 chunk at (0,0).

The client now streams chunks as the player walks (see `include/world.h`), but the protocol was not changed: only block edits inside chunk (0,0) are sent to / received from the server, and edits made in other chunks stay local to that client. Player positions are saturated to roughly +-327 blocks because they are sent as signed 16-bit hundredths of a block. Extending the protocol with world coordinates (or chunk coordinates) is the next step for full multiplayer in the streamed world.

There is no authentication or encryption. Expose the port only on networks you trust. Server state is in memory and resets when the process exits.

Run the local protocol and relay tests with:

```sh
python3 -m unittest discover -s server -p 'test_*.py'
```