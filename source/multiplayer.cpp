#include <nds.h>
#include <dswifi9.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <string.h>

#include "multiplayer.h"
#include "multiplayer_config.h"
#include "render.h"

extern uint8_t Chunk[16][128][16];

namespace {
const int kPacketHello = 0x01;
const int kPacketPlayer = 0x02;
const int kPacketBlock = 0x03;
const int kPacketWelcome = 0x81;
const int kPacketRemotePlayer = 0x82;
const int kPacketRemoteBlock = 0x83;
const int kPacketPlayerLeft = 0x84;
const int kReceiveBufferSize = 512;

int socketHandle = -1;
uint8_t assignedPlayerId = 0;
uint8_t receiveBuffer[kReceiveBufferSize];
int receiveLength = 0;
int frameCounter = 0;
MultiplayerPlayer remotePlayers[MULTIPLAYER_MAX_PLAYERS + 1] = {};

int16_t readInt16(const uint8_t* data) {
    return static_cast<int16_t>(static_cast<uint16_t>(data[0]) |
                                (static_cast<uint16_t>(data[1]) << 8));
}

void writeInt16(uint8_t* data, int16_t value) {
    const uint16_t bits = static_cast<uint16_t>(value);
    data[0] = static_cast<uint8_t>(bits & 0xff);
    data[1] = static_cast<uint8_t>(bits >> 8);
}

int packetLength(uint8_t type) {
    switch (type) {
        case kPacketWelcome: return 2;
        case kPacketRemotePlayer: return 8;
        case kPacketRemoteBlock: return 5;
        case kPacketPlayerLeft: return 2;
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
    } else if (packet[0] == kPacketRemoteBlock) {
        if (packet[1] < 16 && packet[2] < 128 && packet[3] < 16) {
            Chunk[packet[1]][packet[2]][packet[3]] = packet[4];
            markChunkDisplayListsDirtyForBlock(packet[2]);
        }
    } else if (packet[0] == kPacketPlayerLeft && id > 0 && id <= MULTIPLAYER_MAX_PLAYERS) {
        remotePlayers[id].active = false;
    }
}

void receivePackets() {
    uint8_t incoming[256];
    for (int attempt = 0; attempt < 4 && socketHandle >= 0; ++attempt) {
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
    if (!Wifi_InitDefault(WFC_CONNECT)) return false;

    int waitFrames = 0;
    while (Wifi_AssocStatus() != ASSOCSTATUS_ASSOCIATED && waitFrames < 600) {
        swiWaitForVBlank();
        ++waitFrames;
    }
    if (Wifi_AssocStatus() != ASSOCSTATUS_ASSOCIATED) return false;

    socketHandle = socket(AF_INET, SOCK_STREAM, 0);
    if (socketHandle < 0) return false;

    sockaddr_in serverAddress = {};
    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons(MULTIPLAYER_SERVER_PORT);
    if (inet_aton(MULTIPLAYER_SERVER_IP, &serverAddress.sin_addr) == 0 ||
        connect(socketHandle, reinterpret_cast<sockaddr*>(&serverAddress), sizeof(serverAddress)) < 0) {
        disconnectSocket();
        return false;
    }

    const uint8_t hello = kPacketHello;
    if (!sendPacket(&hello, 1)) {
        disconnectSocket();
        return false;
    }
    receivePackets();
    return socketHandle >= 0;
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

void multiplayerUpdate(float x, float y, float z) {
    if (socketHandle < 0) return;
    if (++frameCounter % 3 == 0) {
        uint8_t packet[7];
        packet[0] = kPacketPlayer;
        writeInt16(packet + 1, static_cast<int16_t>(x * 100.0f));
        writeInt16(packet + 3, static_cast<int16_t>(y * 100.0f));
        writeInt16(packet + 5, static_cast<int16_t>(z * 100.0f));
        if (!sendPacket(packet, sizeof(packet))) {
            disconnectSocket();
            return;
        }
    }
    receivePackets();
}

void multiplayerSendBlock(uint8_t x, uint8_t y, uint8_t z, uint8_t block) {
    if (socketHandle < 0) return;
    const uint8_t packet[5] = {kPacketBlock, x, y, z, block};
    if (!sendPacket(packet, sizeof(packet))) disconnectSocket();
}

const MultiplayerPlayer* multiplayerPlayers() {
    return remotePlayers;
}

void multiplayerRenderPlayers() {
    glDisable(GL_TEXTURE_2D);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG);
    for (int id = 1; id <= MULTIPLAYER_MAX_PLAYERS; ++id) {
        if (!remotePlayers[id].active) continue;

        glPushMatrix();
        glTranslatef32(floattof32(remotePlayers[id].x),
                       floattof32(remotePlayers[id].y),
                       floattof32(remotePlayers[id].z));
        glColor(RGB15((id * 9) % 31, 24, 8));
        glBegin(GL_QUAD);
        const float vertices[8][3] = {
            {-0.3f, 0.0f, -0.3f}, {0.3f, 0.0f, -0.3f},
            {0.3f, 0.0f, 0.3f}, {-0.3f, 0.0f, 0.3f},
            {-0.3f, 1.8f, -0.3f}, {0.3f, 1.8f, -0.3f},
            {0.3f, 1.8f, 0.3f}, {-0.3f, 1.8f, 0.3f}
        };
        const uint8_t faces[6][4] = {
            {0, 1, 2, 3}, {4, 7, 6, 5}, {0, 4, 5, 1},
            {1, 5, 6, 2}, {2, 6, 7, 3}, {3, 7, 4, 0}
        };
        for (int face = 0; face < 6; ++face) {
            for (int corner = 0; corner < 4; ++corner) {
                const float* vertex = vertices[faces[face][corner]];
                glVertex3v16(floattov16(vertex[0]), floattov16(vertex[1]), floattov16(vertex[2]));
            }
        }
        glEnd();
        glPopMatrix(1);
    }
    glColor(RGB15(31, 31, 31));
    glEnable(GL_TEXTURE_2D);
}