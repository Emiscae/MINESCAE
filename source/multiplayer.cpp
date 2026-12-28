#include <nds.h>
#include <dswifi9.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>

#include "multiplayer.h"
#include "multiplayer_config.h"
#include "player_model.h"
#include "world.h"

namespace {
const int kPacketHello = 0x01;
const int kPacketPlayer = 0x02;
const int kPacketBlock = 0x03;
const int kPacketWorldBlock = 0x04;
const int kPacketWorldReady = 0x05;
const int kPacketChunkRequest = 0x06;
const int kPacketWelcome = 0x81;
const int kPacketRemotePlayer = 0x82;
const int kPacketRemoteBlock = 0x83;
const int kPacketPlayerLeft = 0x84;
const int kPacketRemoteWorldBlock = 0x85;
const int kPacketChunkData = 0x86;
const int kPacketSkin = 0x07;
const int kPacketRemoteSkin = 0x87;
const int kSkinBytes = 64 * 32 * 2;
const int kSkinSegmentBytes = 128;
const int kReceiveBufferSize = 1024;
const int kChunkByteCount = CHUNK_SIZE * CHUNK_HEIGHT * CHUNK_SIZE;
const int kChunkSegmentBytes = 256;

// Diagnóstico: mostra na tela em qual etapa a conexão está / parou.
void step(const char* text) { iprintf("%s\n", text); }

int socketHandle = -1;
uint8_t assignedPlayerId = 0;
uint8_t receiveBuffer[kReceiveBufferSize];
int receiveLength = 0;
int frameCounter = 0;
MultiplayerPlayer remotePlayers[MULTIPLAYER_MAX_PLAYERS + 1] = {};
uint8_t receivedChunk[kChunkByteCount];
uint8_t remoteSkins[MULTIPLAYER_MAX_PLAYERS + 1][kSkinBytes] __attribute__((aligned(4)));
int requestedChunkX = 0;
int requestedChunkZ = 0;
int receivedChunkSegments = 0;
bool chunkRequestPending = false;
bool chunkResponseReady = false;

int16_t readInt16(const uint8_t* data) {
    return static_cast<int16_t>(static_cast<uint16_t>(data[0]) |
                                (static_cast<uint16_t>(data[1]) << 8));
}

// Posições em centésimos de bloco cabem em int16 só até ~327 blocos; além disso
// satura em vez de dar a volta (o protocolo ainda não conhece chunks).
int16_t clampToInt16(float v) {
    if (v > 32767.0f) return 32767;
    if (v < -32768.0f) return -32768;
    return static_cast<int16_t>(v);
}

void writeInt16(uint8_t* data, int16_t value) {
    const uint16_t bits = static_cast<uint16_t>(value);
    data[0] = static_cast<uint8_t>(bits & 0xff);
    data[1] = static_cast<uint8_t>(bits >> 8);
}

int packetLength(uint8_t type) {
    switch (type) {
        case kPacketWelcome: return 2;
        case kPacketRemotePlayer: return 10;
        case kPacketRemoteBlock: return 5;
        case kPacketPlayerLeft: return 2;
        case kPacketRemoteWorldBlock: return 7;
        case kPacketChunkData: return 6 + kChunkSegmentBytes;
        case kPacketRemoteSkin: return 3 + kSkinSegmentBytes;
        default: return -1;
    }
}

bool sendPacket(const uint8_t* packet, int length) {
    int sent = 0;
    while (sent < length) {
        const int result = send(socketHandle, packet + sent, length - sent, 0);
        if (result <= 0) return false;
        sent += result;
    }
    return true;
}

void disconnectSocket() {
    if (socketHandle >= 0) closesocket(socketHandle);
    socketHandle = -1;
    assignedPlayerId = 0;
    receiveLength = 0;
    chunkRequestPending = false;
    chunkResponseReady = false;
    receivedChunkSegments = 0;
    memset(remotePlayers, 0, sizeof(remotePlayers));
}

void processPacket(const uint8_t* packet) {
    const uint8_t id = packet[1];
    if (packet[0] == kPacketWelcome) {
        if (id == 0) {
            disconnectSocket();
            return;
        }
        assignedPlayerId = id;
    } else if (packet[0] == kPacketRemotePlayer && id > 0 && id <= MULTIPLAYER_MAX_PLAYERS) {
        remotePlayers[id].active = true;
        remotePlayers[id].x = readInt16(packet + 2) / 100.0f;
        remotePlayers[id].y = readInt16(packet + 4) / 100.0f;
        remotePlayers[id].z = readInt16(packet + 6) / 100.0f;
        remotePlayers[id].yaw = packet[8] * (6.2831853f / 256.0f);
        // O byte do pitch vem em passos de 3 graus, com +64 quando está agachado.
        const int look = (int8_t)packet[9];
        remotePlayers[id].sneaking = look >= 48;
        remotePlayers[id].pitch = (look - (look >= 48 ? 64 : 0)) * 3;
    } else if (packet[0] == kPacketRemoteSkin && id > 0 && id <= MULTIPLAYER_MAX_PLAYERS) {
        const int segment = packet[2];
        if (segment >= kSkinBytes / kSkinSegmentBytes) return;
        memcpy(remoteSkins[id] + segment * kSkinSegmentBytes, packet + 3, kSkinSegmentBytes);
        if (segment == kSkinBytes / kSkinSegmentBytes - 1) playerModelSetSkin(id, remoteSkins[id]);
    } else if (packet[0] == kPacketRemoteBlock) {
        // O protocolo usa coordenadas locais do chunk (0,0), que coincidem com as do mundo.
        // allowUnloaded: se o jogador estiver longe, a edição é aplicada quando o chunk carregar.
        if (packet[1] < 16 && packet[2] < CHUNK_HEIGHT && packet[3] < 16) {
            worldSetBlock(packet[1], packet[2], packet[3], packet[4], true);
        }
    } else if (packet[0] == kPacketRemoteWorldBlock) {
        const int x = readInt16(packet + 1);
        const int y = packet[3];
        const int z = readInt16(packet + 4);
        if (y < CHUNK_HEIGHT) worldSetBlock(x, y, z, packet[6], true);
    } else if (packet[0] == kPacketChunkData) {
        const int chunkX = readInt16(packet + 1);
        const int chunkZ = readInt16(packet + 3);
        const int segment = packet[5];
        if (!chunkRequestPending || chunkX != requestedChunkX || chunkZ != requestedChunkZ)
            return;
        if (segment != receivedChunkSegments || segment >= kChunkByteCount / kChunkSegmentBytes) {
            disconnectSocket();
            return;
        }
        memcpy(receivedChunk + segment * kChunkSegmentBytes, packet + 6, kChunkSegmentBytes);
        if (++receivedChunkSegments == kChunkByteCount / kChunkSegmentBytes)
            chunkResponseReady = true;
    } else if (packet[0] == kPacketPlayerLeft && id > 0 && id <= MULTIPLAYER_MAX_PLAYERS) {
        remotePlayers[id].active = false;
        playerModelSetSkin(id, nullptr);     // o número pode ir para outra pessoa
    }
}

void receivePackets() {
    uint8_t incoming[256];
    for (int attempt = 0; attempt < 16 && socketHandle >= 0; ++attempt) {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(socketHandle, &readSet);
        timeval pollTimeout = {0, 0};
        const int ready = select(socketHandle + 1, &readSet, 0, 0, &pollTimeout);
        if (ready == 0) return;
        if (ready < 0) {
            if (errno != EINTR) disconnectSocket();
            return;
        }

        const int count = recv(socketHandle, incoming, sizeof(incoming), 0);
        if (count < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) disconnectSocket();
            return;
        }
        if (count == 0) {
            disconnectSocket();
            return;
        }
        if (receiveLength + count > kReceiveBufferSize) {
            disconnectSocket();
            return;
        }
        memcpy(receiveBuffer + receiveLength, incoming, count);
        receiveLength += count;

        while (receiveLength > 0) {
            const int length = packetLength(receiveBuffer[0]);
            if (length < 0) {
                disconnectSocket();
                return;
            }
            if (receiveLength < length) break;
            processPacket(receiveBuffer);
            if (socketHandle < 0) return;
            receiveLength -= length;
            memmove(receiveBuffer, receiveBuffer + length, receiveLength);
        }
    }
}
}

bool multiplayerInit() {
    step("[1/5] Iniciando Wi-Fi...");
    if (!Wifi_InitDefault(INIT_ONLY)) { step("ERRO: Wifi_InitDefault"); return false; }
    Wifi_AutoConnect();

    step("[2/5] Associando ao AP...");
    int waitFrames = 0;
    while (Wifi_AssocStatus() != ASSOCSTATUS_ASSOCIATED && waitFrames < 600) {
        if (Wifi_AssocStatus() == ASSOCSTATUS_CANNOTCONNECT) break;
        swiWaitForVBlank();
        ++waitFrames;
    }
    if (Wifi_AssocStatus() != ASSOCSTATUS_ASSOCIATED) {
        iprintf("ERRO: Wi-Fi nao associou\n(status %d)\n", (int)Wifi_AssocStatus());
        return false;
    }

    step("[3/5] Criando socket...");
    socketHandle = socket(AF_INET, SOCK_STREAM, 0);
    if (socketHandle < 0) { step("ERRO: socket()"); return false; }

    int nonBlocking = 1;
    if (ioctl(socketHandle, FIONBIO, &nonBlocking) < 0) {
        disconnectSocket();
        return false;
    }

    sockaddr_in serverAddress = {};
    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons(MULTIPLAYER_SERVER_PORT);
    if (inet_aton(MULTIPLAYER_SERVER_IP, &serverAddress.sin_addr) == 0) {
        disconnectSocket();
        return false;
    }

    iprintf("[4/5] Conectando a\n%s:%d...\n", MULTIPLAYER_SERVER_IP, MULTIPLAYER_SERVER_PORT);
    const int connectResult = connect(
        socketHandle, reinterpret_cast<sockaddr*>(&serverAddress), sizeof(serverAddress));
    if (connectResult < 0 && errno != EINPROGRESS && errno != EWOULDBLOCK && errno != EAGAIN) {
        iprintf("ERRO: connect() errno=%d\n", errno);
        disconnectSocket();
        return false;
    }

    bool connected = connectResult == 0;
    for (int attempt = 0; attempt < 300 && !connected; ++attempt) {
        fd_set writeSet;
        FD_ZERO(&writeSet);
        FD_SET(socketHandle, &writeSet);
        timeval pollTimeout = {0, 0};
        const int ready = select(socketHandle + 1, 0, &writeSet, 0, &pollTimeout);
        if (ready < 0) {
            if (errno == EINTR) continue;
            disconnectSocket();
            return false;
        }
        if (ready > 0) {
            int socketError = 0;
            socklen_t errorLength = sizeof(socketError);
            if (getsockopt(socketHandle, SOL_SOCKET, SO_ERROR, &socketError, &errorLength) < 0 ||
                socketError != 0) {
                iprintf("ERRO: SO_ERROR=%d errno=%d\n", socketError, errno);
                disconnectSocket();
                return false;
            }
            connected = true;
        } else {
            swiWaitForVBlank();
        }
    }
    if (!connected) {
        step("ERRO: timeout no connect\n(IP/firewall/servidor?)");
        disconnectSocket();
        return false;
    }

    int blocking = 0;
    if (ioctl(socketHandle, FIONBIO, &blocking) < 0) {
        disconnectSocket();
        return false;
    }

    step("[5/5] Enviando hello...");
    const uint8_t hello = kPacketHello;
    if (!sendPacket(&hello, 1)) {
        step("ERRO: send(hello)");
        disconnectSocket();
        return false;
    }
    // Espera o welcome (até ~2 s) para multiplayerConnected() já valer ao entrar no jogo.
    for (int i = 0; i < 120 && socketHandle >= 0 && assignedPlayerId == 0; ++i) {
        receivePackets();
        swiWaitForVBlank();
    }
    if (socketHandle < 0) {
        step("ERRO: servidor recusou/fechou");
        return false;
    }
    if (assignedPlayerId == 0) {
        step("ERRO: timeout aguardando welcome");
        disconnectSocket();
        return false;
    }
    return true;
}

bool multiplayerConnected() {
    return socketHandle >= 0 && assignedPlayerId != 0;
}

bool multiplayerTransportOpen() {
    return socketHandle >= 0;
}

uint8_t multiplayerPlayerId() {
    return assignedPlayerId;
}

bool multiplayerRequestChunk(int chunkX, int chunkZ) {
    if (!multiplayerConnected()) return false;
    if (chunkRequestPending)
        return requestedChunkX == chunkX && requestedChunkZ == chunkZ;
    uint8_t packet[5] = {kPacketChunkRequest, 0, 0, 0, 0};
    writeInt16(packet + 1, static_cast<int16_t>(chunkX));
    writeInt16(packet + 3, static_cast<int16_t>(chunkZ));
    requestedChunkX = chunkX;
    requestedChunkZ = chunkZ;
    receivedChunkSegments = 0;
    chunkResponseReady = false;
    chunkRequestPending = true;
    if (!sendPacket(packet, sizeof(packet))) {
        disconnectSocket();
        return false;
    }
    return true;
}

bool multiplayerTakeChunk(int chunkX, int chunkZ, uint8_t* blocks) {
    if (!chunkResponseReady || chunkX != requestedChunkX || chunkZ != requestedChunkZ)
        return false;
    memcpy(blocks, receivedChunk, kChunkByteCount);
    chunkRequestPending = false;
    chunkResponseReady = false;
    receivedChunkSegments = 0;
    return true;
}

void multiplayerWorldReady() {
    if (!multiplayerConnected()) return;
    const uint8_t packet = kPacketWorldReady;
    if (!sendPacket(&packet, 1)) disconnectSocket();
}

void multiplayerSendSkin(const uint8_t* skin) {
    if (!multiplayerConnected()) return;
    for (int i = 0; i < kSkinBytes / kSkinSegmentBytes; i++) {
        uint8_t packet[2 + kSkinSegmentBytes] = {kPacketSkin, static_cast<uint8_t>(i)};
        memcpy(packet + 2, skin + i * kSkinSegmentBytes, kSkinSegmentBytes);
        if (!sendPacket(packet, sizeof(packet))) {
            disconnectSocket();
            return;
        }
    }
}

void multiplayerUpdate(float x, float y, float z, float camRotX, float camRotY, bool sneaking) {
    if (socketHandle < 0) return;
    if (++frameCounter % 3 == 0) {
        uint8_t packet[9];
        packet[0] = kPacketPlayer;
        writeInt16(packet + 1, clampToInt16(x * 100.0f));
        writeInt16(packet + 3, clampToInt16(y * 100.0f));
        writeInt16(packet + 5, clampToInt16(z * 100.0f));
        // A câmera olha para -z quando camRotY = 0; o modelo com yaw 0 olha para +z.
        packet[7] = (uint8_t)(((int)((180.0f - camRotY) * (256.0f / 360.0f))) & 255);
        const int pitch = (int)camRotX;
        packet[8] = (uint8_t)(int8_t)((pitch > 90 ? 90 : pitch < -90 ? -90 : pitch) / 3 +
                                      (sneaking ? 64 : 0));
        if (!sendPacket(packet, sizeof(packet))) {
            disconnectSocket();
            return;
        }
    }
    receivePackets();
}

void multiplayerSendBlock(int x, int y, int z, uint8_t block) {
    if (socketHandle < 0) return;
    if (x < -32768 || x > 32767 || y < 0 || y >= 128 || z < -32768 || z > 32767) return;
    uint8_t packet[7] = {kPacketWorldBlock, 0, 0, static_cast<uint8_t>(y), 0, 0, block};
    writeInt16(packet + 1, static_cast<int16_t>(x));
    writeInt16(packet + 4, static_cast<int16_t>(z));
    if (!sendPacket(packet, sizeof(packet))) disconnectSocket();
}

const MultiplayerPlayer* multiplayerPlayers() {
    return remotePlayers;
}

void multiplayerRenderPlayers() {
    bool any = false;
    for (int id = 1; id <= MULTIPLAYER_MAX_PLAYERS; ++id) {
        if (!remotePlayers[id].active) { playerModelReset(id); continue; }
        const MultiplayerPlayer& p = remotePlayers[id];
        playerModelDraw(id, p.x, p.y, p.z, p.yaw, p.pitch, false, p.sneaking);
        any = true;
    }
    if (any) playerModelFinish();
}
