#pragma once

#include <stdint.h>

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
void multiplayerUpdate(float x, float y, float z);
void multiplayerSendBlock(uint8_t x, uint8_t y, uint8_t z, uint8_t block);
const MultiplayerPlayer* multiplayerPlayers();
void multiplayerRenderPlayers();