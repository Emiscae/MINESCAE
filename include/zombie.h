#pragma once
#include <stdint.h>
#include "entity.h"

#define MAX_ZOMBIES 5

void zombiesReset(uint32_t seed);
void zombiesSpawn(float x, float y, float z);   // chamar a cada tick: nascem no escuro
int zombiesCount();

void zombieTick(Entity& e);
void zombieHurt(Entity& e, float dx, float dz);
