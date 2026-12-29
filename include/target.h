#pragma once
#include <stdint.h>
#include "physics.h"

#define REACH 5.0f

struct BlockHit {
    int x, y, z;       // célula atingida
    int nx, ny, nz;    // face atingida (0,0,0 se o olho está dentro da caixa)
    uint8_t block;
    Aabb box;          // caixa de seleção, em coordenadas do mundo
    float distance;    // do olho até a face atingida
};

// Primeiro bloco cuja caixa de seleção o raio atravessa. (dx, dy, dz) é unitário.
bool raycastBlock(float ox, float oy, float oz, float dx, float dy, float dz, BlockHit* hit);
