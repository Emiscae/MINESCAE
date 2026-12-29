#include <math.h>

#include "target.h"
#include "blocks.h"
#include "world.h"

// Caixa de seleção (mira e contorno) da Beta 1.7.3. Não é a de colisão:
// plantas e tochas não colidem, mas podem ser miradas.
static Aabb selectionBox(uint8_t block, int x, int y, int z) {
    // Em dezesseis avos.
    float x0 = 0, z0 = 0, x1 = 16, y1 = 16, z1 = 16;
    auto column = [&](float inset, float height) {
        x0 = z0 = inset; x1 = z1 = 16 - inset; y1 = height;
    };
    switch (block) {
        case SNOW_LAYER:     y1 = 2; break;
        case STONE_SLAB:     y1 = 8; break;
        case BED:            y1 = 9; break;
        case FARMLAND:       y1 = 15; break;
        case CAKE:           column(1, 8); break;
        case CACTUS:         column(1, 16); break;
        case TRAPDOOR:       y1 = 3; break;
        case REPEATER:
        case RAIL:
        case POWERED_RAIL:
        case DETECTOR_RAIL:  y1 = 2; break;
        case REDSTONE_WIRE:  y1 = 1; break;
        case LADDER:         z1 = 2; break;
        case WOOD_DOOR:
        case WOOD_DOOR_TOP:
        case IRON_DOOR:
        case IRON_DOOR_TOP:  z1 = 3; break;
        case TORCH:
        case REDSTONE_TORCH:
        case LEVER:          column(6.4f, 9.6f); break;
        case TALL_GRASS:
        case FERN:
        case DEAD_BUSH:
        case OAK_SAPLING:
        case SPRUCE_SAPLING:
        case BIRCH_SAPLING:  column(1.6f, 12.8f); break;
        case DANDELION:
        case ROSE:           column(4.8f, 9.6f); break;
        case BROWN_MUSHROOM:
        case RED_MUSHROOM:   column(4.8f, 6.4f); break;
        case SUGAR_CANE:     column(2, 16); break;
        case WHEAT:          y1 = 4; break;
        default:             break;
    }
    return {x + x0 / 16, (float)y,      z + z0 / 16,
            x + x1 / 16, y + y1 / 16,   z + z1 / 16};
}

// Interseção raio x caixa; devolve a distância de entrada e o eixo da face.
static bool rayBox(const float o[3], const float d[3], const Aabb& b, float* t, int* axis) {
    const float lo[3] = {b.x0, b.y0, b.z0}, hi[3] = {b.x1, b.y1, b.z1};
    float enter = 0.0f, leave = REACH;
    *axis = -1;
    for (int i = 0; i < 3; i++) {
        if (fabsf(d[i]) < 1e-6f) {
            if (o[i] < lo[i] || o[i] > hi[i]) return false;
            continue;
        }
        float a = (lo[i] - o[i]) / d[i], c = (hi[i] - o[i]) / d[i];
        if (a > c) { const float s = a; a = c; c = s; }
        if (a > enter) { enter = a; *axis = i; }
        if (c < leave) leave = c;
        if (enter > leave) return false;
    }
    *t = enter;
    return true;
}

bool raycastBlock(float ox, float oy, float oz, float dx, float dy, float dz, BlockHit* hit) {
    const float o[3] = {ox, oy, oz}, d[3] = {dx, dy, dz};
    int cell[3], step[3];
    float next[3], delta[3];   // distância até a próxima célula em cada eixo
    for (int i = 0; i < 3; i++) {
        cell[i] = (int)floorf(o[i]);
        step[i] = d[i] > 0 ? 1 : -1;
        if (fabsf(d[i]) < 1e-6f) { next[i] = delta[i] = 1e30f; continue; }
        delta[i] = fabsf(1.0f / d[i]);
        next[i] = (d[i] > 0 ? cell[i] + 1 - o[i] : o[i] - cell[i]) * delta[i];
    }

    float travelled = 0.0f;
    while (travelled <= REACH) {
        const uint8_t block = worldGetBlock(cell[0], cell[1], cell[2]);
        if (block != AIR && !blockIsLiquid(block)) {      // o raio atravessa líquidos
            const Aabb box = selectionBox(block, cell[0], cell[1], cell[2]);
            float t;
            int axis;
            if (rayBox(o, d, box, &t, &axis)) {
                int n[3] = {0, 0, 0};
                if (axis >= 0) n[axis] = -step[axis];
                *hit = {cell[0], cell[1], cell[2], n[0], n[1], n[2], block, box, t};
                return true;
            }
        }
        // Passa para a célula vizinha mais próxima ao longo do raio.
        const int i = next[0] < next[1] ? (next[0] < next[2] ? 0 : 2) : (next[1] < next[2] ? 1 : 2);
        travelled = next[i];
        next[i] += delta[i];
        cell[i] += step[i];
    }
    return false;
}
