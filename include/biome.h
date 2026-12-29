#pragma once
#include <stdint.h>

enum Biome : uint8_t {
    BIOME_RAINFOREST, BIOME_SWAMPLAND, BIOME_SEASONAL_FOREST, BIOME_FOREST, BIOME_SAVANNA,
    BIOME_SHRUBLAND, BIOME_TAIGA, BIOME_DESERT, BIOME_PLAINS, BIOME_TUNDRA
};

struct Climate { double temperature, humidity; };

void biomeInit(uint64_t seed);

// Temperatura e umidade (0..1) da Beta 1.7.3 na coluna (x, z) do mundo.
Climate biomeClimate(int x, int z);
Biome biomeFromClimate(const Climate& c);

// Versões inteiras Q16 (1.0 = 65536), usadas pelo gerador sem ponto flutuante.
void biomeClimateQ16(int x, int z, int32_t& temp16, int32_t& hum16);
void biomeClimateCachedQ16(int x, int z, int32_t& temp16, int32_t& hum16);
Biome biomeFromClimateQ16(int32_t temp16, int32_t hum16);
void biomeRememberQ16(int x, int z, int32_t temp16, int32_t hum16);

// Guarda o clima de uma coluna para as cores não precisarem ser recalculadas na malha.
void biomeRemember(int x, int z, const Climate& c);

// Cores RGB15 do bioma na coluna (x, z) do mundo.
uint16_t biomeGrassColor(int x, int z);
uint16_t biomeFoliageColor(int x, int z);
const char* biomeName(int x, int z);