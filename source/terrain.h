#pragma once
#include <stdint.h>

#include "biome.h"
#include "blocks.h"
#include "chunk.h"
#include "noise.h"

// Interface interna do gerador (chunk.cpp = relevo, superfície e cavernas;
// populate.cpp = lagos, minérios, árvores, plantas e neve).
namespace terrain {

typedef uint8_t (*Blocks)[CHUNK_HEIGHT][CHUNK_SIZE];

extern uint64_t worldSeed;
extern NoiseTable treeNoise[8];

// Relevo "puro" (antes de superfície e cavernas) em qualquer lugar do mundo,
// mesmo em chunks não gerados. Usado para decidir a decoração que cruza bordas.
bool solidAt(int x, int y, int z);
int surfaceHeight(int x, int z);          // y do bloco sólido mais alto
bool sandyShore(int x, int z);            // a superfície ali vira areia ou cascalho?

// Garante que a coluna de densidade existe em cache. Retorna true se precisou calcular.
bool prefetchColumn(int chunkX, int chunkZ, int i, int k);

// Seno/cosseno com a mesma quantização da tabela do jogo original.
float mcSin(float v);
float mcCos(float v);

// Sala candidata a masmorra. carved[x][z]: bit i = o bloco em y-1+i foi aberto por caverna.
struct DungeonRoom { int x, y, z, rx, rz; uint8_t carved[9][9]; };

// Refaz as cavernas só para marcar o que elas abrem nas salas, inclusive em chunks
// vizinhos. Um passo por chamada; caveProbeStep() retorna true quando termina.
void caveProbeBegin(DungeonRoom* rooms, int count);
bool caveProbeStep();

void populateBegin(int chunkX, int chunkZ, Blocks blocks);
bool populateStep();
int populateStage();                      // true quando terminou

} // namespace terrain
