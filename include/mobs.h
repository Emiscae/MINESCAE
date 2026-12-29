#pragma once
#include <stdint.h>
#include "entity.h"

// Animais da Beta: nascem na grama, andam, pulam, apanham e morrem.
#define MAX_ANIMALS 8

void mobsReset(uint32_t seed);
void mobsSpawn(float x, float z);    // chamar a cada tick: nascimento natural
int mobsCount();

// Anda no rumo animal.targetYaw com a física de um mob (pula obstáculos, boia).
void walkEntity(Entity& e, float accel);

void animalTick(Entity& e);
void animalHurt(Entity& e, float dx, float dz);
