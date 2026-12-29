#include "biome.h"
#include "noise.h"
#include <string.h>

namespace {

NoiseTable s_temperature[4], s_humidity[4], s_detail[2];
int64_t s_temperatureStep[4], s_humidityStep[4], s_detailStep[2];

void initSteps(int64_t* steps, int n, double scale, double lacunarity) {
    scale /= 1.5;
    double freq = 1.0;
    for (int i = 0; i < n; i++, freq *= lacunarity) steps[i] = (int64_t)(scale * freq * 4294967296.0);
}

void initTables(NoiseTable* t, int n, uint64_t seed) {
    JavaRandom rand(seed);
    for (int i = 0; i < n; i++) t[i].init(rand);
}

// Cache 8x8 (potência de 2: evita % 6 em software no ARM9; ~35 KB no total).
const int CACHE_CHUNKS = 64;
struct CachedChunk {
    int cx, cz;
    bool used;
    uint8_t valid[32];
    uint8_t t[256], h[256];
};
CachedChunk s_cache[CACHE_CHUNKS];

CachedChunk& cacheFor(int cx, int cz) {
    CachedChunk& c = s_cache[((cz & 7) << 3) | (cx & 7)];
    if (!c.used || c.cx != cx || c.cz != cz) {
        c.used = true;
        c.cx = cx;
        c.cz = cz;
        memset(c.valid, 0, sizeof(c.valid));
    }
    return c;
}

void climateBytes(int x, int z, int& t, int& h) {
    CachedChunk& c = cacheFor(x >> 4, z >> 4);
    const int i = ((x & 15) << 4) | (z & 15);
    if (!(c.valid[i >> 3] & (1 << (i & 7)))) {
        int32_t t16, h16;
        biomeClimateQ16(x, z, t16, h16);
        c.t[i] = (uint8_t)((t16 * 255) >> 16);
        c.h[i] = (uint8_t)((h16 * 255) >> 16);
        c.valid[i >> 3] |= (uint8_t)(1 << (i & 7));
    }
    t = c.t[i];
    h = c.h[i];
}

inline int32_t clampQ16(int32_t v) { return v < 0 ? 0 : (v > 65536 ? 65536 : v); }
// Divisão inteira exata por 255 para 0 <= x <= 65025 (sem __aeabi_idiv).
inline int div255(int x) { return (x + 1 + (x >> 8)) >> 8; }

struct Rgb { int r, g, b; };

// Triângulo do colormap: frio, quente e seco, quente e úmido.
uint16_t colormap(int x, int z, Rgb cold, Rgb dry, Rgb wet) {
    int t, h;
    climateBytes(x, z, t, h);
    h = div255(h * t);
    const int wc = 255 - t, wd = t - h;
    const int r = div255(cold.r * wc + dry.r * wd + wet.r * h);
    const int g = div255(cold.g * wc + dry.g * wd + wet.g * h);
    const int b = div255(cold.b * wc + dry.b * wd + wet.b * h);
    return (uint16_t)((r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10));
}

} // namespace

void biomeInit(uint64_t seed) {
    noiseInit();
    initTables(s_temperature, 4, seed * 9871ULL);
    initTables(s_humidity, 4, seed * 39811ULL);
    initTables(s_detail, 2, seed * 543321ULL);
    // As escalas são as constantes float da Beta promovidas para double.
    initSteps(s_temperatureStep, 4, 0.02500000037252903, 0.25);
    initSteps(s_humidityStep, 4, 0.05000000074505806, 0.3333333333333333);
    initSteps(s_detailStep, 2, 0.25, 0.5882352941176471);
    for (int i = 0; i < CACHE_CHUNKS; i++) s_cache[i].used = false;
}

void biomeClimateQ16(int x, int z, int32_t& temp16, int32_t& hum16) {
    const int32_t detailQ24 = simplexOctavesQ24(s_detail, 2, x, z, s_detailStep);
    const int32_t tQ24 = simplexOctavesQ24(s_temperature, 4, x, z, s_temperatureStep);
    const int32_t hQ24 = simplexOctavesQ24(s_humidity, 4, x, z, s_humidityStep);

    // detail = detail * 1.1 + 0.5 (1.1 em Q16 = 72090)
    const int32_t detail16 = (int32_t)(((int64_t)detailQ24 * 72090) >> 24) + 32768;
    // temp = (t * 0.15 + 0.7) * 0.99 + detail * 0.01  (0.1485 = 9732, 0.693 = 45416, 0.01 = 655)
    int32_t temp = (int32_t)(((int64_t)tQ24 * 9732) >> 24) + 45416 + ((detail16 * 655) >> 16);
    // hum  = (h * 0.15 + 0.5) * 0.998 + detail * 0.002 (0.1497 = 9811, 0.499 = 32702, 0.002 = 131)
    int32_t hum  = (int32_t)(((int64_t)hQ24 * 9811) >> 24) + 32702 + ((detail16 * 131) >> 16);

    const int32_t inv = 65536 - temp;
    temp = 65536 - (int32_t)(((int64_t)inv * inv) >> 16);
    temp16 = clampQ16(temp);
    hum16  = clampQ16(hum);
}

void biomeClimateCachedQ16(int x, int z, int32_t& temp16, int32_t& hum16) {
    CachedChunk& c = cacheFor(x >> 4, z >> 4);
    const int i = ((x & 15) << 4) | (z & 15);
    if (!(c.valid[i >> 3] & (1 << (i & 7)))) {
        biomeClimateQ16(x, z, temp16, hum16);
        c.t[i] = (uint8_t)((temp16 * 255) >> 16);
        c.h[i] = (uint8_t)((hum16 * 255) >> 16);
        c.valid[i >> 3] |= (uint8_t)(1 << (i & 7));
        return;
    }
    temp16 = (int32_t)c.t[i] * 257;
    hum16  = (int32_t)c.h[i] * 257;
}

Climate biomeClimate(int x, int z) {
    int32_t t16, h16;
    biomeClimateQ16(x, z, t16, h16);
    Climate c = { (double)t16 * (1.0 / 65536.0), (double)h16 * (1.0 / 65536.0) };
    return c;
}

Biome biomeFromClimateQ16(int32_t temp16, int32_t hum16) {
    // Equivalente exato à tabela 64x64 da Beta (ti = 0..63, ht = hi * ti em 0..3969).
    const int ti = (temp16 * 63) >> 16;
    const int hi = (hum16 * 63) >> 16;
    const int ht = hi * ti;
    if (ti < 7) return BIOME_TUNDRA;
    if (ht < 794) {
        if (ti < 32) return BIOME_TUNDRA;
        return ti < 60 ? BIOME_SAVANNA : BIOME_DESERT;
    }
    if (ht > 1984 && ti < 45) return BIOME_SWAMPLAND;
    if (ti < 32) return BIOME_TAIGA;
    if (ti < 62) return ht < 1390 ? BIOME_SHRUBLAND : BIOME_FOREST;
    if (ht < 1787) return BIOME_PLAINS;
    return ht < 3573 ? BIOME_SEASONAL_FOREST : BIOME_RAINFOREST;
}

Biome biomeFromClimate(const Climate& c) {
    return biomeFromClimateQ16((int32_t)(c.temperature * 65536.0), (int32_t)(c.humidity * 65536.0));
}

void biomeRememberQ16(int x, int z, int32_t temp16, int32_t hum16) {
    CachedChunk& e = cacheFor(x >> 4, z >> 4);
    const int i = ((x & 15) << 4) | (z & 15);
    e.t[i] = (uint8_t)((temp16 * 255) >> 16);
    e.h[i] = (uint8_t)((hum16 * 255) >> 16);
    e.valid[i >> 3] |= (uint8_t)(1 << (i & 7));
}

void biomeRemember(int x, int z, const Climate& c) {
    CachedChunk& e = cacheFor(x >> 4, z >> 4);
    const int i = ((x & 15) << 4) | (z & 15);
    e.t[i] = (uint8_t)(c.temperature * 255.0);
    e.h[i] = (uint8_t)(c.humidity * 255.0);
    e.valid[i >> 3] |= (uint8_t)(1 << (i & 7));
}

// Cantos: frio (#80B497), quente e seco (#BFB755), quente e úmido (#47CD33).
uint16_t biomeGrassColor(int x, int z) {
    return colormap(x, z, {128, 180, 151}, {191, 183, 85}, {71, 205, 51});
}

// Cantos: frio (#60A17B), quente e seco (#AEA42A), quente e úmido (#1ABF00).
uint16_t biomeFoliageColor(int x, int z) {
    return colormap(x, z, {96, 161, 123}, {174, 164, 42}, {26, 191, 0});
}

const char* biomeName(int x, int z) {
    static const char* names[] = { "Rainforest", "Swampland", "Seasonal Forest", "Forest", "Savanna",
                                   "Shrubland", "Taiga", "Desert", "Plains", "Tundra" };
    int t, h;
    climateBytes(x, z, t, h);
    return names[biomeFromClimateQ16(t * 257, h * 257)];
}