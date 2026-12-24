#pragma once
#include <stdint.h>

void biomeInit(uint64_t seed);

// Cores RGB15 do bioma na coluna (x, z) do mundo.
uint16_t biomeGrassColor(int x, int z);
uint16_t biomeFoliageColor(int x, int z);
