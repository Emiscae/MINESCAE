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

// Ocultar cavernas: 1 = ligado (menos polígonos), 0 = desligado (desenha todas).
#define CAVE_CULLING 1
// Com o ocultamento ligado: quantos blocos caverna adentro, a partir de uma
// abertura para o céu, ainda são desenhados. Maior = menos agressivo.
#define CAVE_VISIBLE_DEPTH 8

// Greedy meshing: 1 = une faces iguais vizinhas em um quad só (menos polígonos).
#define GREEDY_MESHING 1

// Cria as texturas 16x16 repetíveis usadas pelos quads unidos. atlas = 256x256 na RAM;
// o atlas tem que ser a textura ativa na chamada (e é deixado ativo no fim).
// Para quem troca de textura poder voltar ao atlas.
void renderSetAtlas(int texture);
void renderBindAtlas();

void renderInitTileTextures(const uint16_t* atlas, int atlasTexture);

typedef uint8_t (*BlockData)[CHUNK_HEIGHT][CHUNK_SIZE];
typedef const uint8_t (*ConstBlockData)[CHUNK_HEIGHT][CHUNK_SIZE];

// Um bit por bloco (bit z de open[x][y]): ar que se alcança a partir do céu.
struct OpenMask { uint16_t open[CHUNK_SIZE][CHUNK_HEIGHT]; };

void meshComputeOpen(ConstBlockData blocks, OpenMask& mask);

// Chunks vizinhos, usados para decidir se uma face na borda do chunk é visível.
// nullptr = vizinho ainda não gerado (a face da borda é escondida).
struct ChunkNeighbors {
    ConstBlockData negX;
    ConstBlockData posX;
    ConstBlockData negZ;
    ConstBlockData posZ;
    const uint8_t* light;          // luz do chunk (nullptr = tudo claro)
    const uint8_t* sideLight[4];   // vizinhos -x, +x, -z, +z
    ConstBlockData diag[4];     // (-x,-z), (+x,-z), (-x,+z), (+x,+z): inclinação dos líquidos
    // Visibilidade de cavernas: máscara do chunk e dos vizinhos (negX, posX, negZ, posZ).
    // own == nullptr desenha tudo (jogador debaixo da terra).
    const OpenMask* own;
    const OpenMask* side[4];
};

#include "blocks.h"

#define BLOCK_AIR AIR
#define BLOCK_COBWEB COBWEB

// Blocos desenhados como dois planos diagonais (teia, plantas, flores).
inline bool blockIsCrossed(uint8_t block) { return block == COBWEB || blockIsPlant(block); }

// true se o bloco esconde a face do vizinho que encosta nele.
inline bool blockOccludes(uint8_t block) {
    return block != AIR && block != GLASS && block != CACTUS && !blockIsCrossed(block) && !blockIsPartial(block)
        && !blockIsLiquid(block);
}

// Câmera em ponto fixo, para descartar pedaços fora da tela.
struct ViewCone {
    int eyeX, eyeY, eyeZ;                  // blocos em Q4
    int fx, fy, fz, rx, rz, ux, uy, uz;    // direções em Q12
};

struct ChunkMesh {
    uint32_t* lists[MESH_BAND_COUNT][MESH_QUADRANTS];    // Solid Mesh (POLY_CULL_BACK)
    uint32_t* crossed[MESH_BAND_COUNT][MESH_QUADRANTS];  // Crossed Mesh (POLY_CULL_NONE)
};

// Tile do atlas de uma face do bloco, para os ícones (1 e 2 = lados, 5 = topo).
void blockIconTile(uint8_t block, int face, int* tileX, int* tileY);

void renderBlock(int x, int y, int z, uint8_t Chunk[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE]);

void meshFree(ChunkMesh& mesh);
void meshFreeBand(ChunkMesh& mesh, int band);
void meshRebuildBand(ChunkMesh& mesh, ConstBlockData blocks, const ChunkNeighbors& neighbors,
                     int originX, int originZ, int band, int quadrant);

// Desenha as faixas [minBand, maxBand] do chunk cuja origem no mundo é (originX, 0, originZ).
// Retorna false se o limite de polígonos/vértices do hardware foi atingido
// (quem chama deve parar de desenhar chunks nesse frame).
bool meshDraw(const ChunkMesh& mesh, int originX, int originZ, int minBand, int maxBand, const ViewCone& view);

// Igual a meshDraw, para a Crossed Mesh. Deixa o estado de polígono em CULL_NONE:
// quem chama deve restaurar o formato depois.
bool meshDrawCrossed(const ChunkMesh& mesh, int originX, int originZ, int minBand, int maxBand,
                     const ViewCone& view);
