// Decoração ("population") no estilo Beta 1.7.3.
//
// No original, decorar o chunk (ox, oz) escreve em uma área deslocada de +8 blocos,
// que cruza para os vizinhos. Como aqui os chunks são gerados um a um, cada chunk
// repete a decoração das 4 origens que o alcançam e aproveita só o que cai dentro
// dele. Por isso toda decisão que altera a sequência de sorteios consulta apenas o
// relevo puro (terrain::solidAt), que dá a mesma resposta para qualquer chunk.
#include "terrain.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

using namespace terrain;

namespace {

const int SEA_LEVEL = 64;

// Quantas vezes repetir os minérios além do original. 0 = quantidade da Beta.
#ifndef ORE_EXTRA_PASSES
#define ORE_EXTRA_PASSES 2
#endif
const float PI_F = 3.1415927f;

inline int fastFloor(float v) { int i = (int)v; return v < (float)i ? i - 1 : i; }

enum Stage {
    ST_BEGIN, ST_WATER_LAKE, ST_LAVA_LAKE, ST_CLAY, ST_SOIL, ST_COAL, ST_ORES,
    ST_EXTRA_ORES, ST_TREE_COUNT, ST_TREES, ST_FLOWERS, ST_PLANTS
};

struct LakePlan { bool active; int x, y, z; int column; };

struct Populate {
    int chunkX, chunkZ;
    int baseX, baseZ;
    Blocks blocks;
    int originIndex;                      // 0..3
    int ox, oz;
    Stage stage;
    JavaRandom rand;
    Biome biome;
    int treesLeft;
    LakePlan lake;
    int snowRow;
    bool dungeons, probing;  // masmorras pendentes / consultando cavernas
    int room, row, column;
    int sub;                 // posição dentro da etapa atual
    int flowers, grass;
    JavaRandom oreRand;      // sorteio separado dos minérios extras
};

Populate s;
uint8_t s_lakeMask[16 * 16 * 8];

// ---- acesso ao chunk alvo ---------------------------------------------------

inline bool inTarget(int x, int y, int z) {
    return (uint32_t)y < CHUNK_HEIGHT &&
           (uint32_t)(x - s.baseX) < CHUNK_SIZE &&
           (uint32_t)(z - s.baseZ) < CHUNK_SIZE;
}
inline bool inReachXY(int x, int z, int margin) {
    return x >= s.baseX - margin && x <= s.baseX + (CHUNK_SIZE - 1) + margin &&
           z >= s.baseZ - margin && z <= s.baseZ + (CHUNK_SIZE - 1) + margin;
}
inline uint8_t* at(int x, int y, int z) {
    return inTarget(x, y, z) ? &s.blocks[x - s.baseX][y][z - s.baseZ] : nullptr;
}
inline void put(int x, int y, int z, uint8_t block) {
    if (inTarget(x, y, z)) s.blocks[x - s.baseX][y][z - s.baseZ] = block;
}
// Fora do alvo não sabemos o bloco; BLOCK_ID_END nunca casa com nada.
inline uint8_t get(int x, int y, int z) {
    return inTarget(x, y, z) ? s.blocks[x - s.baseX][y][z - s.baseZ] : (uint8_t)BLOCK_ID_END;
}

inline bool airTerrain(int x, int y, int z) { return y >= SEA_LEVEL && !solidAt(x, y, z); }
inline bool waterTerrain(int x, int y, int z) { return y >= 0 && y < SEA_LEVEL && !solidAt(x, y, z); }

// ---- lagos ------------------------------------------------------------------

// Sorteia a posição. Retorna false se este chunk não tenta um lago.
bool planLake(uint8_t liquid) {
    s.lake.active = false;
    if (liquid == WATER) {
        if (s.rand.nextInt(4) != 0) return false;
    } else if (s.rand.nextInt(8) != 0) {
        return false;
    }
    const int x = s.ox * 16 + s.rand.nextInt(16) + 8;
    int y;
    if (liquid == WATER) {
        y = s.rand.nextInt(128);
    } else {
        const int bound = s.rand.nextInt(120) + 8;
        y = s.rand.nextInt(bound);
    }
    const int z = s.oz * 16 + s.rand.nextInt(16) + 8;
    if (liquid == LAVA && !(y < SEA_LEVEL || s.rand.nextInt(10) == 0)) return false;
    // Se y < 4, makeLake sempre retornava antes de consumir qualquer sorteio.
    if (y < 4) return false;

    s.lake.active = true;
    s.lake.x = x - 8;
    s.lake.y = y;
    s.lake.z = z - 8;
    s.lake.column = 0;
    return true;
}

// Calcula uma coluna de relevo por passo antes de testar o lago.
bool lakeReady() {
    const int x0 = s.lake.x >> 2, z0 = s.lake.z >> 2;
    const int x1 = ((s.lake.x + 15) >> 2) + 1, z1 = ((s.lake.z + 15) >> 2) + 1;
    const int wide = x1 - x0 + 2, deep = z1 - z0 + 2;
    while (s.lake.column < wide * deep) {
        const int gx = x0 + s.lake.column / deep, gz = z0 + s.lake.column % deep;
        s.lake.column++;
        if (prefetchColumn(gx >> 2, gz >> 2, gx & 3, gz & 3)) return false;
    }
    return true;
}

inline int lakeIndex(int x, int z, int y) { return (x << 7) | (z << 3) | y; }

inline bool lakeBorderIdx(int x, int z, int y, int idx) {
    if (s_lakeMask[idx]) return false;
    return (x < 15 && s_lakeMask[idx + 128]) || (x > 0 && s_lakeMask[idx - 128]) ||
           (z < 15 && s_lakeMask[idx + 8])   || (z > 0 && s_lakeMask[idx - 8]) ||
           (y < 7  && s_lakeMask[idx + 1])   || (y > 0 && s_lakeMask[idx - 1]);
}

void makeLake(uint8_t liquid) {
    const int x = s.lake.x, z = s.lake.z;
    int y = s.lake.y;
    while (y > 0 && airTerrain(x, y, z)) y--;
    y -= 4;
    if (y < 0) return;

    memset(s_lakeMask, 0, sizeof(s_lakeMask));
    const int blobs = s.rand.nextInt(4) + 4;
    for (int n = 0; n < blobs; n++) {
        // Ponto fixo Q12 (1.0 = 4096); nextQ24() avança o mesmo RNG que nextDouble().
        const int32_t a12 = (int32_t)(((int64_t)s.rand.nextQ24() * 6) >> 12) + 3 * 4096;
        const int32_t b12 = (int32_t)(((int64_t)s.rand.nextQ24() * 4) >> 12) + 2 * 4096;
        const int32_t c12 = (int32_t)(((int64_t)s.rand.nextQ24() * 6) >> 12) + 3 * 4096;
        const int32_t px12 = (int32_t)(((int64_t)s.rand.nextQ24() * (14 * 4096 - a12)) >> 24) + 4096 + (a12 >> 1);
        const int32_t py12 = (int32_t)(((int64_t)s.rand.nextQ24() * (4 * 4096 - b12)) >> 24) + 8192 + (b12 >> 1);
        const int32_t pz12 = (int32_t)(((int64_t)s.rand.nextQ24() * (14 * 4096 - c12)) >> 24) + 4096 + (c12 >> 1);

        const int32_t ia12 = (2 << 24) / a12;
        const int32_t ib12 = (2 << 24) / b12;
        const int32_t ic12 = (2 << 24) / c12;

        int32_t dx = ((4096 - px12) * ia12) >> 12;
        const int32_t dzStart = ((4096 - pz12) * ic12) >> 12;
        const int32_t dyStart = ((4096 - py12) * ib12) >> 12;

        for (int lx = 1; lx < 15; lx++, dx += ia12) {
            if (dx <= -4096 || dx >= 4096) continue;
            const int32_t dx2 = dx * dx;
            int32_t dz = dzStart;
            for (int lz = 1; lz < 15; lz++, dz += ic12) {
                if (dz <= -4096 || dz >= 4096) continue;
                const int32_t flat = dx2 + dz * dz;
                if (flat >= 16777216) continue;
                const int32_t maxDy2 = 16777216 - flat;
                int32_t dy = dyStart;
                uint8_t* col = &s_lakeMask[(lx << 7) | (lz << 3)];
                for (int ly = 1; ly < 7; ly++, dy += ib12) {
                    if (dy > -4096 && dy < 4096 && dy * dy < maxDy2) col[ly] = 1;
                }
            }
        }
    }

    // O lago só existe se a borda o segura: nada de líquido acima e chão sólido abaixo.
    for (int lx = 0, idx = 0; lx < 16; lx++) {
        for (int lz = 0; lz < 16; lz++) {
            for (int ly = 0; ly < 8; ly++, idx++) {
                if (!lakeBorderIdx(lx, lz, ly, idx)) continue;
                if (ly >= 4 ? waterTerrain(x + lx, y + ly, z + lz) : !solidAt(x + lx, y + ly, z + lz)) return;
            }
        }
    }

    for (int lx = 0, idx = 0; lx < 16; lx++)
        for (int lz = 0; lz < 16; lz++)
            for (int ly = 0; ly < 8; ly++, idx++)
                if (s_lakeMask[idx]) put(x + lx, y + ly, z + lz, ly >= 4 ? (uint8_t)AIR : liquid);

    // Terra exposta pelo lago volta a ter grama.
    for (int lx = 0; lx < 16; lx++)
        for (int lz = 0; lz < 16; lz++) {
            const int base = (lx << 7) | (lz << 3);
            for (int ly = 4; ly < 8; ly++)
                if (s_lakeMask[base | ly] && get(x + lx, y + ly - 1, z + lz) == DIRT)
                    put(x + lx, y + ly - 1, z + lz, GRASS);
        }

    if (liquid != LAVA) return;
    for (int lx = 0, idx = 0; lx < 16; lx++) {
        for (int lz = 0; lz < 16; lz++) {
            for (int ly = 0; ly < 8; ly++, idx++) {
                if (!lakeBorderIdx(lx, lz, ly, idx)) continue;
                if ((ly < 4 || s.rand.nextInt(2) != 0) && solidAt(x + lx, y + ly, z + lz))
                    put(x + lx, y + ly, z + lz, STONE);
            }
        }
    }
}

// ---- masmorras --------------------------------------------------------------
// Como na Beta: chão e teto inteiros e de 1 a 5 aberturas (2 de altura) para uma
// caverna. São planejadas todas juntas para as cavernas serem consultadas uma vez só.

DungeonRoom s_rooms[32];
int s_roomCount;

// Sorteia as 8 tentativas de cada uma das 4 origens e guarda as que alcançam o chunk.
void planDungeons() {
    s_roomCount = 0;
    for (int origin = 0; origin < 4; origin++) {
        const int ox = s.chunkX - 1 + (origin & 1), oz = s.chunkZ - 1 + (origin >> 1);
        JavaRandom rand(worldSeed ^ ((uint64_t)(int64_t)ox * 0xD1B54A32D192ED03ULL) ^
                        ((uint64_t)(int64_t)oz * 0x8CB92BA72F3D8DD7ULL));
        for (int i = 0; i < 8; i++) {
            DungeonRoom room;
            room.x = ox * 16 + rand.nextInt(16) + 8;
            room.y = rand.nextInt(128);
            room.z = oz * 16 + rand.nextInt(16) + 8;
            room.rx = rand.nextInt(2) + 2;
            room.rz = rand.nextInt(2) + 2;
            const int x0 = room.x - room.rx - 1, x1 = room.x + room.rx + 1;
            const int z0 = room.z - room.rz - 1, z1 = room.z + room.rz + 1;
            if (room.y < 11 || room.y > 110) continue;
            if ((x1 >> 4) < s.chunkX || (x0 >> 4) > s.chunkX || (z1 >> 4) < s.chunkZ || (z0 >> 4) > s.chunkZ)
                continue;
            memset(room.carved, 0, sizeof(room.carved));
            s_rooms[s_roomCount++] = room;
        }
    }
}

bool hasOpenings(const DungeonRoom& r) {
    const int width = 2 * r.rx + 3, depth = 2 * r.rz + 3;
    auto carved = [&](int i, int k, int n) { return ((r.carved[i][k] >> n) & 1) != 0; };

    int openings = 0;
    for (int i = 0; i < width; i++)
        for (int k = 0; k < depth; k++) {
            if (carved(i, k, 0) || carved(i, k, 5)) return false; // chão ou teto furado
            const bool wall = i == 0 || k == 0 || i == width - 1 || k == depth - 1;
            if (wall && carved(i, k, 1) && carved(i, k, 2)) openings++;
        }
    return openings >= 1 && openings <= 5;
}

void buildDungeon(const DungeonRoom& r) {
    const int width = 2 * r.rx + 3, depth = 2 * r.rz + 3;
    auto carved = [&](int i, int k, int n) { return ((r.carved[i][k] >> n) & 1) != 0; };

    JavaRandom moss(worldSeed ^ ((uint64_t)(int64_t)r.x * 3129871ULL) ^
                    ((uint64_t)(int64_t)r.z * 116129781ULL) ^ (uint64_t)r.y);
    for (int i = 0; i < width; i++)
        for (int k = 0; k < depth; k++) {
            const int bx = r.x - r.rx - 1 + i, bz = r.z - r.rz - 1 + k;
            const bool wall = i == 0 || k == 0 || i == width - 1 || k == depth - 1;
            put(bx, r.y - 1, bz, moss.nextInt(4) != 0 ? MOSSY_COBBLE : COBBLESTONE);
            for (int n = 1; n <= 4; n++) {
                const int by = r.y - 1 + n;
                if (!inTarget(bx, by, bz)) continue;      // de outro chunk
                const bool open = !wall || carved(i, k, n) || carved(i, k, n - 1) ||
                                  !solidAt(bx, by, bz);
                s.blocks[bx - s.baseX][by][bz - s.baseZ] = open ? (uint8_t)AIR : (uint8_t)COBBLESTONE;
            }
        }
    put(r.x - r.rx, r.y, r.z, CHEST);
    put(r.x + r.rx, r.y, r.z, CHEST);
    put(r.x, r.y, r.z, SPAWNER);
}

// Um pouco por chamada: no máximo uma coluna de relevo nova ou uma fileira de
// chão e teto, para o passo não travar o frame. Retorna true ao terminar.
bool dungeonStep() {
    if (s.room >= s_roomCount) return true;
    const DungeonRoom& r = s_rooms[s.room];
    if (s.row == 0 && s.column == 0 && !hasOpenings(r)) { s.room++; return false; }

    const int x0 = r.x - r.rx - 1, z0 = r.z - r.rz - 1, z1 = r.z + r.rz + 1;
    const int gx = x0 >> 2, gz = z0 >> 2;
    const int wide = ((r.x + r.rx + 1) >> 2) - gx + 2, deep = (z1 >> 2) - gz + 2;
    while (s.column < wide * deep) {
        const int cx = gx + s.column / deep, cz = gz + s.column % deep;
        s.column++;
        if (prefetchColumn(cx >> 2, cz >> 2, cx & 3, cz & 3)) return false;
    }

    const int bx = x0 + s.row;
    bool closed = true;
    for (int bz = z0; bz <= z1 && closed; bz++)
        closed = solidAt(bx, r.y - 1, bz) && solidAt(bx, r.y + 4, bz);
    if (closed && ++s.row < 2 * r.rx + 3) return false;
    if (closed) buildDungeon(r);
    s.room++;
    s.row = s.column = 0;
    return false;
}

// ---- veios (minérios, terra, cascalho, argila) ------------------------------

void vein(int x, int y, int z, int size, uint8_t block, uint8_t replaces) {
    const float angle = s.rand.nextFloat() * PI_F;
    const int lift0 = s.rand.nextInt(3);
    const int lift1 = s.rand.nextInt(3);

    // Alcance horizontal máximo: size/8 + size/16 + 0.5 = 3*size/16 + 0.5 (com folga).
    const int reach = ((size * 3) >> 4) + 2;
    if (!inReachXY(x + 8, z + 8, reach)) {
        s.rand.skip((uint32_t)(2 * (size + 1)));   // cada nextDouble são 2 passos
        return;
    }

    const float spreadX = mcSin(angle) * size * 0.125f;
    const float spreadZ = mcCos(angle) * size * 0.125f;
    const float x0 = (float)(x + 8) + spreadX, x1 = (float)(x + 8) - spreadX;
    const float z0 = (float)(z + 8) + spreadZ, z1 = (float)(z + 8) - spreadZ;
    const float y0 = (float)(y + lift0 + 2);
    const float y1 = (float)(y + lift1 + 2);

    const float invSize = 1.0f / (float)size;
    const float stepX = (x1 - x0) * invSize;
    const float stepY = (y1 - y0) * invSize;
    const float stepZ = (z1 - z0) * invSize;
    const float angStep = PI_F * invSize;
    const float thicknessScale = (float)size * (1.0f / (16.0f * (float)NOISE_ONE));

    const int xLo = s.baseX, xHi = s.baseX + 15;
    const int zLo = s.baseZ, zHi = s.baseZ + 15;

    float px = x0, py = y0, pz = z0, ang = 0.0f;
    for (int l = 0; l <= size; l++, ang += angStep, px += stepX, py += stepY, pz += stepZ) {
        const float thickness = (float)s.rand.nextQ24() * thicknessScale;
        const float r = ((mcSin(ang) + 1.0f) * thickness + 1.0f) * 0.5f;

        int bx0 = fastFloor(px - r), bx1 = fastFloor(px + r);
        int by0 = fastFloor(py - r), by1 = fastFloor(py + r);
        int bz0 = fastFloor(pz - r), bz1 = fastFloor(pz + r);
        if (bx1 < xLo || bx0 > xHi || bz1 < zLo || bz0 > zHi || by1 < 0 || by0 >= CHUNK_HEIGHT) continue;
        if (bx0 < xLo) bx0 = xLo;
        if (bx1 > xHi) bx1 = xHi;
        if (by0 < 0) by0 = 0;
        if (by1 >= CHUNK_HEIGHT) by1 = CHUNK_HEIGHT - 1;
        if (bz0 < zLo) bz0 = zLo;
        if (bz1 > zHi) bz1 = zHi;

        // Teste elipsoidal em ponto fixo Q12 (r >= 0.5 => inv12 <= 8192).
        const int32_t inv12 = (int32_t)(4096.0f / r);
        int32_t dx = (int32_t)((bx0 + 0.5f - px) * inv12);
        const int32_t dyStart = (int32_t)((by0 + 0.5f - py) * inv12);
        const int32_t dzStart = (int32_t)((bz0 + 0.5f - pz) * inv12);

        for (int bx = bx0; bx <= bx1; bx++, dx += inv12) {
            if (dx <= -4096 || dx >= 4096) continue;
            const int32_t dx2 = dx * dx;
            const int lx = bx - xLo;
            int32_t dy = dyStart;
            for (int by = by0; by <= by1; by++, dy += inv12) {
                if (dy <= -4096 || dy >= 4096) continue;
                const int32_t xy2 = dx2 + dy * dy;
                if (xy2 >= 16777216) continue;
                const int32_t maxDz2 = 16777216 - xy2;
                uint8_t* row = s.blocks[lx][by];
                int32_t dz = dzStart;
                for (int bz = bz0; bz <= bz1; bz++, dz += inv12) {
                    if (dz > -4096 && dz < 4096 && dz * dz < maxDz2) {
                        uint8_t& b = row[bz - zLo];
                        if (b == replaces) b = block;
                    }
                }
            }
        }
    }
}

void veins(int count, int size, int height, uint8_t block) {
    for (int i = 0; i < count; i++) {
        const int x = s.ox * 16 + s.rand.nextInt(16);
        const int y = s.rand.nextInt(height);
        const int z = s.oz * 16 + s.rand.nextInt(16);
        vein(x, y, z, size, block, STONE);
    }
}

// ---- árvores ----------------------------------------------------------------

void leaf(int x, int y, int z, uint8_t leaves) {
    if (uint8_t* b = at(x, y, z))
        if (*b == AIR || blockIsPlant(*b) || *b == SNOW_LAYER) *b = leaves;
}

void trunk(int x, int y, int z, uint8_t log) {
    if (uint8_t* b = at(x, y, z))
        if (*b == AIR || blockIsPlant(*b) || blockIsLeaves(*b)) *b = log;
}

// Há chão de grama/terra para uma árvore em (x, z)? Retorna o y acima dele, ou -1.
int treeBase(int x, int z) {
    if (s.biome == BIOME_DESERT) return -1;
    const int top = surfaceHeight(x, z);
    if (top < SEA_LEVEL - 1 || top > 120) return -1;
    if (top <= SEA_LEVEL + 1 && sandyShore(x, z)) return -1;
    return top + 1;
}

void oakLike(int x, int z, int minHeight, uint8_t log, uint8_t leaves) {
    const int height = s.rand.nextInt(3) + minHeight;
    const int y = treeBase(x, z);
    if (y < 0 || y + height + 1 > CHUNK_HEIGHT) return;

    put(x, y - 1, z, DIRT);
    for (int ly = y + height - 3; ly <= y + height; ly++) {
        const int fromTop = ly - (y + height);
        const int radius = 1 - fromTop / 2;
        for (int lx = x - radius; lx <= x + radius; lx++) {
            for (int lz = z - radius; lz <= z + radius; lz++) {
                const bool corner = abs(lx - x) == radius && abs(lz - z) == radius;
                if (!corner || (s.rand.nextInt(2) != 0 && fromTop != 0)) leaf(lx, ly, lz, leaves);
            }
        }
    }
    for (int i = 0; i < height; i++) trunk(x, y + i, z, log);
}

void leafSquare(int x, int y, int z, int radius) {
    for (int lx = x - radius; lx <= x + radius; lx++)
        for (int lz = z - radius; lz <= z + radius; lz++)
            if (abs(lx - x) != radius || abs(lz - z) != radius || radius <= 0) leaf(lx, y, lz, SPRUCE_LEAVES);
}

void pine(int x, int z) {
    const int height = s.rand.nextInt(5) + 7;
    const int bare = height - s.rand.nextInt(2) - 3;
    const int maxRadius = 1 + s.rand.nextInt(height - bare + 1);
    // pine() não consome mais RNG depois daqui: pode pular fora do alcance sem chamar treeBase().
    if (!inReachXY(x, z, maxRadius)) return;
    const int y = treeBase(x, z);
    if (y < 0 || y + height + 1 > CHUNK_HEIGHT) return;

    put(x, y - 1, z, DIRT);
    int radius = 0;
    for (int ly = y + height; ly >= y + bare; ly--) {
        leafSquare(x, ly, z, radius);
        if (radius >= 1 && ly == y + bare + 1) radius--;
        else if (radius < maxRadius) radius++;
    }
    for (int i = 0; i < height - 1; i++) trunk(x, y + i, z, SPRUCE_LOG);
}

void spruce(int x, int z) {
    const int height = s.rand.nextInt(4) + 6;
    const int bare = 1 + s.rand.nextInt(2);
    const int layers = height - bare;
    const int maxRadius = 2 + s.rand.nextInt(2);
    const int y = treeBase(x, z);
    if (y < 0 || y + height + 1 > CHUNK_HEIGHT) return;

    put(x, y - 1, z, DIRT);
    int radius = s.rand.nextInt(2), limit = 1, reset = 0;
    for (int i = 0; i <= layers; i++) {
        leafSquare(x, y + height - i, z, radius);
        if (radius >= limit) {
            radius = reset;
            reset = 1;
            if (++limit > maxRadius) limit = maxRadius;
        } else {
            radius++;
        }
    }
    const int cut = s.rand.nextInt(3);
    for (int i = 0; i < height - cut; i++) trunk(x, y + i, z, SPRUCE_LOG);
}

// Carvalho grande: copa formada por "cachos" ligados ao tronco por galhos.
void bigOak(int x, int z) {
    JavaRandom rand((uint64_t)s.rand.nextLong());
    // bigOak() usa RNG próprio depois do nextLong(); alcance horizontal máximo < 10 blocos.
    if (!inReachXY(x, z, 10)) return;
    const int y = treeBase(x, z);
    if (y < 0) return;
    const int limit = 5 + rand.nextInt(12);
    if (y + limit + 4 >= CHUNK_HEIGHT) return;

    int height = (int)(limit * 0.618f);
    if (height >= limit) height = limit - 1;
    int perLayer = (int)(1.382f + (limit / 13.0f) * (limit / 13.0f));
    if (perLayer < 1) perLayer = 1;

    struct Node { int x, y, z, base; };
    Node nodes[48];
    int count = 0;
    const int crown = y + height;
    nodes[count++] = { x, y + limit - 5, z, crown };

    for (int ly = y + limit - 6, rel = limit - 5; rel >= 0; ly--, rel--) {
        if ((float)rel < limit * 0.3f) continue;
        const float half = limit * 0.5f, off = half - rel;
        const float size = (off == 0.0f ? half : (fabsf(off) >= half ? 0.0f : sqrtf(half * half - off * off))) * 0.5f;
        for (int n = 0; n < perLayer && count < 48; n++) {
            const float a = rand.nextFloat();
            const float b = rand.nextFloat();
            const float distance = size * (a + 0.328f);
            const float angle = b * (2.0f * PI_F);
            const int nx = fastFloor(distance * mcSin(angle) + x + 0.5f);
            const int nz = fastFloor(distance * mcCos(angle) + z + 0.5f);
            const float span = sqrtf((float)((nx - x) * (nx - x) + (nz - z) * (nz - z)));
            const float attach = ly - span * 0.381f;
            nodes[count++] = { nx, ly, nz, attach > crown ? crown : (int)attach };
        }
    }

    put(x, y - 1, z, DIRT);
    for (int n = 0; n < count; n++) {
        for (int i = 0; i < 5; i++) {
            const float radius = (i == 0 || i == 4) ? 2.0f : 3.0f;
            const int r = (int)(radius + 0.618f);
            const float r2 = radius * radius;
            for (int dx = -r; dx <= r; dx++) {
                const float fx = abs(dx) + 0.5f;
                for (int dz = -r; dz <= r; dz++) {
                    const float fz = abs(dz) + 0.5f;
                    if (fx * fx + fz * fz <= r2)
                        leaf(nodes[n].x + dx, nodes[n].y + i, nodes[n].z + dz, LEAVES);
                }
            }
        }
    }
    for (int i = 0; i <= height; i++) trunk(x, y + i, z, LOG);
    for (int n = 0; n < count; n++) {
        const Node& node = nodes[n];
        if (node.base - y < limit * 0.2f) continue;
        const int dx = node.x - x, dy = node.y - node.base, dz = node.z - z;
        int steps = abs(dx);
        if (abs(dy) > steps) steps = abs(dy);
        if (abs(dz) > steps) steps = abs(dz);
        if (steps <= 0) continue;
        const float inv = 1.0f / (float)steps;
        for (int i = 1; i <= steps; i++) {
            const float t = (float)i * inv;
            trunk(fastFloor(x + dx * t + 0.5f), fastFloor(node.base + dy * t + 0.5f),
                  fastFloor(z + dz * t + 0.5f), LOG);
        }
    }
}

int treeCount() {
    int64_t sum = 0;
    double d = 1.0;
    for (int o = 0; o < 8; o++, d *= 0.5) {
        int64_t value;
        perlinOctaves3D(&treeNoise[o], 1, &value, s.ox * 16 * 0.5 * d, 0.0, s.oz * 16 * 0.5 * d,
                        1, 1, 1, 1.0, 1.0, 1.0);
        sum += value << o;
    }
    const int64_t num = (sum >> 3) + ((int64_t)s.rand.nextQ24() << 2) + (4LL << 24);
    const int base = (int)(num / (3LL * NOISE_ONE));

    int count = s.rand.nextInt(10) == 0 ? 1 : 0;
    switch (s.biome) {
        case BIOME_FOREST: case BIOME_RAINFOREST: case BIOME_TAIGA: count += base + 5; break;
        case BIOME_SEASONAL_FOREST: count += base + 2; break;
        case BIOME_DESERT: case BIOME_TUNDRA: case BIOME_PLAINS: count -= 20; break;
        default: break;
    }
    return count;
}

void oneTree() {
    const int x = s.ox * 16 + s.rand.nextInt(16) + 8;
    const int z = s.oz * 16 + s.rand.nextInt(16) + 8;
    switch (s.biome) {
        case BIOME_TAIGA:
            if (s.rand.nextInt(3) == 0) pine(x, z); else spruce(x, z);
            return;
        case BIOME_FOREST:
            if (s.rand.nextInt(5) == 0) { oakLike(x, z, 5, BIRCH_LOG, BIRCH_LEAVES); return; }
            if (s.rand.nextInt(3) == 0) { bigOak(x, z); return; }
            break;
        case BIOME_RAINFOREST:
            if (s.rand.nextInt(3) == 0) { bigOak(x, z); return; }
            break;
        default:
            if (s.rand.nextInt(10) == 0) { bigOak(x, z); return; }
            break;
    }
    oakLike(x, z, 4, LOG, LEAVES);
}

// ---- plantas ----------------------------------------------------------------

struct Point { int x, y, z; };

Point randomPoint() {
    Point p;
    p.x = s.ox * 16 + s.rand.nextInt(16) + 8;
    p.y = s.rand.nextInt(128);
    p.z = s.oz * 16 + s.rand.nextInt(16) + 8;
    return p;
}

Point jitter(const Point& p) {
    Point q;
    int a = s.rand.nextInt(8), b = s.rand.nextInt(8);
    q.x = p.x + a - b;
    a = s.rand.nextInt(4); b = s.rand.nextInt(4);
    q.y = p.y + a - b;
    a = s.rand.nextInt(8); b = s.rand.nextInt(8);
    q.z = p.z + a - b;
    return q;
}

// Só chamada quando (lx, y, lz) já está confirmado dentro do chunk alvo.
bool shadedLocal(int lx, int y, int lz) {
    for (int above = y + 1; above < CHUNK_HEIGHT; above++)
        if (s.blocks[lx][above][lz] != AIR) return true;
    return false;
}

void plant(const Point& p, uint8_t block) {
    if (!inTarget(p.x, p.y, p.z)) return;
    const int lx = p.x - s.baseX, lz = p.z - s.baseZ;
    if (s.blocks[lx][p.y][lz] != AIR) return;
    if (p.y == 0) return;
    const uint8_t below = s.blocks[lx][p.y - 1][lz];
    bool ok;
    if (block == BROWN_MUSHROOM || block == RED_MUSHROOM)
        ok = (below == STONE || below == DIRT || below == GRASS || below == GRAVEL) && shadedLocal(lx, p.y, lz);
    else if (block == DEAD_BUSH)
        ok = below == SAND;
    else
        ok = below == GRASS || below == DIRT;
    if (ok) s.blocks[lx][p.y][lz] = block;
}

void flowerPatch(uint8_t block) {
    const Point center = randomPoint();
    if (!inReachXY(center.x, center.z, 7)) { s.rand.skip(64 * 6); return; }
    for (int i = 0; i < 64; i++) plant(jitter(center), block);
}

// Grama alta e arbustos começam descendo do y sorteado até encontrar o chão.
void groundPatch(uint8_t block, int tries) {
    Point center = randomPoint();
    if (!inReachXY(center.x, center.z, 7)) { s.rand.skip((uint32_t)(tries * 6)); return; }
    int top = surfaceHeight(center.x, center.z);
    if (top < SEA_LEVEL - 1) top = SEA_LEVEL - 1;
    if (center.y > top) center.y = top;
    for (int i = 0; i < tries; i++) plant(jitter(center), block);
}

int flowerCount() {
    switch (s.biome) {
        case BIOME_FOREST: case BIOME_TAIGA: return 2;
        case BIOME_SEASONAL_FOREST: return 4;
        case BIOME_PLAINS: return 3;
        default: return 0;
    }
}

int grassCount() {
    switch (s.biome) {
        case BIOME_FOREST: case BIOME_SEASONAL_FOREST: return 2;
        case BIOME_RAINFOREST: case BIOME_PLAINS: return 10;
        case BIOME_TAIGA: return 1;
        default: return 0;
    }
}

void sugarCane() {
    const Point center = randomPoint();
    if (center.y != SEA_LEVEL) { s.rand.skip(20 * 4); return; }   // 127/128 vezes sai aqui
    for (int i = 0; i < 20; i++) {
        int a = s.rand.nextInt(4), b = s.rand.nextInt(4);
        const int x = center.x + a - b;
        a = s.rand.nextInt(4); b = s.rand.nextInt(4);
        const int z = center.z + a - b;
        const int y = center.y;
        if (!airTerrain(x, y, z)) continue;
        if (!(waterTerrain(x - 1, y - 1, z) || waterTerrain(x + 1, y - 1, z) ||
              waterTerrain(x, y - 1, z - 1) || waterTerrain(x, y - 1, z + 1))) continue;
        const int bound = s.rand.nextInt(3) + 1;
        const int height = 2 + s.rand.nextInt(bound);
        const uint8_t below = get(x, y - 1, z);
        if (below != GRASS && below != DIRT && below != SAND) continue;
        for (int h = 0; h < height && get(x, y + h, z) == AIR; h++) put(x, y + h, z, SUGAR_CANE);
    }
}

void pumpkins() {
    const Point center = randomPoint();
    if (!inReachXY(center.x, center.z, 7)) { s.rand.skip(64 * 6); return; }
    for (int i = 0; i < 64; i++) {
        const Point p = jitter(center);
        if (inTarget(p.x, p.y, p.z) && p.y > 0) {
            const int lx = p.x - s.baseX, lz = p.z - s.baseZ;
            if (s.blocks[lx][p.y][lz] == AIR && s.blocks[lx][p.y - 1][lz] == GRASS)
                s.blocks[lx][p.y][lz] = PUMPKIN;
        }
    }
}

void cacti() {
    const Point center = randomPoint();
    if (center.y < SEA_LEVEL - 3 || center.y > 123) { s.rand.skip(10 * 6); return; }
    for (int i = 0; i < 10; i++) {
        const Point p = jitter(center);
        if (p.y < SEA_LEVEL || p.y > 120 || !airTerrain(p.x, p.y, p.z)) continue;
        const int bound = s.rand.nextInt(3) + 1;
        const int height = 1 + s.rand.nextInt(bound);
        for (int h = 0; h < height; h++) {
            const int y = p.y + h;
            const uint8_t below = get(p.x, y - 1, p.z);
            if (get(p.x, y, p.z) != AIR || (below != SAND && below != CACTUS)) break;
            static const int8_t side[4][2] = { {-1, 0}, {1, 0}, {0, -1}, {0, 1} };
            bool free = true;
            for (int d = 0; d < 4; d++) {
                const uint8_t n = get(p.x + side[d][0], y, p.z + side[d][1]);
                if (n != BLOCK_ID_END && !blockIsPassable(n)) free = false;
            }
            if (!free) break;
            put(p.x, y, p.z, CACTUS);
        }
    }
}

// ---- neve -------------------------------------------------------------------

void snowColumn(int lx, int lz) {
    int y = CHUNK_HEIGHT - 1;
    while (y > 0 && blockIsPassable(s.blocks[lx][y][lz])) y--;
    const uint8_t ground = s.blocks[lx][y][lz];
    y++;
    if (y >= CHUNK_HEIGHT || s.blocks[lx][y][lz] != AIR) return;
    if (ground == ICE || ground == WATER || ground == LAVA || ground == CACTUS) return;
    // Lê do cache de bioma preenchido em chunk.cpp (em Q16; 0.3 / 64 * 65536 = 307.2).
    int32_t t16, h16;
    biomeClimateCachedQ16(s.baseX + lx, s.baseZ + lz, t16, h16);
    if (t16 - (y - 64) * 307 < 32768) s.blocks[lx][y][lz] = SNOW_LAYER;
}

struct VeinSet { uint8_t count, size, height, block; };
const VeinSet SOIL_VEINS[] = { {20, 32, 128, DIRT}, {10, 32, 128, GRAVEL} };
const VeinSet COAL_VEINS[] = { {20, 16, 128, COAL_ORE}, {20, 8, 64, IRON_ORE} };
const VeinSet ORE_VEINS[] = { {2, 8, 32, GOLD_ORE}, {8, 7, 16, REDSTONE_ORE}, {1, 7, 16, DIAMOND_ORE} };
const VeinSet EXTRA_VEINS[] = { {20, 16, 80, COAL_ORE}, {20, 8, 64, IRON_ORE}, {2, 8, 32, GOLD_ORE},
                                {8, 7, 16, REDSTONE_ORE}, {1, 7, 16, DIAMOND_ORE} };

// Faz o próximo veio da tabela (repetida `passes` vezes). true = acabou.
bool veinStep(const VeinSet* table, int size, int passes) {
    int index = s.sub;
    for (int i = 0; i < size * passes; i++) {
        const VeinSet& v = table[i % size];
        if (index < v.count) {
            veins(1, v.size, v.height, v.block);
            s.sub++;
            return false;
        }
        index -= v.count;
    }
    s.sub = 0;
    return true;
}

// Um canteiro por passo.
bool flowerStep() {
    if (s.sub == 0) { s.flowers = flowerCount(); s.sub = 1; return false; }
    if (s.sub == 1) {
        if (s.flowers > 0) { s.flowers--; flowerPatch(DANDELION); return false; }
        s.grass = grassCount();
        s.sub = 2;
    }
    if (s.sub == 2) {
        if (s.grass > 0) {
            s.grass--;
            uint8_t block = TALL_GRASS;
            if (s.biome == BIOME_RAINFOREST && s.rand.nextInt(3) != 0) block = FERN;
            groundPatch(block, 128);
            return false;
        }
        s.sub = 3;
    }
    switch (s.sub++) {
        case 3: if (s.biome == BIOME_DESERT) groundPatch(DEAD_BUSH, 4); return false;
        case 4: if (s.biome == BIOME_DESERT) groundPatch(DEAD_BUSH, 4); return false;
        case 5: if (s.rand.nextInt(2) == 0) flowerPatch(ROSE); return false;
        case 6: if (s.rand.nextInt(4) == 0) flowerPatch(BROWN_MUSHROOM); return false;
        default: if (s.rand.nextInt(8) == 0) flowerPatch(RED_MUSHROOM); s.sub = 0; return true;
    }
}

// Uma cana ou um cacto por passo.
bool plantStep() {
    const int i = s.sub++;
    if (i < 10) { sugarCane(); return false; }
    if (i == 10) { if (s.rand.nextInt(32) == 0) pumpkins(); return false; }
    if (s.biome == BIOME_DESERT && i <= 20) { cacti(); return false; }
    s.sub = 0;
    return true;
}

void startOrigin() {
    s.sub = 0;
    s.ox = s.chunkX - 1 + (s.originIndex & 1);
    s.oz = s.chunkZ - 1 + (s.originIndex >> 1);
    s.stage = ST_BEGIN;
}

} // namespace

namespace terrain {

void populateBegin(int chunkX, int chunkZ, Blocks blocks) {
    s.chunkX = chunkX;
    s.chunkZ = chunkZ;
    s.baseX = chunkX * 16;
    s.baseZ = chunkZ * 16;
    s.blocks = blocks;
    s.originIndex = 0;
    s.snowRow = 0;
    planDungeons();
    s.dungeons = s_roomCount > 0;
    s.probing = s.dungeons;
    s.room = s.row = s.column = 0;
    if (s.probing) caveProbeBegin(s_rooms, s_roomCount);
    startOrigin();
}

int populateStage() { return s.originIndex >= 4 ? 12 : (int)s.stage; }

bool populateStep() {
    if (s.dungeons) {                    // antes de tudo, como sala pronta no relevo
        if (s.probing) s.probing = !caveProbeStep();
        else if (dungeonStep()) s.dungeons = false;
        return false;
    }
    if (s.originIndex >= 4) {
        // Com cache Q16 a neve é barata: processa 2 fileiras por passo.
        for (int r = 0; r < 2 && s.snowRow < 16; r++, s.snowRow++)
            for (int z = 0; z < 16; z++) snowColumn(s.snowRow, z);
        return s.snowRow >= 16;
    }

    switch (s.stage) {
        case ST_BEGIN: {
            int32_t t16, h16;
            biomeClimateCachedQ16(s.ox * 16 + 16, s.oz * 16 + 16, t16, h16);
            s.biome = biomeFromClimateQ16(t16, h16);
            s.rand.setSeed(worldSeed);
            const int64_t a = s.rand.nextLong() / 2 * 2 + 1;
            const int64_t b = s.rand.nextLong() / 2 * 2 + 1;
            s.rand.setSeed(((uint64_t)(int64_t)s.ox * (uint64_t)a + (uint64_t)(int64_t)s.oz * (uint64_t)b) ^ worldSeed);
            planLake(WATER);
            s.stage = ST_WATER_LAKE;
            break;
        }
        case ST_WATER_LAKE:
            if (s.lake.active) {
                if (s.lake.x + 15 < s.baseX || s.lake.x > s.baseX + 15 ||
                    s.lake.z + 15 < s.baseZ || s.lake.z > s.baseZ + 15) {
                    // Fora do chunk e y >= 4 garantido por planLake: só avança o RNG.
                    const int blobs = s.rand.nextInt(4) + 4;
                    s.rand.skip((uint32_t)(blobs * 12));
                } else {
                    if (!lakeReady()) break;
                    makeLake(WATER);
                }
            }
            planLake(LAVA);
            s.stage = ST_LAVA_LAKE;
            break;
        case ST_LAVA_LAKE:
            if (s.lake.active) {
                if (!lakeReady()) break;
                makeLake(LAVA);
            }
            s.rand.skip(40);     // masmorras usam sorteio próprio; o resto do mundo não muda
            s.treesLeft = 10;
            s.stage = ST_CLAY;
            break;
        case ST_CLAY:
            if (s.treesLeft-- > 0) {
                const int x = s.ox * 16 + s.rand.nextInt(16);
                const int y = s.rand.nextInt(128);
                const int z = s.oz * 16 + s.rand.nextInt(16);
                if (y < SEA_LEVEL && waterTerrain(x, y, z)) vein(x, y, z, 32, CLAY, SAND);
                break;
            }
            s.stage = ST_SOIL;
            break;
        case ST_SOIL:
            if (veinStep(SOIL_VEINS, 2, 1)) s.stage = ST_COAL;
            break;
        case ST_COAL:
            if (veinStep(COAL_VEINS, 2, 1)) s.stage = ST_ORES;
            break;
        case ST_ORES:
            if (!veinStep(ORE_VEINS, 3, 1)) break;
            {
                const int x = s.ox * 16 + s.rand.nextInt(16);
                int y = s.rand.nextInt(16);
                y += s.rand.nextInt(16);
                const int z = s.oz * 16 + s.rand.nextInt(16);
                vein(x, y, z, 6, LAPIS_ORE, STONE);
            }
            s.oreRand = s.rand;
            s.oreRand.setSeed(worldSeed ^ ((uint64_t)(int64_t)s.ox * 0x9E3779B97F4A7C15ULL) ^
                              ((uint64_t)(int64_t)s.oz * 0xC2B2AE3D27D4EB4FULL));
            s.stage = ST_EXTRA_ORES;
            break;
        case ST_EXTRA_ORES: {
            const JavaRandom main = s.rand;
            s.rand = s.oreRand;
            const bool done = veinStep(EXTRA_VEINS, 5, ORE_EXTRA_PASSES);
            s.oreRand = s.rand;
            s.rand = main;
            if (done) s.stage = ST_TREE_COUNT;
            break;
        }
        case ST_TREE_COUNT:
            s.treesLeft = treeCount();
            s.stage = ST_TREES;
            break;
        case ST_TREES:
            if (s.treesLeft > 0) {
                s.treesLeft--;
                oneTree();
                break;
            }
            s.stage = ST_FLOWERS;
            break;
        case ST_FLOWERS:
            if (flowerStep()) s.stage = ST_PLANTS;
            break;
        case ST_PLANTS:
            if (!plantStep()) break;
            s.originIndex++;
            if (s.originIndex < 4) startOrigin();
            break;
    }
    return false;
}

} // namespace terrain
