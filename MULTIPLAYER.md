# MINESCAE Multiplayer

The DS client connects over TCP to a server on Linux. In multiplayer, the server generates chunks on demand with the same C++ terrain generator used by the game and sends them to clients; clients only generate terrain locally in offline mode. If the connection drops during a multiplayer game, no new chunks are loaded and the bottom screen shows `Network: LOST`; restart the game to reconnect. Players also share positions and block edits. The server supports up to eight connected DS clients and retains block edits for later joiners while it is running.

## Server

Python 3.9 or newer and `g++` are required. On the first chunk request, the server compiles the game's native chunk generator into a temporary shared library; later runs reuse that compiled library while its generator sources are unchanged.

```sh
python3 server/server.py --host 0.0.0.0 --port 4242 --blocks-host ""
```

The built-in seed is `64315`, matching the game. The server streams each 16 x 256 x 16 chunk in indexed segments and applies saved edits before sending it. `--blocks-host ""` disables the optional remote block worker; without it, edits are held in memory until the server exits.

Allow inbound TCP port `4242` in the Linux firewall. For example, with UFW:

```sh
sudo ufw allow 4242/tcp
```

## Nintendo DS

Edit `include/multiplayer_config.h` and set `MULTIPLAYER_SERVER_IP` to the server's IPv4 address, then rebuild with `make`. Use the server's private LAN address when the DS and PC are on the same network. For play over the Internet, use a publicly reachable server address and forward TCP port `4242` on the router to the Linux PC; a VPS is another option when the home connection is behind carrier-grade NAT.

The DS must have compatible Wi-Fi credentials saved in its firmware settings. `dswifi9` compatibility is limited compared with modern Wi-Fi clients; use a compatible 2.4 GHz access point and security mode if association fails.

## Protocol and limits

The wire protocol uses binary TCP messages: the client sends hello, position updates, chunk requests, a world-ready signal, and block edits; the server assigns a player ID and streams chunk segments, player updates, block edits, and disconnect events. Positions use signed 16-bit integers in hundredths of a block. Global block edits use signed 16-bit world X/Z coordinates and an unsigned Y coordinate from 0 to 255, so streamed chunks and negative coordinates synchronize. The client asks the server for the spawn chunk before gameplay, then signals world-ready to receive the saved edit snapshot.

Player positions are saturated to roughly +-327 blocks because they are sent as signed 16-bit hundredths of a block. Chunk coordinates use signed 16-bit values. Block edits support X/Z from -32768 through 32767 and Y from 0 through 255. The distributed SQLite block worker stores global edits; without a worker, the relay retains them in memory until it exits. Older clients using chunk-local block packets remain supported for edits in chunk (0,0).

There is no authentication or encryption. Expose the port only on networks you trust. Server state is in memory and resets when the process exits.

Run the local protocol and relay tests with:

```sh
python3 -m unittest discover -s server -p 'test_*.py'
```
