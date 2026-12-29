#pragma once
#include <stdint.h>

// Funções mais usadas vão para a ITCM (memória rápida de instruções do ARM9).
#ifdef ARM9
#define HOT_CODE __attribute__((section(".itcm"), long_call))
#else
#define HOT_CODE
#endif

// java.util.Random, bit a bit.
class JavaRandom {
public:
    explicit JavaRandom(uint64_t s = 0) { setSeed(s); }
    void setSeed(uint64_t s) { seed = (s ^ 0x5DEECE66DULL) & kMask; }
    int32_t next(int bits) {
        seed = (seed * 0x5DEECE66DULL + 0xBULL) & kMask;
        return (int32_t)(uint32_t)(seed >> (48 - bits));
    }
    int nextInt(int bound) {
        if ((bound & -bound) == bound) return (int)((bound * (int64_t)next(31)) >> 31);
        uint32_t bits, val;
        do { bits = (uint32_t)next(31); val = bits % (uint32_t)bound; }
        while (bits - val + (uint32_t)(bound - 1) > 0x7fffffffu);
        return (int)val;
    }
    int64_t nextLong() {
        const uint64_t hi = (uint64_t)(int64_t)next(32) << 32;
        return (int64_t)(hi + (uint64_t)(int64_t)next(32));
    }
    float nextFloat() { return next(24) * (1.0f / 16777216.0f); }
    // Avança o gerador n passos de uma vez (custo log n).
    void skip(uint32_t n) {
        uint64_t mul = 0x5DEECE66DULL, add = 0xB, totalMul = 1, totalAdd = 0;
        for (; n; n >>= 1) {
            if (n & 1) { totalMul *= mul; totalAdd = totalAdd * mul + add; }
            add *= mul + 1;
            mul *= mul;
        }
        seed = (seed * totalMul + totalAdd) & kMask;
    }
    double nextDouble() {
        const int64_t hi = (int64_t)next(26) << 27;
        return (hi + next(27)) * (1.0 / 9007199254740992.0);
    }
    // Avança exatamente 2 passos como nextDouble(), retornando [0, NOISE_ONE) sem ponto flutuante.
    int32_t nextQ24() {
        const int32_t hi = next(24);
        next(27);
        return hi;
    }

private:
    static const uint64_t kMask = (1ULL << 48) - 1;
    uint64_t seed;
};

// Tabela de permutação + deslocamento, comum ao Perlin e ao Simplex.
struct NoiseTable {
    int64_t xo, yo, zo;        // Q32
    uint8_t perm[512];
    void init(JavaRandom& rand);
};

// Todos os ruídos saem em ponto fixo Q24 (o DS não tem FPU).
#define NOISE_ONE (1 << 24)

// Inicializa as LUTs internas (fade e mod 12). Chamada por chunkGenInit(),
// mas também protegida internamente se algum ruído for chamado antes.
void noiseInit();

// Ruído Perlin em oitavas como na Beta: a oitava i tem frequência 2^-i e amplitude 2^i.
// Preenche out[sx * sz * sy] na ordem x, z, y. Inclui a peculiaridade da Beta de reaproveitar
// os gradientes enquanto y continua na mesma célula (sy <= 17, sx e sz <= 16).
HOT_CODE void perlinOctaves3D(const NoiseTable* gen, int octaves, int64_t* out,
                     double x, double y, double z, int sx, int sy, int sz,
                     double xScale, double yScale, double zScale, int firstOctave = 0);

// Variante 2D (ignora y), ordem x, z.
HOT_CODE void perlinOctaves2D(const NoiseTable* gen, int octaves, int64_t* out,
                     double x, double z, int sx, int sz, double xScale, double zScale);

// Soma das oitavas simplex em um ponto (usada no clima). steps = passo por bloco em Q32.
HOT_CODE int32_t simplexOctavesQ24(const NoiseTable* gen, int octaves, int x, int z, const int64_t* steps);
double simplexOctaves(const NoiseTable* gen, int octaves, int x, int z, const int64_t* steps);