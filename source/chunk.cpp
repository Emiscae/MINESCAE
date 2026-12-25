#include "chunk.h"

#include <cstdint>
#include <cmath>
#include <vector>
#include <algorithm>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

enum BlockID {
    AIR = 0,
    STONE = 1,
    GRASS = 2,
    DIRT = 3,
    BEDROCK = 4,
    GRAVEL = 5,
    CLAY = 6,
    SNOW = 8,
    ICE = 15,
    GLASS = 16,
    LOG = 17,
    LEAVES = 18,
    SPONGE = 19,
    OAK_PLANKS = 20,
    CACTUS = 21,
    IRON_BLOCK = 22,
    GOLD_BLOCK = 23,
    WHITE_WOOL = 24,
    BLACK_WOOL = 25,
    GRAY_WOOL = 26,
    RED_WOOL = 27,
    PINK_WOOL = 28,
    GREEN_WOOL = 29,
    LIME_WOOL = 30,
    BROWN_WOOL = 31,
    YELLOW_WOOL = 32,
    BLUE_WOOL = 33,
    LIGHT_BLUE_WOOL = 34,
    PURPLE_WOOL = 35,
    MAGENTA_WOOL = 36,
    CYAN_WOOL = 37,
    ORANGE_WOOL = 38,
    LIGHT_GRAY_WOOL = 39,
    SAND = 12,
    COBBLESTONE = 13,
    COBWEB,
    WATER = 9,
    OBSIDIAN = 10,
    DIAMOND_BLOCK = 11
};

const int CHUNK_X = 16;
const int CHUNK_Z = 16;
const int CHUNK_Y = 128;

class JavaRandom {
private:
    uint64_t seed;
    static const uint64_t multiplier = 0x5DEECE66DL;
    static const uint64_t addend = 0xBL;
    static const uint64_t mask = (1ULL << 48) - 1;

public:
    JavaRandom(uint64_t initial_seed = 0) {
        setSeed(initial_seed);
    }

    void setSeed(uint64_t initial_seed) {
        seed = (initial_seed ^ multiplier) & mask;
    }

    int next(int bits) {
        seed = (seed * multiplier + addend) & mask;
        return static_cast<int>(seed >> (48 - bits));
    }

    int nextInt(int bound) {
        if ((bound & -bound) == bound)
            return static_cast<int>((bound * static_cast<uint64_t>(next(31))) >> 31);
        
        int bits, val;
        do {
            bits = next(31);
            val = bits % bound;
        } while (bits - val + (bound - 1) < 0);
        return val;
    }

    double nextDouble() {
        return ((static_cast<uint64_t>(next(26)) << 27) + next(27)) / static_cast<double>(1ULL << 53);
    }
};

class NoiseGeneratorPerlin {
public:
    std::vector<int> permutations;
    double xo, yo, zo;

    NoiseGeneratorPerlin(JavaRandom& rand) {
        permutations.resize(512);
        xo = rand.nextDouble() * 256.0;
        yo = rand.nextDouble() * 256.0;
        zo = rand.nextDouble() * 256.0;

        for (int i = 0; i < 256; i++) {
            permutations[i] = i;
        }

        for (int i = 0; i < 256; i++) {
            int j = rand.nextInt(256 - i) + i;
            int temp = permutations[i];
            permutations[i] = permutations[j];
            permutations[j] = temp;
            permutations[i + 256] = permutations[i];
        }
    }

    double fade(double t) {
        return t * t * t * (t * (t * 6 - 15) + 10);
    }

    double lerp(double t, double a, double b) {
        return a + t * (b - a);
    }

    double grad(int hash, double x, double y, double z) {
        int h = hash & 15;
        double u = h < 8 ? x : y;
        double v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
        return ((h & 1) == 0 ? u : -u) + ((h & 2) == 0 ? v : -v);
    }

    double generateNoise(double x, double y, double z) {
        x += xo; y += yo; z += zo;
        // Reutiliza a parte inteira: evita chamar floor() duas vezes por eixo.
        const double floorX = std::floor(x);
        const double floorY = std::floor(y);
        const double floorZ = std::floor(z);
        int X = static_cast<int>(floorX) & 255;
        int Y = static_cast<int>(floorY) & 255;
        int Z = static_cast<int>(floorZ) & 255;

        x -= floorX; y -= floorY; z -= floorZ;
        double u = fade(x), v = fade(y), w = fade(z);

        int A = permutations[X] + Y;
        int AA = permutations[A] + Z;
        int AB = permutations[A + 1] + Z;
        int B = permutations[X + 1] + Y;
        int BA = permutations[B] + Z;
        int BB = permutations[B + 1] + Z;

        return lerp(w, lerp(v, lerp(u, grad(permutations[AA], x, y, z),
                                        grad(permutations[BA], x - 1, y, z)),
                                lerp(u, grad(permutations[AB], x, y - 1, z),
                                        grad(permutations[BB], x - 1, y - 1, z))),
                        lerp(v, lerp(u, grad(permutations[AA + 1], x, y, z - 1),
                                        grad(permutations[BA + 1], x - 1, y, z - 1)),
                                lerp(u, grad(permutations[AB + 1], x, y - 1, z - 1),
                                        grad(permutations[BB + 1], x - 1, y - 1, z - 1))));
    }
};

class NoiseGeneratorOctaves {
public:
    std::vector<NoiseGeneratorPerlin> generatorCollection;
    int octaves;

public:
    NoiseGeneratorOctaves(JavaRandom& rand, int octavesCount) {
        octaves = octavesCount;
        generatorCollection.reserve(octavesCount);
        for (int i = 0; i < octavesCount; i++) {
            generatorCollection.push_back(NoiseGeneratorPerlin(rand));
        }
    }

    void generateNoiseOctaves(double* noiseArray, int xOffset, int yOffset, int zOffset, 
                              int xSize, int ySize, int zSize, 
                              double xScale, double yScale, double zScale) {
        
        for (int i = 0; i < xSize * ySize * zSize; i++) {
            noiseArray[i] = 0.0;
        }

        double amplitude = 1.0;
        double frequency = 1.0;

        for (int o = 0; o < octaves; o++) {
            double freqX = xScale * frequency;
            double freqY = yScale * frequency;
            double freqZ = zScale * frequency;

            int index = 0;
            for (int x = 0; x < xSize; x++) {
                double posX = (xOffset + x) * freqX;
                for (int z = 0; z < zSize; z++) {
                    double posZ = (zOffset + z) * freqZ;
                    for (int y = 0; y < ySize; y++) {
                        double posY = (yOffset + y) * freqY;
                        
                        double noise = generatorCollection[o].generateNoise(posX, posY, posZ);
                        noiseArray[index] += noise * amplitude;
                        index++;
                    }
                }
            }
            
            amplitude /= 2.0;
            frequency *= 2.0;
        }
    }
}; 




void growTree(uint8_t Chunk[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE], int baseX, int baseZ, int baseY) {
    int alturaTronco = 5;

    // 1. Gera a copa de folhas
    for (int y = baseY + alturaTronco - 3; y <= baseY + alturaTronco; y++) {
        int distDoTopo = y - (baseY + alturaTronco);
        int raioFolhas = 1 - distDoTopo / 2;

        for (int x = baseX - raioFolhas; x <= baseX + raioFolhas; x++) {
            for (int z = baseZ - raioFolhas; z <= baseZ + raioFolhas; z++) {
                if (x >= 0 && x < 16 && z >= 0 && z < 16 && y >= 0 && y < 128) {
                    if (y < baseY + alturaTronco || (abs(x - baseX) + abs(z - baseZ) <= raioFolhas)) {
                        if (Chunk[x][y][z] == AIR) {
                            Chunk[x][y][z] = LEAVES;
                        }
                    }
                }
            }
        }
    }

    // 2. Ergue o tronco de madeira
    for (int y = 0; y < alturaTronco; y++) {
        if (baseY + y < 128) {
            Chunk[baseX][baseY + y][baseZ] = LOG;
        }
    }
}


// ============================================================================
// Geração em etapas
// ============================================================================

namespace {

uint64_t s_seed = 0;
NoiseGeneratorOctaves* s_noise1 = nullptr;
NoiseGeneratorOctaves* s_noise2 = nullptr;
NoiseGeneratorOctaves* s_noise3 = nullptr;
// Estado do Random logo depois de criar os ruídos. O chunk (0,0) usa isso para
// sortear a árvore, assim o mundo original continua idêntico.
JavaRandom* s_legacyRand = nullptr;

enum GenPhase {
    PHASE_IDLE = 0,
    PHASE_DENSITY,     // 125 passos: quatro amostras verticais por passo
    PHASE_INTERP,      // 256 passos: uma celula vertical por passo
    PHASE_CAVE_SETUP,  // 1 passo
    PHASE_CAVE,        // N passos: CAVE_ITERS_PER_STEP iterações do túnel por passo
    PHASE_BIOME,       // 64 passos: quatro colunas z por passo
    PHASE_TREE         // 1 passo
};

const int CAVE_ITERS_PER_STEP = 1;

struct GenJob {
    GenPhase phase;
    int chunkX, chunkZ;
    uint8_t (*blocks)[CHUNK_HEIGHT][CHUNK_SIZE];
    int index;

    double density[5][5][17];

    JavaRandom caveRand;
    double caveX, caveY, caveZ, caveYaw, cavePitch, caveRadiusBase;
    int caveLength;

    GenJob() : phase(PHASE_IDLE), chunkX(0), chunkZ(0), blocks(nullptr), index(0),
               caveRand(0), caveX(0), caveY(0), caveZ(0), caveYaw(0), cavePitch(0),
               caveRadiusBase(0), caveLength(0) {}
};

GenJob s_job;

// ---- Fase 1: densidade ------------------------------------------------------
void stepDensityColumn(GenJob& j, int x, int z, int yBegin, int yEnd) {
    const double xScale = 684.412;
    const double yScale = 684.412;
    const double zScale = 684.412;

    double posX = (j.chunkX * 4 + x) * xScale;
    double posX_sel = (j.chunkX * 4 + x) * (xScale / 80.0);
    double posZ = (j.chunkZ * 4 + z) * zScale;
    double posZ_sel = (j.chunkZ * 4 + z) * (zScale / 80.0);

    for (int y = yBegin; y < yEnd; y++) {
        double posY = y * yScale;
        double posY_sel = y * (yScale / 160.0);

        double noise1 = s_noise1->generatorCollection[0].generateNoise(posX, posY, posZ);
        double noise2 = s_noise2->generatorCollection[0].generateNoise(posX, posY, posZ);
        double seletor = (s_noise3->generatorCollection[0].generateNoise(posX_sel, posY_sel, posZ_sel) / 10.0) + 0.5;

        double densidadeBase = 0.0;
        if (seletor < 0.0) {
            densidadeBase = noise1;
        } else if (seletor > 1.0) {
            densidadeBase = noise2;
        } else {
            densidadeBase = noise1 + (noise2 - noise1) * seletor;
        }

        double offsetY = (static_cast<double>(y) - 8.0) * 4.0;
        densidadeBase -= offsetY;

        j.density[x][z][y] = densidadeBase;
    }
}

// ---- Fase 2: interpolação trilinear ----------------------------------------
void stepInterpolate(GenJob& j, int br_x, int br_z, int br_y) {
    // Uma celula vertical por passo: no maximo 128 blocos por chamada.
    {
        double y000 = j.density[br_x + 0][br_z + 0][br_y + 0];
        double y001 = j.density[br_x + 0][br_z + 1][br_y + 0];
        double y100 = j.density[br_x + 1][br_z + 0][br_y + 0];
        double y101 = j.density[br_x + 1][br_z + 1][br_y + 0];

        double y010 = j.density[br_x + 0][br_z + 0][br_y + 1];
        double y011 = j.density[br_x + 0][br_z + 1][br_y + 1];
        double y110 = j.density[br_x + 1][br_z + 0][br_y + 1];
        double y111 = j.density[br_x + 1][br_z + 1][br_y + 1];

        double dY00 = (y010 - y000) * 0.125;
        double dY01 = (y011 - y001) * 0.125;
        double dY10 = (y110 - y100) * 0.125;
        double dY11 = (y111 - y101) * 0.125;

        double vY00 = y000;
        double vY01 = y001;
        double vY10 = y100;
        double vY11 = y101;

        for (int y = 0; y < 8; y++) {
            double dX0 = (vY10 - vY00) * 0.25;
            double dX1 = (vY11 - vY01) * 0.25;

            double vX0 = vY00;
            double vX1 = vY01;

            for (int x = 0; x < 4; x++) {
                double dZ = (vX1 - vX0) * 0.25;
                double densidade = vX0;

                for (int z = 0; z < 4; z++) {
                    int absX = br_x * 4 + x;
                    int absY = br_y * 8 + y;
                    int absZ = br_z * 4 + z;

                    if (densidade * 100.0 > 0.0) {
                        j.blocks[absX][absY][absZ] = STONE;
                    } else if (absY <= 63) {
                        j.blocks[absX][absY][absZ] = WATER;
                    } else {
                        j.blocks[absX][absY][absZ] = AIR;
                    }

                    densidade += dZ;
                }
                vX0 += dX0;
                vX1 += dX1;
            }
            vY00 += dY00;
            vY01 += dY01;
            vY10 += dY10;
            vY11 += dY11;
        }
}}

// ---- Fase 3: caverna --------------------------------------------------------
// Retorna false se este chunk não tem caverna.
bool caveSetup(GenJob& j) {
    uint64_t chunkSeed = (s_seed * (j.chunkX * 31237LL + j.chunkZ * 43211LL)) ^ 0xDEADBEEF;
    j.caveRand.setSeed(chunkSeed);

    if (j.caveRand.nextInt(100) > 75) return false;

    j.caveX = 0.0;
    j.caveY = static_cast<double>(40 + j.caveRand.nextInt(20));
    j.caveZ = static_cast<double>(j.caveRand.nextInt(16));

    j.caveLength = 35 + j.caveRand.nextInt(20);
    j.caveRadiusBase = 1.5 + (j.caveRand.nextDouble() * 1.5);

    j.caveYaw = j.caveRand.nextDouble() * M_PI * 2.0;
    j.cavePitch = (j.caveRand.nextDouble() - 0.5) * 0.2;
    return true;
}

void caveIteration(GenJob& j, int i) {
    double& cx = j.caveX;
    double& cy = j.caveY;
    double& cz = j.caveZ;

    cx += cos(j.caveYaw) * cos(j.cavePitch);
    cy += sin(j.cavePitch);
    cz += sin(j.caveYaw) * cos(j.cavePitch);

    j.caveYaw += (j.caveRand.nextDouble() - 0.5) * 0.5;
    j.cavePitch = (j.cavePitch * 0.75) + (j.caveRand.nextDouble() - 0.5) * 0.2;

    double raioAtual = j.caveRadiusBase * (0.8 + sin(i * 0.5) * 0.2);

    int minX = std::max(0, (int)(cx - raioAtual));
    int maxX = std::min(15, (int)(cx + raioAtual));
    int minY = std::max(1, (int)(cy - raioAtual));
    int maxY = std::min(127, (int)(cy + raioAtual));
    int minZ = std::max(0, (int)(cz - raioAtual));
    int maxZ = std::min(15, (int)(cz + raioAtual));

    for (int x = minX; x <= maxX; x++) {
        for (int y = minY; y <= maxY; y++) {
            for (int z = minZ; z <= maxZ; z++) {
                double dx = x - cx;
                double dy = y - cy;
                double dz = z - cz;

                if ((dx * dx + dy * dy + dz * dz) < (raioAtual * raioAtual)) {
                    if (j.blocks[x][y][z] == STONE || j.blocks[x][y][z] == DIRT) {
                        j.blocks[x][y][z] = AIR;
                    }
                }
            }
        }
    }
}

// ---- Fase 4: grama / terra / areia -----------------------------------------
void biomeColumns(uint8_t Chunk[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE], int x, int zBegin, int zEnd) {
        for (int z = zBegin; z < zEnd; z++) {

            int quantidadeTerra = -1;

            for (int y = 127; y >= 0; y--) {
                uint8_t blocoAtual = Chunk[x][y][z];

                if (blocoAtual == AIR || blocoAtual == WATER) {
                    quantidadeTerra = -1;
                }
                else if (blocoAtual == STONE) {
                    if (quantidadeTerra == -1) {
                        bool expostoAOSuporteReal = (y == 127 || Chunk[x][y + 1][z] == AIR || Chunk[x][y + 1][z] == WATER);

                        if (expostoAOSuporteReal) {
                            if (y >= 64) {
                                Chunk[x][y][z] = GRASS;
                                quantidadeTerra = 3;
                            } else {
                                Chunk[x][y][z] = SAND;
                                quantidadeTerra = 3;
                            }
                        }
                    }
                    else if (quantidadeTerra > 0) {
                        quantidadeTerra--;
                        Chunk[x][y][z] = DIRT;
                    }
                }
            }
        }
}

// ---- Fase 5: árvore ---------------------------------------------------------
void placeTree(GenJob& j) {
    JavaRandom rand(0);
    if (j.chunkX == 0 && j.chunkZ == 0 && s_legacyRand) {
        rand = *s_legacyRand;
    } else {
        rand.setSeed(s_seed ^ static_cast<uint64_t>(j.chunkX * 341873128712LL + j.chunkZ * 132897987541LL));
    }

    int xArvore = 2 + rand.nextInt(12);
    int zArvore = 2 + rand.nextInt(12);
    int yArvore = -1;

    for (int y = 127; y >= 0; y--) {
        if (j.blocks[xArvore][y][zArvore] == GRASS) {
            yArvore = y + 1;
            break;
        }
    }

    if (yArvore != -1) {
        growTree(j.blocks, xArvore, zArvore, yArvore);
    }
}

} // namespace

void chunkGenInit(uint64_t seed) {
    delete s_noise1; delete s_noise2; delete s_noise3; delete s_legacyRand;

    s_seed = seed;
    JavaRandom rand(seed);
    s_noise1 = new NoiseGeneratorOctaves(rand, 16);
    s_noise2 = new NoiseGeneratorOctaves(rand, 16);
    s_noise3 = new NoiseGeneratorOctaves(rand, 8);
    s_legacyRand = new JavaRandom(rand);
    s_job.phase = PHASE_IDLE;
}

void chunkGenBegin(int chunkX, int chunkZ, uint8_t blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE]) {
    s_job.phase = PHASE_DENSITY;
    s_job.chunkX = chunkX;
    s_job.chunkZ = chunkZ;
    s_job.blocks = blocks;
    s_job.index = 0;
}

bool chunkGenStep() {
    GenJob& j = s_job;

    switch (j.phase) {
        case PHASE_DENSITY: {
            const int column = j.index / 5;
            const int slice = j.index % 5;
            const int yBegin = slice * 4;
            const int yEnd = (yBegin + 4 > 17) ? 17 : yBegin + 4;
            stepDensityColumn(j, column / 5, column % 5, yBegin, yEnd);
            if (++j.index >= 125) { j.phase = PHASE_INTERP; j.index = 0; }
            return false;
        }

        case PHASE_INTERP: {
            const int cell = j.index / 16;
            const int yCell = j.index % 16;
            stepInterpolate(j, cell / 4, cell % 4, yCell);
            if (++j.index >= 256) { j.phase = PHASE_CAVE_SETUP; j.index = 0; }
            return false;
        }

        case PHASE_CAVE_SETUP:
            if (caveSetup(j)) { j.phase = PHASE_CAVE; j.index = 0; }
            else              { j.phase = PHASE_BIOME; j.index = 0; }
            return false;

        case PHASE_CAVE: {
            int end = std::min(j.index + CAVE_ITERS_PER_STEP, j.caveLength);
            for (; j.index < end; j.index++) caveIteration(j, j.index);
            if (j.index >= j.caveLength) { j.phase = PHASE_BIOME; j.index = 0; }
            return false;
        }

        case PHASE_BIOME: {
            const int x = j.index / 4;
            const int zBegin = (j.index % 4) * 4;
            biomeColumns(j.blocks, x, zBegin, zBegin + 4);
            if (++j.index >= 64) { j.phase = PHASE_TREE; j.index = 0; }
            return false;
        }

        case PHASE_TREE:
            placeTree(j);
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
