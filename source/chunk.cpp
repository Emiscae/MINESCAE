// Geração de terreno no estilo Beta 1.7.3: relevo por densidade 3D, superfície por
// bioma, cavernas e (em populate.cpp) decoração. Tudo dividido em passos pequenos.
#include "chunk.h"
#include "terrain.h"

#include <math.h>

namespace terrain {
uint64_t worldSeed = 0;
NoiseTable treeNoise[8];
}

using namespace terrain;

namespace {

const int SEA_LEVEL = 64;
const double NOISE_SCALE = 684.412;

NoiseTable s_low[16], s_high[16], s_selector[8];
NoiseTable s_beach[4], s_depthSurface[4];
NoiseTable s_scale[10], s_depth[16];

// ---------------------------------------------------------------------------
// Colunas de densidade (grade 5x5x17 por chunk), com cache
// ---------------------------------------------------------------------------

struct Column {
    int32_t cx, cz;
    int8_t i, k;
    bool used;
    int32_t d[17];                        // Q16
};

const int COLUMN_CACHE = 512;
Column s_columns[COLUMN_CACHE];

inline int columnSlot(int cx, int cz, int i, int k) {
    const uint32_t h = (uint32_t)(cx * 5 + i) * 73u + (uint32_t)(cz * 5 + k);
    return (int)(h & (COLUMN_CACHE - 1));
}

void computeColumn(Column& c) {
    // O clima é lido em um ponto da própria célula (blocos 1, 4, 7, 10 e 13 do chunk).
    const Climate climate = biomeClimate(c.cx * 16 + c.i * 3 + 1, c.cz * 16 + c.k * 3 + 1);
    const int gx = c.cx * 4 + c.i;
    const int gz = c.cz * 4 + c.k;

    int64_t scaleValue, depthValue;
    perlinOctaves2D(s_scale, 10, &scaleValue, gx, gz, 1, 1, 1.121, 1.121);
    perlinOctaves2D(s_depth, 16, &depthValue, gx, gz, 1, 1, 200.0, 200.0);

    // Colunas secas têm relevo mais "achatável"; úmidas e quentes, mais acidentado.
    double dry = 1.0 - climate.humidity * climate.temperature;
    dry *= dry;
    dry *= dry;
    const double wetness = 1.0 - dry;

    double scale = ((double)scaleValue / NOISE_ONE + 256.0) / 512.0 * wetness;
    if (scale > 1.0) scale = 1.0;

    double depth = (double)depthValue / NOISE_ONE / 8000.0;
    if (depth < 0.0) depth = -depth * 0.3;
    depth = depth * 3.0 - 2.0;
    if (depth < 0.0) {
        depth /= 2.0;
        if (depth < -1.0) depth = -1.0;
        depth /= 1.4;
        depth /= 2.0;
        scale = 0.0;
    } else {
        if (depth > 1.0) depth = 1.0;
        depth /= 8.0;
    }
    if (scale < 0.0) scale = 0.0;
    scale += 0.5;
    depth = depth * 17.0 / 16.0;
    const double middle = 17.0 / 2.0 + depth * 4.0;

    int64_t low[17], high[17], selector[17];
    perlinOctaves3D(s_selector, 8, selector, gx, 0.0, gz, 1, 17, 1,
                    NOISE_SCALE / 80.0, NOISE_SCALE / 160.0, NOISE_SCALE / 80.0);
    // O seletor costuma estar fora de 0..1: aí um dos dois ruídos nem precisa ser calculado.
    bool needLow = false, needHigh = false;
    for (int y = 0; y < 17; y++) {
        low[y] = high[y] = 0;
        if (selector[y] < 10 * (int64_t)NOISE_ONE) needLow = true;
        if (selector[y] > -10 * (int64_t)NOISE_ONE) needHigh = true;
    }
    // As oitavas 0..3 somam no máximo ~0,03 de densidade: ficam de fora.
    if (needLow)
        perlinOctaves3D(s_low, 16, low, gx, 0.0, gz, 1, 17, 1, NOISE_SCALE, NOISE_SCALE, NOISE_SCALE, 4);
    if (needHigh)
        perlinOctaves3D(s_high, 16, high, gx, 0.0, gz, 1, 17, 1, NOISE_SCALE, NOISE_SCALE, NOISE_SCALE, 4);

    for (int y = 0; y < 17; y++) {
        double falloff = ((double)y - middle) * 12.0 / scale;
        if (falloff < 0.0) falloff *= 4.0;

        const double a = (double)low[y] * (1.0 / (512.0 * NOISE_ONE));
        const double b = (double)high[y] * (1.0 / (512.0 * NOISE_ONE));
        const double mix = ((double)selector[y] * (1.0 / (10.0 * NOISE_ONE)) + 1.0) / 2.0;

        double density = mix < 0.0 ? a : (mix > 1.0 ? b : a + (b - a) * mix);
        density -= falloff;
        if (y > 13) {                                   // fecha o topo do mundo
            const double t = (double)((float)(y - 13) / 3.0f);
            density = density * (1.0 - t) - 10.0 * t;
        }
        c.d[y] = (int32_t)(density * 65536.0);
    }
}

const Column& column(int cx, int cz, int i, int k, bool* computed = nullptr) {
    Column& c = s_columns[columnSlot(cx, cz, i, k)];
    const bool hit = c.used && c.cx == cx && c.cz == cz && c.i == i && c.k == k;
    if (!hit) {
        c.used = true;
        c.cx = cx;
        c.cz = cz;
        c.i = (int8_t)i;
        c.k = (int8_t)k;
        computeColumn(c);
    }
    if (computed) *computed = !hit;
    return c;
}

// ---------------------------------------------------------------------------
// Estado do trabalho em andamento
// ---------------------------------------------------------------------------

enum Phase {
    PHASE_IDLE = 0, PHASE_CLIMATE, PHASE_COLUMNS, PHASE_FILL, PHASE_SURFACE_NOISE,
    PHASE_SURFACE, PHASE_CAVES, PHASE_POPULATE
};

struct Job {
    Phase phase;
    int chunkX, chunkZ;
    Blocks blocks;
    int index;

    int32_t density[5][5][17];
    uint8_t cold[256];                    // temperatura < 0.5 (água vira gelo na superfície)
    uint8_t biome[256];

    int64_t sand[256], gravel[256], stone[256];
    JavaRandom rand;

    // Cavernas
    int64_t mulX, mulZ;
    int source;                           // qual dos 17x17 chunks vizinhos
    int caveCount, caveIndex;
    JavaRandom caveRand;
};

Job s_job;

// ---------------------------------------------------------------------------
// Relevo
// ---------------------------------------------------------------------------

// Uma célula 4x8x4 por chamada.
void fillCell(Job& j, int cx, int cz, int cy) {
    const int32_t* c00 = j.density[cx][cz];
    const int32_t* c01 = j.density[cx][cz + 1];
    const int32_t* c10 = j.density[cx + 1][cz];
    const int32_t* c11 = j.density[cx + 1][cz + 1];

    int32_t v00 = c00[cy], v01 = c01[cy], v10 = c10[cy], v11 = c11[cy];
    const int32_t s00 = (c00[cy + 1] - v00) / 8, s01 = (c01[cy + 1] - v01) / 8;
    const int32_t s10 = (c10[cy + 1] - v10) / 8, s11 = (c11[cy + 1] - v11) / 8;

    for (int y = 0; y < 8; y++) {
        const int by = cy * 8 + y;
        int32_t a = v00, b = v01;
        const int32_t da = (v10 - v00) / 4, db = (v11 - v01) / 4;
        for (int x = 0; x < 4; x++) {
            const int bx = cx * 4 + x;
            int32_t value = a;
            const int32_t dz = (b - a) / 4;
            for (int z = 0; z < 4; z++) {
                const int bz = cz * 4 + z;
                uint8_t block = AIR;
                if (by < SEA_LEVEL) block = (by >= SEA_LEVEL - 1 && j.cold[bx * 16 + bz]) ? ICE : WATER;
                if (value > 0) block = STONE;
                j.blocks[bx][by][bz] = block;
                value += dz;
            }
            a += da;
            b += db;
        }
        v00 += s00; v01 += s01; v10 += s10; v11 += s11;
    }
}

// ---------------------------------------------------------------------------
// Superfície
// ---------------------------------------------------------------------------

void surfaceColumn(Job& j, int x, int z) {
    const int n = x * 16 + z;
    const bool desert = j.biome[n] == BIOME_DESERT;
    const bool sandy = (double)j.sand[n] / NOISE_ONE + j.rand.nextDouble() * 0.2 > 0.0;
    const bool gravelly = (double)j.gravel[n] / NOISE_ONE + j.rand.nextDouble() * 0.2 > 3.0;
    const int depth = (int)((double)j.stone[n] / NOISE_ONE / 3.0 + 3.0 + j.rand.nextDouble() * 0.25);

    const uint8_t biomeTop = desert ? SAND : GRASS;
    const uint8_t biomeFiller = desert ? SAND : DIRT;
    uint8_t top = biomeTop, filler = biomeFiller;
    int remaining = -1;

    for (int y = CHUNK_HEIGHT - 1; y >= 0; y--) {
        uint8_t* block = &j.blocks[x][y][z];
        if (y <= j.rand.nextInt(5)) { *block = BEDROCK; continue; }
        if (*block == AIR) { remaining = -1; continue; }
        if (*block != STONE) continue;

        if (remaining == -1) {
            if (depth <= 0) {
                top = AIR;
                filler = STONE;
            } else if (y >= SEA_LEVEL - 4 && y <= SEA_LEVEL + 1) {
                top = biomeTop;
                filler = biomeFiller;
                if (gravelly) { top = AIR; filler = GRAVEL; }
                if (sandy) { top = SAND; filler = SAND; }
            }
            if (y < SEA_LEVEL && top == AIR) top = WATER;
            remaining = depth;
            *block = (y >= SEA_LEVEL - 1) ? top : filler;
        } else if (remaining > 0) {
            remaining--;
            *block = filler;
            if (remaining == 0 && filler == SAND) {
                remaining = j.rand.nextInt(4);
                filler = SANDSTONE;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Cavernas (só esculpem o chunk atual; partem de chunks a até 8 de distância)
// ---------------------------------------------------------------------------

const float PI_F = 3.1415927f;

inline int floorInt(double v) { int i = (int)v; return v < i ? i - 1 : i; }

// Modo consulta: em vez de escavar blocos, marca as salas candidatas a masmorra.
DungeonRoom* s_rooms;
int s_roomCount = 0;                      // > 0 = modo consulta

// A mesma regra de carve(): a caverna não abre se encostar em água naquele chunk.
bool touchesWater(int cx, int cz, double px, double py, double pz, double radiusH, double radiusV) {
    int x0 = floorInt(px - radiusH) - cx * 16 - 1, x1 = floorInt(px + radiusH) - cx * 16 + 1;
    int y0 = floorInt(py - radiusV) - 1,           y1 = floorInt(py + radiusV) + 1;
    int z0 = floorInt(pz - radiusH) - cz * 16 - 1, z1 = floorInt(pz + radiusH) - cz * 16 + 1;
    if (x0 < 0) x0 = 0;
    if (x1 > 16) x1 = 16;
    if (y0 < 1) y0 = 1;
    if (y1 > 120) y1 = 120;
    if (z0 < 0) z0 = 0;
    if (z1 > 16) z1 = 16;
    if (y1 + 1 < 40) return false;       // fundo demais para ter água do relevo
    for (int x = x0; x < x1; x++)
        for (int z = z0; z < z1; z++)
            for (int y = y1 + 1; y >= y0 - 1; y--) {
                if (y < 0 || y >= CHUNK_HEIGHT) continue;
                if (y < SEA_LEVEL && !terrain::solidAt(cx * 16 + x, y, cz * 16 + z)) return true;
                if (y != y0 - 1 && x != x0 && x != x1 - 1 && z != z0 && z != z1 - 1) y = y0;
            }
    return false;
}

void probeCarve(double px, double py, double pz, double radiusH, double radiusV) {
    const float invH = (float)(1.0 / radiusH), invV = (float)(1.0 / radiusV);
    int lastX = 0x7fffffff, lastZ = 0;
    bool water = false;
    for (int r = 0; r < s_roomCount; r++) {
        DungeonRoom& room = s_rooms[r];
        const int bx0 = room.x - room.rx - 1, bz0 = room.z - room.rz - 1;
        if (bx0 > px + radiusH || bx0 + 2 * room.rx + 3 < px - radiusH ||
            bz0 > pz + radiusH || bz0 + 2 * room.rz + 3 < pz - radiusH ||
            room.y - 1 > py + radiusV + 2 || room.y + 5 < py - radiusV) continue;
        for (int i = 0; i <= 2 * room.rx + 2; i++) {
            const float dx = (float)(bx0 + i + 0.5 - px) * invH;
            for (int k = 0; k <= 2 * room.rz + 2; k++) {
                const float dz = (float)(bz0 + k + 0.5 - pz) * invH;
                const float flat = dx * dx + dz * dz;
                if (flat >= 1.0f) continue;
                for (int n = 0; n < 6; n++) {
                    const int y = room.y - 1 + n;
                    // O bloco removido fica um acima do testado; abaixo de 11 vira lava.
                    const float dy = (float)(y - 1 + 0.5 - py) * invV;
                    if (y < 11 || y > 120 || dy <= -0.7f || flat + dy * dy >= 1.0f) continue;
                    const int cx = (bx0 + i) >> 4, cz = (bz0 + k) >> 4;
                    if (cx != lastX || cz != lastZ) {
                        lastX = cx;
                        lastZ = cz;
                        water = touchesWater(cx, cz, px, py, pz, radiusH, radiusV);
                    }
                    if (!water) room.carved[i][k] |= 1 << n;
                }
            }
        }
    }
}

void carve(Job& j, double px, double py, double pz, double radiusH, double radiusV) {
    if (s_roomCount) { probeCarve(px, py, pz, radiusH, radiusV); return; }
    int x0 = floorInt(px - radiusH) - j.chunkX * 16 - 1, x1 = floorInt(px + radiusH) - j.chunkX * 16 + 1;
    int y0 = floorInt(py - radiusV) - 1,                 y1 = floorInt(py + radiusV) + 1;
    int z0 = floorInt(pz - radiusH) - j.chunkZ * 16 - 1, z1 = floorInt(pz + radiusH) - j.chunkZ * 16 + 1;
    if (x0 < 0) x0 = 0;
    if (x1 > 16) x1 = 16;
    if (y0 < 1) y0 = 1;
    if (y1 > 120) y1 = 120;
    if (z0 < 0) z0 = 0;
    if (z1 > 16) z1 = 16;

    // Não abre o fundo de lagos e oceanos: basta achar água na casca da região.
    for (int x = x0; x < x1; x++) {
        for (int z = z0; z < z1; z++) {
            for (int y = y1 + 1; y >= y0 - 1; y--) {
                if (y < 0 || y >= CHUNK_HEIGHT) continue;
                if (j.blocks[x][y][z] == WATER) return;
                if (y != y0 - 1 && x != x0 && x != x1 - 1 && z != z0 && z != z1 - 1) y = y0;
            }
        }
    }

    const float invH = (float)(1.0 / radiusH), invV = (float)(1.0 / radiusV);
    const float ox = (float)(j.chunkX * 16 + 0.5 - px);
    const float oy = (float)(0.5 - py);
    const float oz = (float)(j.chunkZ * 16 + 0.5 - pz);

    for (int x = x0; x < x1; x++) {
        const float dx = (x + ox) * invH;
        for (int z = z0; z < z1; z++) {
            const float dz = (z + oz) * invH;
            const float flat = dx * dx + dz * dz;
            if (flat >= 1.0f) continue;
            bool sawGrass = false;
            for (int y = y1 - 1; y >= y0; y--) {
                const float dy = (y + oy) * invV;
                if (dy <= -0.7f || flat + dy * dy >= 1.0f) continue;
                // Como no original, o bloco removido fica um acima do testado.
                uint8_t* block = &j.blocks[x][y + 1][z];
                if (*block == GRASS) sawGrass = true;
                if (*block != STONE && *block != DIRT && *block != GRASS) continue;
                if (y < 10) {
                    *block = LAVA;
                } else {
                    *block = AIR;
                    if (sawGrass && j.blocks[x][y][z] == DIRT) j.blocks[x][y][z] = GRASS;
                }
            }
        }
    }
}

void tunnel(Job& j, int64_t seed, double px, double py, double pz, float width, float yaw, float pitch,
            int step, int length, double squash) {
    const double midX = j.chunkX * 16 + 8, midZ = j.chunkZ * 16 + 8;
    float yawDelta = 0.0f, pitchDelta = 0.0f;
    JavaRandom rand((uint64_t)seed);

    if (length <= 0) {
        const int reach = 8 * 16 - 16;
        length = reach - rand.nextInt(reach / 4);
    }
    bool room = false;
    if (step == -1) { step = length / 2; room = true; }

    const int split = rand.nextInt(length / 2) + length / 4;
    const bool steep = rand.nextInt(6) == 0;

    for (; step < length; step++) {
        const double radius = 1.5 + (double)(mcSin((float)step * PI_F / (float)length) * width);
        const double radiusV = radius * squash;
        const float c = mcCos(pitch);
        px += mcCos(yaw) * c;
        py += mcSin(pitch);
        pz += mcSin(yaw) * c;

        pitch *= steep ? 0.92f : 0.7f;
        pitch += pitchDelta * 0.1f;
        yaw += yawDelta * 0.1f;
        pitchDelta *= 0.9f;
        yawDelta *= 0.75f;
        // A ordem das chamadas ao Random importa: uma variável por chamada.
        float a = rand.nextFloat(), b = rand.nextFloat(), s = rand.nextFloat();
        pitchDelta += (a - b) * s * 2.0f;
        a = rand.nextFloat(); b = rand.nextFloat(); s = rand.nextFloat();
        yawDelta += (a - b) * s * 4.0f;

        if (!room && step == split && width > 1.0f) {
            for (int side = -1; side <= 1; side += 2) {
                const int64_t childSeed = rand.nextLong();
                const float childWidth = rand.nextFloat() * 0.5f + 0.5f;
                tunnel(j, childSeed, px, py, pz, childWidth, yaw + side * PI_F / 2.0f, pitch / 3.0f,
                       step, length, 1.0);
            }
            return;
        }
        if (!room && rand.nextInt(4) == 0) continue;

        // Na consulta a área é maior que um chunk, e a sala sempre abre no 1º passo.
        const double extra = s_roomCount ? 20.0 : 0.0;
        if (s_roomCount && room) { carve(j, px, py, pz, radius, radiusV); break; }

        const double dx = px - midX, dz = pz - midZ;
        const double left = length - step, margin = width + 2.0f + 16.0f + extra * 1.5;
        if (dx * dx + dz * dz - left * left > margin * margin) return;   // nunca mais chega aqui
        const double reach = 16.0 + radius * 2.0 + extra;
        if (px < midX - reach || pz < midZ - reach || px > midX + reach || pz > midZ + reach) continue;

        carve(j, px, py, pz, radius, radiusV);
        if (room) break;
    }
}

void caveSystem(Job& j, int sourceX, int sourceZ) {
    JavaRandom& rand = j.caveRand;
    const double x = sourceX * 16 + rand.nextInt(16);
    const int yBound = rand.nextInt(120) + 8;
    const double y = rand.nextInt(yBound);
    const double z = sourceZ * 16 + rand.nextInt(16);

    int tunnels = 1;
    if (rand.nextInt(4) == 0) {
        const int64_t seed = rand.nextLong();
        const float width = 1.0f + rand.nextFloat() * 6.0f;
        tunnel(j, seed, x, y, z, width, 0.0f, 0.0f, -1, -1, 0.5);
        tunnels += rand.nextInt(4);
    }
    for (int t = 0; t < tunnels; t++) {
        const float yaw = rand.nextFloat() * PI_F * 2.0f;
        const float pitch = (rand.nextFloat() - 0.5f) * 2.0f / 8.0f;
        const float a = rand.nextFloat();
        const float b = rand.nextFloat();
        const int64_t seed = rand.nextLong();
        tunnel(j, seed, x, y, z, a * 2.0f + b, yaw, pitch, 0, 0, 1.0);
    }
}

// Um passo: ou avança pelos chunks de origem sem caverna, ou escava um sistema.
bool caveStep(Job& j) {
    if (j.caveIndex < j.caveCount) {
        const int source = j.source - 1;
        caveSystem(j, j.chunkX - 8 + source / 17, j.chunkZ - 8 + source % 17);
        j.caveIndex++;
        return false;
    }
    for (int scanned = 0; scanned < 8 && j.source < 17 * 17; scanned++) {
        const int sx = j.chunkX - 8 + j.source / 17, sz = j.chunkZ - 8 + j.source % 17;
        j.source++;
        const uint64_t mixed = (uint64_t)(int64_t)sx * (uint64_t)j.mulX +
                               (uint64_t)(int64_t)sz * (uint64_t)j.mulZ;
        j.caveRand.setSeed(mixed ^ worldSeed);
        int count = j.caveRand.nextInt(40) + 1;
        count = j.caveRand.nextInt(count) + 1;
        count = j.caveRand.nextInt(count);
        if (j.caveRand.nextInt(15) != 0) count = 0;
        if (count > 0) {
            j.caveCount = count;
            j.caveIndex = 0;
            return false;
        }
    }
    return j.source >= 17 * 17;
}

} // namespace

// ---------------------------------------------------------------------------
// Consultas ao relevo (usadas pela decoração)
// ---------------------------------------------------------------------------

namespace terrain {

float mcSin(float v) {
    const int i = (int)(v * 10430.378f) & 65535;
    return sinf(i * (6.2831853f / 65536.0f));
}

float mcCos(float v) {
    const int i = (int)(v * 10430.378f + 16384.0f) & 65535;
    return sinf(i * (6.2831853f / 65536.0f));
}

void caveProbeBegin(DungeonRoom* rooms, int count) {
    s_rooms = rooms;
    s_roomCount = count;
    s_job.source = 0;
    s_job.caveCount = s_job.caveIndex = 0;
}

bool caveProbeStep() {
    if (!caveStep(s_job)) return false;
    s_roomCount = 0;
    return true;
}

bool prefetchColumn(int chunkX, int chunkZ, int i, int k) {
    bool computed = false;
    column(chunkX, chunkZ, i, k, &computed);
    return computed;
}

namespace {

// Densidade nos 17 níveis da grade, já interpolada em x/z.
void blendColumns(int x, int z, int yFirst, int yLast, int64_t out[17]) {
    const int cx = x >> 4, cz = z >> 4;
    const int i = (x & 15) >> 2, k = (z & 15) >> 2;
    const int fx = x & 3, fz = z & 3;
    const int weight[4] = { (4 - fx) * (4 - fz), (4 - fx) * fz, fx * (4 - fz), fx * fz };
    for (int y = yFirst; y <= yLast; y++) out[y] = 0;
    for (int c = 0; c < 4; c++) {
        if (!weight[c]) continue;
        const Column& col = column(cx, cz, i + (c >> 1), k + (c & 1));
        for (int y = yFirst; y <= yLast; y++) out[y] += (int64_t)col.d[y] * weight[c];
    }
}

} // namespace

bool solidAt(int x, int y, int z) {
    if (y < 0 || y >= CHUNK_HEIGHT) return false;
    const int cy = y >> 3, f = y & 7;
    int64_t d[17];
    blendColumns(x, z, cy, cy + 1, d);
    return d[cy] * (8 - f) + d[cy + 1] * f > 0;
}

int surfaceHeight(int x, int z) {
    int64_t d[17];
    blendColumns(x, z, 0, 16, d);
    for (int cy = 15; cy >= 0; cy--) {
        if (d[cy] <= 0 && d[cy + 1] <= 0) continue;
        for (int f = 7; f >= 0; f--)
            if (d[cy] * (8 - f) + d[cy + 1] * f > 0) return cy * 8 + f;
    }
    return 0;
}

bool sandyShore(int x, int z) {
    // A areia usa o ruído 3D com o z do mundo no eixo y; repetimos a coluna inteira
    // do chunk para reproduzir a peculiaridade do original.
    int64_t line[16], gravel;
    perlinOctaves3D(s_beach, 4, line, x, (z >> 4) * 16, 0.0, 1, 16, 1, 1.0 / 32.0, 1.0 / 32.0, 1.0);
    perlinOctaves2D(s_beach, 4, &gravel, x, z, 1, 1, 1.0 / 32.0, 1.0 / 32.0);
    // +0.1 = média do sorteio de 0..0.2 que o original soma em cada coluna.
    return line[z & 15] > -(NOISE_ONE / 10) || gravel > 29 * (NOISE_ONE / 10);
}

} // namespace terrain

// ---------------------------------------------------------------------------
// API pública
// ---------------------------------------------------------------------------

namespace {

template <int N>
void initNoise(NoiseTable (&t)[N], JavaRandom& rand) {
    for (int i = 0; i < N; i++) t[i].init(rand);
}

} // namespace

void chunkGenInit(uint64_t seed) {
    worldSeed = seed;
    biomeInit(seed);

    // A ordem de criação precisa ser exatamente esta.
    JavaRandom rand(seed);
    initNoise(s_low, rand);
    initNoise(s_high, rand);
    initNoise(s_selector, rand);
    initNoise(s_beach, rand);
    initNoise(s_depthSurface, rand);
    initNoise(s_scale, rand);
    initNoise(s_depth, rand);
    initNoise(treeNoise, rand);

    for (int i = 0; i < COLUMN_CACHE; i++) s_columns[i].used = false;

    JavaRandom caveSeed(seed);
    s_job.mulX = caveSeed.nextLong() / 2 * 2 + 1;
    s_job.mulZ = caveSeed.nextLong() / 2 * 2 + 1;
    s_job.phase = PHASE_IDLE;
}

void chunkGenBegin(int chunkX, int chunkZ, uint8_t blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE]) {
    s_job.phase = PHASE_CLIMATE;
    s_job.chunkX = chunkX;
    s_job.chunkZ = chunkZ;
    s_job.blocks = blocks;
    s_job.index = 0;
}

int chunkGenStage() {
    return s_job.phase == PHASE_POPULATE ? 20 + terrain::populateStage() : (int)s_job.phase;
}

bool chunkGenStep() {
    Job& j = s_job;

    switch (j.phase) {
        case PHASE_CLIMATE: {                         // 128 passos de 2 colunas
            for (int n = j.index * 2; n < j.index * 2 + 2; n++) {
                const int x = j.chunkX * 16 + n / 16, z = j.chunkZ * 16 + n % 16;
                const Climate c = biomeClimate(x, z);
                biomeRemember(x, z, c);
                j.cold[n] = c.temperature < 0.5;
                j.biome[n] = biomeFromClimate(c);
            }
            if (++j.index >= 128) { j.phase = PHASE_COLUMNS; j.index = 0; }
            return false;
        }

        case PHASE_COLUMNS: {                         // 25 colunas
            const int i = j.index / 5, k = j.index % 5;
            const Column& c = column(j.chunkX, j.chunkZ, i, k);
            for (int y = 0; y < 17; y++) j.density[i][k][y] = c.d[y];
            if (++j.index >= 25) { j.phase = PHASE_FILL; j.index = 0; }
            return false;
        }

        case PHASE_FILL: {                            // 128 passos de 2 células
            for (int n = 0; n < 2; n++, j.index++)
                fillCell(j, (j.index / 16) / 4, (j.index / 16) % 4, j.index % 16);
            if (j.index >= 256) { j.phase = PHASE_SURFACE_NOISE; j.index = 0; }
            return false;
        }

        case PHASE_SURFACE_NOISE: {
            const double bx = j.chunkX * 16, bz = j.chunkZ * 16;
            const double s = 1.0 / 32.0;
            if (j.index == 0) {
                perlinOctaves3D(s_beach, 4, j.sand, bx, bz, 0.0, 16, 16, 1, s, s, 1.0);
            } else if (j.index == 1) {
                perlinOctaves2D(s_beach, 4, j.gravel, bx, bz, 16, 16, s, s);
            } else {
                perlinOctaves3D(s_depthSurface, 4, j.stone, bx, bz, 0.0, 16, 16, 1, s * 2, s * 2, s * 2);
                j.rand.setSeed((uint64_t)(int64_t)j.chunkX * 341873128712ULL +
                               (uint64_t)(int64_t)j.chunkZ * 132897987541ULL);
                j.phase = PHASE_SURFACE;
                j.index = 0;
                return false;
            }
            j.index++;
            return false;
        }

        case PHASE_SURFACE: {                         // 64 passos de 4 colunas
            for (int n = 0; n < 4; n++, j.index++) surfaceColumn(j, j.index / 16, j.index % 16);
            if (j.index >= 256) {
                j.phase = PHASE_CAVES;
                j.source = 0;
                j.caveCount = j.caveIndex = 0;
            }
            return false;
        }

        case PHASE_CAVES:
            if (caveStep(j)) {
                populateBegin(j.chunkX, j.chunkZ, j.blocks);
                j.phase = PHASE_POPULATE;
            }
            return false;

        case PHASE_POPULATE:
            if (!populateStep()) return false;
            j.phase = PHASE_IDLE;
            return true;

        case PHASE_IDLE:
        default:
            return true;
    }
}

void chunkGenerate(int chunkX, int chunkZ, uint8_t blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE]) {
    chunkGenBegin(chunkX, chunkZ, blocks);
    while (!chunkGenStep()) {}
}
