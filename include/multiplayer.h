#pragma once

#include <stdint.h>
#include "chunk.h"

#define MULTIPLAYER_MAX_PLAYERS 8

struct MultiplayerPlayer {
    bool active;
    float x;
    float y;
    float z;
};

bool multiplayerInit();
bool multiplayerTransportOpen();
bool multiplayerConnected();
uint8_t multiplayerPlayerId();
void multiplayerWorldReady();
bool multiplayerRequestChunk(int chunkX, int chunkZ);
bool multiplayerTakeChunk(int chunkX, int chunkZ, uint8_t* blocks);
void multiplayerUpdate(float x, float y, float z);
void multiplayerSendBlock(int x, int y, int z, uint8_t block);
const MultiplayerPlayer* multiplayerPlayers();
void multiplayerRenderPlayers();