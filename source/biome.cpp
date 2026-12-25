#include "biome.h"
#include "noise.h"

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

// Cache por coluna: cobre com folga a janela de chunks carregados.
const int CACHE_CHUNKS = 36;
struct CachedChunk {
    int cx, cz;
    bool used;
    uint8_t valid[32];
    uint8_t t[256], h[256];
};
CachedChunk s_cache[CACHE_CHUNKS];

CachedChunk& cacheFor(int cx, int cz) {
    int sx = cx % 6; if (sx < 0) sx += 6;
    int sz = cz % 6; if (sz < 0) sz += 6;
    CachedChunk& c = s_cache[sz * 6 + sx];
    if (!c.used || c.cx != cx || c.cz != cz) {
        c.used = true;
        c.cx = cx;
        c.cz = cz;
        for (int i = 0; i < 32; i++) c.valid[i] = 0;
    }
    return c;
}

void climateBytes(int x, int z, int& t, int& h) {
    CachedChunk& c = cacheFor(x >> 4, z >> 4);
    const int i = (x & 15) * 16 + (z & 15);
    if (!(c.valid[i >> 3] & (1 << (i & 7)))) biomeRemember(x, z, biomeClimate(x, z));
    t = c.t[i];
    h = c.h[i];
}

struct Rgb { int r, g, b; };

// Triângulo do colormap: frio, quente e seco, quente e úmido.
uint16_t colormap(int x, int z, Rgb cold, Rgb dry, Rgb wet) {
    int t, h;
    climateBytes(x, z, t, h);
    h = h * t / 255;
    const int wc = 255 - t, wd = t - h;
    const int r = (cold.r * wc + dry.r * wd + wet.r * h) / 255;
    const int g = (cold.g * wc + dry.g * wd + wet.g * h) / 255;
    const int b = (cold.b * wc + dry.b * wd + wet.b * h) / 255;
    return (uint16_t)((r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10));
}

inline double clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

} // namespace

void biomeInit(uint64_t seed) {
    initTables(s_temperature, 4, seed * 9871ULL);
    initTables(s_humidity, 4, seed * 39811ULL);
    initTables(s_detail, 2, seed * 543321ULL);
    // As escalas são as constantes float da Beta promovidas para double.
    initSteps(s_temperatureStep, 4, 0.02500000037252903, 0.25);
    initSteps(s_humidityStep, 4, 0.05000000074505806, 0.3333333333333333);
    initSteps(s_detailStep, 2, 0.25, 0.5882352941176471);
    for (int i = 0; i < CACHE_CHUNKS; i++) s_cache[i].used = false;
}

Climate biomeClimate(int x, int z) {
    const double detail = simplexOctaves(s_detail, 2, x, z, s_detailStep) * 1.1 + 0.5;
    const double t = simplexOctaves(s_temperature, 4, x, z, s_temperatureStep);
    const double h = simplexOctaves(s_humidity, 4, x, z, s_humidityStep);

    double temp = (t * 0.15 + 0.7) * 0.99 + detail * 0.01;
    double hum = (h * 0.15 + 0.5) * 0.998 + detail * 0.002;
    temp = 1.0 - (1.0 - temp) * (1.0 - temp);
    Climate c = { clamp01(temp), clamp01(hum) };
    return c;
}

Biome biomeFromClimate(const Climate& c) {
    // A Beta consulta uma tabela 64x64, então os limites são quantizados.
    const float t = (int)(c.temperature * 63.0) / 63.0f;
    const float h = (int)(c.humidity * 63.0) / 63.0f * t;
    if (t < 0.1f) return BIOME_TUNDRA;
    if (h < 0.2f) {
        if (t < 0.5f) return BIOME_TUNDRA;
        return t < 0.95f ? BIOME_SAVANNA : BIOME_DESERT;
    }
    if (h > 0.5f && t < 0.7f) return BIOME_SWAMPLAND;
    if (t < 0.5f) return BIOME_TAIGA;
    if (t < 0.97f) return h < 0.35f ? BIOME_SHRUBLAND : BIOME_FOREST;
    if (h < 0.45f) return BIOME_PLAINS;
    return h < 0.9f ? BIOME_SEASONAL_FOREST : BIOME_RAINFOREST;
}

void biomeRemember(int x, int z, const Climate& c) {
    CachedChunk& e = cacheFor(x >> 4, z >> 4);
    const int i = (x & 15) * 16 + (z & 15);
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
    const Climate c = { (t + 0.5) / 255.0, (h + 0.5) / 255.0 };
    return names[biomeFromClimate(c)];
}
