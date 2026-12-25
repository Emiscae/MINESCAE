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

// IDs de blocos com tratamento especial na renderização.
#define BLOCK_AIR 0
#define BLOCK_GRASS 2
#define BLOCK_LEAVES 18
#define BLOCK_COBWEB 14
#define BLOCK_GLASS 16
#define BLOCK_CACTUS 21

// Blocos desenhados como dois planos diagonais (futuramente plantas e flores).
inline bool blockIsCrossed(uint8_t block) { return block == BLOCK_COBWEB; }

// true se o bloco esconde a face do vizinho que encosta nele.
inline bool blockOccludes(uint8_t block) {
    return block != BLOCK_AIR && block != BLOCK_GLASS && block != BLOCK_CACTUS && !blockIsCrossed(block);
}

struct ChunkMesh {
    uint32_t* lists[MESH_BAND_COUNT][MESH_QUADRANTS];    // Solid Mesh (POLY_CULL_BACK)
    uint32_t* crossed[MESH_BAND_COUNT][MESH_QUADRANTS];  // Crossed Mesh (POLY_CULL_NONE)
};

void renderBlock(int x, int y, int z, uint8_t Chunk[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE]);

void meshFree(ChunkMesh& mesh);
void meshRebuildBand(ChunkMesh& mesh, ConstBlockData blocks, const ChunkNeighbors& neighbors,
                     int originX, int originZ, int band);

// Desenha as faixas [minBand, maxBand] do chunk cuja origem no mundo é (originX, 0, originZ).
// Retorna false se o limite de polígonos/vértices do hardware foi atingido
// (quem chama deve parar de desenhar chunks nesse frame).
bool meshDraw(const ChunkMesh& mesh, int originX, int originZ, int minBand, int maxBand);

// Igual a meshDraw, para a Crossed Mesh. Deixa o estado de polígono em CULL_NONE:
// quem chama deve restaurar o formato depois.
bool meshDrawCrossed(const ChunkMesh& mesh, int originX, int originZ, int minBand, int maxBand);
