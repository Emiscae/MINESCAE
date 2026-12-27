#pragma once
#include <stdint.h>

#define CHUNK_SIZE 16
#define CHUNK_HEIGHT 128   // como na Beta; mudar exige ajustar lightIndex e o servidor

// Geração de terreno de UM chunk. Determinística: o mesmo (chunkX, chunkZ) e a
// mesma seed sempre produzem os mesmos blocos.
//
// Como o DS não tem FPU e o terreno usa double, gerar um chunk de uma vez leva
// centenas de ms. Por isso a geração é dividida em passos pequenos
// (chunkGenBegin + chunkGenStep) que o mundo executa aos poucos, um ou dois por frame.

void chunkGenInit(uint64_t seed);

// Começa a gerar o chunk (chunkX, chunkZ) dentro de `blocks`.
void chunkGenBegin(int chunkX, int chunkZ, uint8_t blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE]);

// Executa um passo. Retorna true quando o chunk terminou de ser gerado.
bool chunkGenStep();
int chunkGenStage();     // etapa atual, para o medidor (< 20 terreno, >= 20 decoração)

// Atalho: gera o chunk inteiro de uma vez (bloqueante).
void chunkGenerate(int chunkX, int chunkZ, uint8_t blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE]);
