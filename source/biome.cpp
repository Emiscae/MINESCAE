#include "biome.h"

// Temperatura e umidade vêm de um "value noise" em inteiros (o DS não tem FPU).
// A cor é interpolada no triângulo do colormap do Minecraft, então muda
// gradualmente de um bioma para outro.
namespace {

const int CELL_BITS = 6;   // biomas variam a cada ~64 blocos (diminua para mudar mais rápido)
uint32_t s_seed = 0;

int lattice(int x, int z, uint32_t salt) {
    uint32_t h = s_seed ^ salt ^ ((uint32_t)x * 374761393u) ^ ((uint32_t)z * 668265263u);
    h = (h ^ (h >> 13)) * 1274126177u;
    return (h ^ (h >> 16)) & 255;
}

// 0..255
int noise(int x, int z, uint32_t salt) {
    const int size = 1 << CELL_BITS;
    int cx = x >> CELL_BITS, cz = z >> CELL_BITS;
    int fx = (x & (size - 1)) * 256 / size;
    int fz = (z & (size - 1)) * 256 / size;
    fx = fx * fx * (768 - 2 * fx) >> 16;   // smoothstep
    fz = fz * fz * (768 - 2 * fz) >> 16;

    int a = lattice(cx, cz, salt)     * (256 - fx) + lattice(cx + 1, cz, salt)     * fx;
    int b = lattice(cx, cz + 1, salt) * (256 - fx) + lattice(cx + 1, cz + 1, salt) * fx;
    int v = (a * (256 - fz) + b * fz) >> 16;

    v = 128 + (v - 128) * 3 / 2;           // aumenta o contraste entre biomas
    return v < 0 ? 0 : (v > 255 ? 255 : v);
}

struct Rgb { int r, g, b; };

uint16_t colormap(int x, int z, Rgb cold, Rgb dry, Rgb wet) {
    int t = noise(x, z, 0x1234abcdu);
    int h = noise(x, z, 0x9e3779b9u) * t / 255;   // umidade limitada pela temperatura
    int wc = 255 - t, wd = t - h;

    int r = (cold.r * wc + dry.r * wd + wet.r * h) / 255;
    int g = (cold.g * wc + dry.g * wd + wet.g * h) / 255;
    int b = (cold.b * wc + dry.b * wd + wet.b * h) / 255;
    return (uint16_t)((r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10));
}

} // namespace

void biomeInit(uint64_t seed) { s_seed = (uint32_t)(seed ^ (seed >> 32)); }

// Cantos: frio (#80B497), quente e seco (#BFB755), quente e úmido (#47CD33).
uint16_t biomeGrassColor(int x, int z) {
    return colormap(x, z, {128, 180, 151}, {191, 183, 85}, {71, 205, 51});
}

// Cantos: frio (#60A17B), quente e seco (#AEA42A), quente e úmido (#1ABF00).
uint16_t biomeFoliageColor(int x, int z) {
    return colormap(x, z, {96, 161, 123}, {174, 164, 42}, {26, 191, 0});
}
