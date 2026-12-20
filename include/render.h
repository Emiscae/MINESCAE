#pragma once
#include <stdlib.h>
#include <stdint.h>

#include "chunk.h"

// A malha de cada chunk é dividida em faixas horizontais (bands) de 8 blocos de
// altura e em 4 quadrantes de 8x8, porque os vértices das display lists são v16
// (faixa de -8 a +8) e ficam centralizados em cada pedaço de 8x8x8.
#define MESH_BAND_HEIGHT 8
#define MESH_BAND_COUNT (CHUNK_HEIGHT / MESH_BAND_HEIGHT)
#define MESH_QUADRANTS 4

typedef uint8_t (*BlockData)[CHUNK_HEIGHT][CHUNK_SIZE];
typedef const uint8_t (*ConstBlockData)[CHUNK_HEIGHT][CHUNK_SIZE];

// Chunks vizinhos, usados para decidir se uma face na borda do chunk é visível.
// nullptr = vizinho ainda não gerado (a face da borda é escondida).
struct ChunkNeighbors {
    ConstBlockData negX;
    ConstBlockData posX;
    ConstBlockData negZ;
    ConstBlockData posZ;
};

struct ChunkMesh {
    uint32_t* lists[MESH_BAND_COUNT][MESH_QUADRANTS];
};

void renderBlock(int x, int y, int z, uint8_t Chunk[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE]);

void meshFree(ChunkMesh& mesh);
void meshRebuildBand(ChunkMesh& mesh, ConstBlockData blocks, const ChunkNeighbors& neighbors, int band);

// Desenha as faixas [minBand, maxBand] do chunk cuja origem no mundo é (originX, 0, originZ).
// Retorna false se o limite de polígonos/vértices do hardware foi atingido
// (quem chama deve parar de desenhar chunks nesse frame).
bool meshDraw(const ChunkMesh& mesh, int originX, int originZ, int minBand, int maxBand);
