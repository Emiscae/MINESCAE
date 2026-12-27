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

enum Stage {
    ST_BEGIN, ST_WATER_LAKE, ST_LAVA_LAKE, ST_CLAY, ST_SOIL, ST_COAL, ST_ORES,
    ST_EXTRA_ORES, ST_TREE_COUNT, ST_TREES, ST_FLOWERS, ST_PLANTS
};

struct LakePlan { bool active; int x, y, z; int column; };

struct Populate {
    int chunkX, chunkZ;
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
    return y >= 0 && y < CHUNK_HEIGHT && (x >> 4) == s.chunkX && (z >> 4) == s.chunkZ;
}
inline uint8_t* at(int x, int y, int z) {
    return inTarget(x, y, z) ? &s.blocks[x & 15][y][z & 15] : nullptr;
}
inline void put(int x, int y, int z, uint8_t block) {
    if (uint8_t* b = at(x, y, z)) *b = block;
}
// Fora do alvo não sabemos o bloco; BLOCK_ID_END nunca casa com nada.
inline uint8_t get(int x, int y, int z) {
    const uint8_t* b = at(x, y, z);
    return b ? *b : (uint8_t)BLOCK_ID_END;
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
    const int x1 = (s.lake.x + 15) / 4 + 1, z1 = (s.lake.z + 15) / 4 + 1;
    const int wide = x1 - x0 + 2, deep = z1 - z0 + 2;
    while (s.lake.column < wide * deep) {
        const int gx = x0 + s.lake.column / deep, gz = z0 + s.lake.column % deep;
        s.lake.column++;
        if (prefetchColumn(gx >> 2, gz >> 2, gx & 3, gz & 3)) return false;
    }
    return true;
}

inline int lakeIndex(int x, int z, int y) { return (x * 16 + z) * 8 + y; }

bool lakeBorder(int x, int z, int y) {
    if (s_lakeMask[lakeIndex(x, z, y)]) return false;
    return (x < 15 && s_lakeMask[lakeIndex(x + 1, z, y)]) || (x > 0 && s_lakeMask[lakeIndex(x - 1, z, y)]) ||
           (z < 15 && s_lakeMask[lakeIndex(x, z + 1, y)]) || (z > 0 && s_lakeMask[lakeIndex(x, z - 1, y)]) ||
           (y < 7 && s_lakeMask[lakeIndex(x, z, y + 1)]) || (y > 0 && s_lakeMask[lakeIndex(x, z, y - 1)]);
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
        const double a = s.rand.nextDouble() * 6.0 + 3.0;
        const double b = s.rand.nextDouble() * 4.0 + 2.0;
        const double c = s.rand.nextDouble() * 6.0 + 3.0;
        const float px = (float)(s.rand.nextDouble() * (16.0 - a - 2.0) + 1.0 + a / 2.0);
        const float py = (float)(s.rand.nextDouble() * (8.0 - b - 4.0) + 2.0 + b / 2.0);
        const float pz = (float)(s.rand.nextDouble() * (16.0 - c - 2.0) + 1.0 + c / 2.0);
        const float ia = (float)(2.0 / a), ib = (float)(2.0 / b), ic = (float)(2.0 / c);
        for (int lx = 1; lx < 15; lx++) {
            const float dx = (lx - px) * ia;
            for (int lz = 1; lz < 15; lz++) {
                const float dz = (lz - pz) * ic;
                if (dx * dx + dz * dz >= 1.0f) continue;
                for (int ly = 1; ly < 7; ly++) {
                    const float dy = (ly - py) * ib;
                    if (dx * dx + dy * dy + dz * dz < 1.0f) s_lakeMask[lakeIndex(lx, lz, ly)] = 1;
                }
            }
        }
    }

    // O lago só existe se a borda o segura: nada de líquido acima e chão sólido abaixo.
    for (int lx = 0; lx < 16; lx++) {
        for (int lz = 0; lz < 16; lz++) {
            for (int ly = 0; ly < 8; ly++) {
                if (!lakeBorder(lx, lz, ly)) continue;
                if (ly >= 4 ? waterTerrain(x + lx, y + ly, z + lz) : !solidAt(x + lx, y + ly, z + lz)) return;
            }
        }
    }

    for (int lx = 0; lx < 16; lx++)
        for (int lz = 0; lz < 16; lz++)
            for (int ly = 0; ly < 8; ly++)
                if (s_lakeMask[lakeIndex(lx, lz, ly)]) put(x + lx, y + ly, z + lz, ly >= 4 ? (uint8_t)AIR : liquid);

    // Terra exposta pelo lago volta a ter grama.
    for (int lx = 0; lx < 16; lx++)
        for (int lz = 0; lz < 16; lz++)
            for (int ly = 4; ly < 8; ly++)
                if (s_lakeMask[lakeIndex(lx, lz, ly)] && get(x + lx, y + ly - 1, z + lz) == DIRT)
                    put(x + lx, y + ly - 1, z + lz, GRASS);

    if (liquid != LAVA) return;
    for (int lx = 0; lx < 16; lx++) {
        for (int lz = 0; lz < 16; lz++) {
            for (int ly = 0; ly < 8; ly++) {
                if (!lakeBorder(lx, lz, ly)) continue;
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
    // n = altura dentro da sala: 0 = chão, 1..4 = paredes, 5 = teto.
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
                // Na parede, a abertura da caverna (e o que fica sobre ela) continua aberta.
                if (!at(bx, by, bz)) continue;      // de outro chunk
                const bool open = !wall || carved(i, k, n) || carved(i, k, n - 1) ||
                                  !solidAt(bx, by, bz);
                put(bx, by, bz, open ? (uint8_t)AIR : (uint8_t)COBBLESTONE);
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

    // Veio longe do chunk: só consome os sorteios.
    const int reach = size / 4 + 3;
    const int minX = s.chunkX * 16 - reach, minZ = s.chunkZ * 16 - reach;
    const bool near = x + 8 >= minX && x + 8 <= minX + 15 + 2 * reach &&
                      z + 8 >= minZ && z + 8 <= minZ + 15 + 2 * reach;
    const float spreadX = near ? mcSin(angle) * size / 8.0f : 0.0f;
    const float spreadZ = near ? mcCos(angle) * size / 8.0f : 0.0f;
    const float x0 = (float)(x + 8) + spreadX, x1 = (float)(x + 8) - spreadX;
    const float z0 = (float)(z + 8) + spreadZ, z1 = (float)(z + 8) - spreadZ;
    const int y0 = y + lift0 + 2;
    const int y1 = y + lift1 + 2;

    if (!near) { s.rand.skip(2 * (size + 1)); return; }   // cada nextDouble são 2 passos

    for (int l = 0; l <= size; l++) {
        const double random = s.rand.nextDouble();
        const float t = (float)l / (float)size;
        const float px = x0 + (x1 - x0) * t;
        const float py = y0 + (float)(y1 - y0) * t;
        const float pz = z0 + (z1 - z0) * t;
        const float thickness = (float)(random * size / 16.0);
        const float r = ((mcSin((float)l * PI_F / (float)size) + 1.0f) * thickness + 1.0f) / 2.0f;
        const float inv = 1.0f / r;

        const int bx0 = (int)floorf(px - r), bx1 = (int)floorf(px + r);
        const int by0 = (int)floorf(py - r), by1 = (int)floorf(py + r);
        const int bz0 = (int)floorf(pz - r), bz1 = (int)floorf(pz + r);
        for (int bx = bx0; bx <= bx1; bx++) {
            if ((bx >> 4) != s.chunkX) continue;
            const float dx = (bx + 0.5f - px) * inv;
            if (dx * dx >= 1.0f) continue;
            for (int by = by0; by <= by1; by++) {
                const float dy = (by + 0.5f - py) * inv;
                if (dx * dx + dy * dy >= 1.0f) continue;
                for (int bz = bz0; bz <= bz1; bz++) {
                    const float dz = (bz + 0.5f - pz) * inv;
                    if (dx * dx + dy * dy + dz * dz >= 1.0f) continue;
                    uint8_t* b = at(bx, by, bz);
                    if (b && *b == replaces) *b = block;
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
    uint8_t* b = at(x, y, z);
    if (b && (*b == AIR || blockIsPlant(*b) || *b == SNOW_LAYER)) *b = leaves;
}

void trunk(int x, int y, int z, uint8_t log) {
    uint8_t* b = at(x, y, z);
    if (b && (*b == AIR || blockIsPlant(*b) || blockIsLeaves(*b))) *b = log;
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
    const int y = treeBase(x, z);
    if (y < 0) return;
    const int limit = 5 + rand.nextInt(12);
    if (y + limit + 4 >= CHUNK_HEIGHT) return;

    int height = (int)(limit * 0.618);
    if (height >= limit) height = limit - 1;
    int perLayer = (int)(1.382 + (limit / 13.0) * (limit / 13.0));
    if (perLayer < 1) perLayer = 1;

    struct Node { int x, y, z, base; };
    Node nodes[48];
    int count = 0;
    const int crown = y + height;
    nodes[count++] = { x, y + limit - 5, z, crown };

    for (int ly = y + limit - 6, rel = limit - 5; rel >= 0; ly--, rel--) {
        if ((float)rel < limit * 0.3f) continue;
        const float half = limit / 2.0f, off = limit / 2.0f - rel;
        const float size = (off == 0.0f ? half : (fabsf(off) >= half ? 0.0f : sqrtf(half * half - off * off))) * 0.5f;
        for (int n = 0; n < perLayer && count < 48; n++) {
            const float a = rand.nextFloat();
            const float b = rand.nextFloat();
            const float distance = size * (a + 0.328f);
            const float angle = b * 2.0f * 3.14159f;
            const int nx = (int)floorf(distance * sinf(angle) + x + 0.5f);
            const int nz = (int)floorf(distance * cosf(angle) + z + 0.5f);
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
            for (int dx = -r; dx <= r; dx++) {
                for (int dz = -r; dz <= r; dz++) {
                    const float fx = abs(dx) + 0.5f, fz = abs(dz) + 0.5f;
                    if (fx * fx + fz * fz <= radius * radius)
                        leaf(nodes[n].x + dx, nodes[n].y + i, nodes[n].z + dz, LEAVES);
                }
            }
        }
    }
    for (int i = 0; i <= height; i++) trunk(x, y + i, z, LOG);
    for (int n = 0; n < count; n++) {
        const Node& node = nodes[n];
        if (node.base - y < limit * 0.2) continue;
        const int dx = node.x - x, dy = node.y - node.base, dz = node.z - z;
        int steps = abs(dx);
        if (abs(dy) > steps) steps = abs(dy);
        if (abs(dz) > steps) steps = abs(dz);
        for (int i = 1; i <= steps; i++) {
            const float t = (float)i / steps;
            trunk((int)floorf(x + dx * t + 0.5f), (int)floorf(node.base + dy * t + 0.5f),
                  (int)floorf(z + dz * t + 0.5f), LOG);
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
        sum += value * (1 << o);
    }
    const double noise = (double)sum / NOISE_ONE;
    const int base = (int)((noise / 8.0 + s.rand.nextDouble() * 4.0 + 4.0) / 3.0);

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
    // Longe demais para alcançar o chunk? Ainda precisa consumir os mesmos sorteios,
    // o que as funções de árvore fazem sozinhas (put/leaf ignoram o que cai fora).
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

bool shaded(int x, int y, int z) {
    for (int above = y + 1; above < CHUNK_HEIGHT; above++)
        if (get(x, above, z) != AIR) return true;
    return false;
}

void plant(const Point& p, uint8_t block) {
    if (get(p.x, p.y, p.z) != AIR) return;
    const uint8_t below = get(p.x, p.y - 1, p.z);
    bool ok;
    if (block == BROWN_MUSHROOM || block == RED_MUSHROOM)
        ok = (below == STONE || below == DIRT || below == GRASS || below == GRAVEL) && shaded(p.x, p.y, p.z);
    else if (block == DEAD_BUSH)
        ok = below == SAND;
    else
        ok = below == GRASS || below == DIRT;
    if (ok) put(p.x, p.y, p.z, block);
}

void flowerPatch(uint8_t block) {
    const Point center = randomPoint();
    for (int i = 0; i < 64; i++) plant(jitter(center), block);
}

// Grama alta e arbustos começam descendo do y sorteado até encontrar o chão.
void groundPatch(uint8_t block, int tries) {
    Point center = randomPoint();
    // Só calcula o relevo se o tufo puder alcançar este chunk.
    const int minX = s.chunkX * 16 - 7, minZ = s.chunkZ * 16 - 7;
    if (center.x >= minX && center.x < minX + 30 && center.z >= minZ && center.z < minZ + 30) {
        int top = surfaceHeight(center.x, center.z);
        if (top < SEA_LEVEL - 1) top = SEA_LEVEL - 1;
        if (center.y > top) center.y = top;
    }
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

void flowersAndGrass() {
    for (int i = flowerCount(); i > 0; i--) flowerPatch(DANDELION);
    for (int i = grassCount(); i > 0; i--) {
        uint8_t block = TALL_GRASS;
        if (s.biome == BIOME_RAINFOREST && s.rand.nextInt(3) != 0) block = FERN;
        groundPatch(block, 128);
    }
    if (s.biome == BIOME_DESERT)
        for (int i = 0; i < 2; i++) groundPatch(DEAD_BUSH, 4);
    if (s.rand.nextInt(2) == 0) flowerPatch(ROSE);
    if (s.rand.nextInt(4) == 0) flowerPatch(BROWN_MUSHROOM);
    if (s.rand.nextInt(8) == 0) flowerPatch(RED_MUSHROOM);
}

void sugarCane() {
    const Point center = randomPoint();
    for (int i = 0; i < 20; i++) {
        int a = s.rand.nextInt(4), b = s.rand.nextInt(4);
        const int x = center.x + a - b;
        a = s.rand.nextInt(4); b = s.rand.nextInt(4);
        const int z = center.z + a - b;
        const int y = center.y;
        if (y != SEA_LEVEL) continue;             // só na margem do mar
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
    for (int i = 0; i < 64; i++) {
        const Point p = jitter(center);
        if (get(p.x, p.y, p.z) == AIR && get(p.x, p.y - 1, p.z) == GRASS) put(p.x, p.y, p.z, PUMPKIN);
    }
}

void cacti() {
    const Point center = randomPoint();
    for (int i = 0; i < 10; i++) {
        const Point p = jitter(center);
        if (p.y < SEA_LEVEL || p.y > 120 || !airTerrain(p.x, p.y, p.z)) continue;
        const int bound = s.rand.nextInt(3) + 1;
        const int height = 1 + s.rand.nextInt(bound);
        for (int h = 0; h < height; h++) {
            const int y = p.y + h;
            const uint8_t below = get(p.x, y - 1, p.z);
            if (get(p.x, y, p.z) != AIR || (below != SAND && below != CACTUS)) break;
            // Cacto não pode encostar em blocos pelos lados.
            const int side[4][2] = { {-1, 0}, {1, 0}, {0, -1}, {0, 1} };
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

void otherPlants() {
    for (int i = 0; i < 10; i++) sugarCane();
    if (s.rand.nextInt(32) == 0) pumpkins();
    if (s.biome == BIOME_DESERT)
        for (int i = 0; i < 10; i++) cacti();
}

// ---- neve -------------------------------------------------------------------

void snowColumn(int lx, int lz) {
    int y = CHUNK_HEIGHT - 1;
    while (y > 0 && blockIsPassable(s.blocks[lx][y][lz])) y--;
    const uint8_t ground = s.blocks[lx][y][lz];
    y++;
    if (y >= CHUNK_HEIGHT || s.blocks[lx][y][lz] != AIR) return;
    if (ground == ICE || ground == WATER || ground == LAVA || ground == CACTUS) return;
    const Climate c = biomeClimate(s.chunkX * 16 + lx, s.chunkZ * 16 + lz);
    if (c.temperature - (y - 64) / 64.0 * 0.3 < 0.5) s.blocks[lx][y][lz] = SNOW_LAYER;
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
        for (int z = 0; z < 16; z++) snowColumn(s.snowRow, z);
        return ++s.snowRow >= 16;
    }

    switch (s.stage) {
        case ST_BEGIN: {
            s.biome = biomeFromClimate(biomeClimate(s.ox * 16 + 16, s.oz * 16 + 16));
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
                if (!lakeReady()) break;
                makeLake(WATER);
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
            // Minérios a mais, além dos da Beta. Usam um sorteio separado, então
            // o resto do mundo (árvores, plantas) não muda.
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
