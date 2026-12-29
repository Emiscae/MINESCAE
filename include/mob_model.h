#pragma once
#include <stdint.h>

#define MOB_SKINS 6                       // porco, vaca, ovelha, lã, galinha, zumbi
#define MOB_SKIN_BYTES (64 * 32 * 2)

void mobModelInit(const uint8_t* skins);  // envia as texturas para a VRAM D
// Funções de desenho usadas na tabela de entidades.
struct Entity;
void drawPig(const Entity& e);
void drawCow(const Entity& e);
void drawSheep(const Entity& e);
void drawChicken(const Entity& e);
void drawZombie(const Entity& e);
