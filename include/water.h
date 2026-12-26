#pragma once
#include <stdint.h>
#include "blocks.h"

// Regras de fluxo da água do Minecraft Beta 1.7.3. O mesmo código roda no DS
// (offline) e no servidor (multiplayer). Um passo = 5 ticks do jogo (0,25 s).

// get devolve o id do bloco, ou -1 se não houver dados (chunk não carregado).
typedef int (*WaterGet)(int x, int y, int z);
typedef void (*WaterSet)(int x, int y, int z, int block);

// Processa UM bloco. Quem chama agenda o bloco e os 6 vizinhos a cada mudança.
void waterTick(int x, int y, int z, WaterGet get, WaterSet set);
