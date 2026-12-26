#include "water.h"

namespace {

const int DIRS[4][2] = { {-1, 0}, {1, 0}, {0, -1}, {0, 1} };
WaterGet s_get;

// Água escorre por dentro destes blocos (e os destrói). O resto segura a água.
bool replaceable(int b) {
    return b == AIR || (blockIsPlant(b) && b != SUGAR_CANE) || blockIsAttachment(b) || b == SNOW_LAYER;
}
int s_kind;                              // WATER ou LAVA: o líquido sendo processado
bool sameLiquid(int b) { return b >= 0 && (s_kind == WATER ? blockIsWater(b) : blockIsLava(b)); }
// A lava também escorre por cima da água; a água nunca toma o lugar da lava.
bool canEnter(int b) { return b >= 0 && (replaceable(b) || (s_kind == LAVA && blockIsWater(b))); }
bool blocksFlow(int b) { return !canEnter(b) && !sameLiquid(b); }
int decay(int x, int y, int z) {
    const int b = s_get(x, y, z);
    return sameLiquid(b) ? liquidLevel(b) : -1;
}
bool waterAt(int x, int y, int z) { const int b = s_get(x, y, z); return b >= 0 && blockIsWater(b); }

// Distância até a queda mais próxima seguindo por este lado (até 4 blocos).
int flowCost(int x, int y, int z, int depth, int from) {
    int best = 1000;
    for (int d = 0; d < 4; d++) {
        if (d == (from ^ 1)) continue;               // não volta por onde veio
        const int nx = x + DIRS[d][0], nz = z + DIRS[d][1];
        const int b = s_get(nx, y, nz);
        if (blocksFlow(b) || b == s_kind) continue;
        if (!blocksFlow(s_get(nx, y - 1, nz))) return depth;
        if (depth < 4) {
            const int c = flowCost(nx, y, nz, depth + 1, d);
            if (c < best) best = c;
        }
    }
    return best;
}

void flowInto(int x, int y, int z, int level, WaterSet set) {
    if (canEnter(s_get(x, y, z))) set(x, y, z, liquidBlock(s_kind, level));
}

} // namespace

void waterTick(int x, int y, int z, WaterGet get, WaterSet set) {
    s_get = get;
    const int block = get(x, y, z);
    if (block < 0 || !blockIsLiquid(block)) return;
    s_kind = blockIsWater(block) ? WATER : LAVA;
    const int step = s_kind == WATER ? 1 : 2;        // a lava anda metade da distância
    int level = liquidLevel(block);

    if (s_kind == LAVA) {                            // água encostando endurece a lava
        bool wet = waterAt(x, y + 1, z);
        for (int d = 0; d < 4; d++) wet = wet || waterAt(x + DIRS[d][0], y, z + DIRS[d][1]);
        if (wet && level <= 4) {
            set(x, y, z, level == 0 ? OBSIDIAN : COBBLESTONE);
            return;
        }
    }

    if (level > 0) {                                 // corrente: recalcula o nível
        int lowest = -1, sources = 0;
        for (int d = 0; d < 4; d++) {
            int n = decay(x + DIRS[d][0], y, z + DIRS[d][1]);
            if (n < 0) continue;
            if (n == 0) sources++;
            if (n >= 8) n = 0;
            if (lowest < 0 || n < lowest) lowest = n;
        }
        int next = (lowest < 0 || lowest + step >= 8) ? -1 : lowest + step;
        if (decay(x, y + 1, z) >= 0) next = 8;       // caindo
        const int below = get(x, y - 1, z);
        if (s_kind == WATER && sources >= 2 && below >= 0 &&
            (below == WATER || (blocksFlow(below) && !blockIsLava(below))))
            next = 0;                                // fonte infinita (só água)
        if (next != level) {
            set(x, y, z, next < 0 ? AIR : liquidBlock(s_kind, next));
            if (next < 0) return;
            level = next;
        }
    }

    const int below = get(x, y - 1, z);
    if (canEnter(below)) {                           // cair tem prioridade
        set(x, y - 1, z, liquidBlock(s_kind, 8));
        return;
    }
    if (level != 0 && !blocksFlow(below)) return;

    const int spread = level >= 8 ? step : level + step;
    if (spread >= 8) return;

    int cost[4], best = 1000;
    for (int d = 0; d < 4; d++) {
        const int nx = x + DIRS[d][0], nz = z + DIRS[d][1];
        const int b = get(nx, y, nz);
        cost[d] = 1001;
        if (blocksFlow(b) || b == s_kind) continue;
        cost[d] = blocksFlow(get(nx, y - 1, nz)) ? flowCost(nx, y, nz, 1, d) : 0;
        if (cost[d] < best) best = cost[d];
    }
    for (int d = 0; d < 4; d++)
        if (cost[d] == best) flowInto(x + DIRS[d][0], y, z + DIRS[d][1], spread, set);
}
