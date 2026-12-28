#pragma once

#include <stdint.h>
#include "chunk.h"

#define MULTIPLAYER_MAX_PLAYERS 8

struct MultiplayerPlayer {
    bool active;
    float x;
    float y;
    float z;
    float yaw;      // para onde olha, em radianos (0 = +z)
    float pitch;    // em graus, positivo = para baixo
    bool sneaking;
};

bool multiplayerInit();
bool multiplayerTransportOpen();
bool multiplayerConnected();
uint8_t multiplayerPlayerId();
void multiplayerWorldReady();
// Envia a própria skin (64x32 RGBA5551, 4096 bytes); o servidor a repassa aos outros.
void multiplayerSendSkin(const uint8_t* skin);
bool multiplayerRequestChunk(int chunkX, int chunkZ);
bool multiplayerTakeChunk(int chunkX, int chunkZ, uint8_t* blocks);
// camRotX / camRotY: ângulos da câmera em graus.
void multiplayerUpdate(float x, float y, float z, float camRotX = 0, float camRotY = 0,
                       bool sneaking = false);
void multiplayerSendBlock(int x, int y, int z, uint8_t block);
const MultiplayerPlayer* multiplayerPlayers();
void multiplayerRenderPlayers();