#include "noise.h"
#include <string.h>

void NoiseTable::init(JavaRandom& rand) {
    xo = (int64_t)(rand.nextDouble() * 256.0 * 4294967296.0);
    yo = (int64_t)(rand.nextDouble() * 256.0 * 4294967296.0);
    zo = (int64_t)(rand.nextDouble() * 256.0 * 4294967296.0);
    for (int i = 0; i < 256; i++) perm[i] = (uint8_t)i;
    for (int i = 0; i < 256; i++) {
        const int j = rand.nextInt(256 - i) + i;
        const uint8_t t = perm[i];
        perm[i] = perm[j];
        perm[j] = t;
        perm[i + 256] = perm[i];
    }
}

namespace {

// LUT da curva 6t^5 - 15t^4 + 10t^3 em Q24 (257 entradas = 1028 bytes).
int32_t s_fadeLut[257];
uint8_t s_mod12[256];
bool s_lutReady = false;

struct Axis { int32_t cell; int32_t frac; int32_t fade; };

inline int32_t mulQ24(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 24); }
inline int32_t lerpQ24(int32_t t, int32_t a, int32_t b) { return a + mulQ24(t, b - a); }

inline Axis makeAxis(int64_t v) {          // v em Q32
    Axis a;
    a.cell = (int32_t)((v >> 32) & 255);
    const uint32_t t = (uint32_t)v >> 8;   // sempre em [0, 0xFFFFFF]
    a.frac = (int32_t)t;
    const uint32_t idx = t >> 16;          // 0..255
    const uint32_t rem = (t & 0xFFFFu) >> 1; // 0..32767
    const uint32_t f0 = (uint32_t)s_fadeLut[idx];
    const uint32_t df = (uint32_t)s_fadeLut[idx + 1] - f0; // max ~122880; df * rem < 2^32
    a.fade = (int32_t)(f0 + ((df * rem) >> 15));
    return a;
}

inline int32_t grad3(int hash, int32_t x, int32_t y, int32_t z) {
    const int h = hash & 15;
    const int32_t u = h < 8 ? x : y;
    const int32_t v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
    return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
}

inline int32_t grad2(int hash, int32_t x, int32_t z) {
    const int h = hash & 15;
    const int32_t u = (h & 8) ? 0 : x;
    const int32_t v = h < 4 ? 0 : (h != 12 && h != 14 ? z : x);
    return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
}

} // namespace

void noiseInit() {
    if (s_lutReady) return;
    for (int i = 0; i <= 256; i++) {
        const double t = (double)i * (1.0 / 256.0);
        const double f = t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
        s_fadeLut[i] = (int32_t)(f * (double)NOISE_ONE + 0.5);
    }
    s_fadeLut[0] = 0;
    s_fadeLut[256] = NOISE_ONE;
    for (int i = 0; i < 256; i++) s_mod12[i] = (uint8_t)(i % 12);
    s_lutReady = true;
}

void perlinOctaves3D(const NoiseTable* gen, int octaves, int64_t* out,
                     double x, double y, double z, int sx, int sy, int sz,
                     double xScale, double yScale, double zScale, int firstOctave) {
    if (!s_lutReady) noiseInit();
    memset(out, 0, (size_t)(sx * sy * sz) * sizeof(int64_t));

    // Único bloco em double da função: o loop de oitavas usa só shift inteiro.
    const double d0 = 4294967296.0 / (1 << firstOctave);
    const int64_t dx0 = (int64_t)(xScale * d0);
    const int64_t dy0 = (int64_t)(yScale * d0);
    const int64_t dz0 = (int64_t)(zScale * d0);
    const int64_t vx0 = (int64_t)(x * xScale * d0);
    const int64_t vy0 = (int64_t)(y * yScale * d0);
    const int64_t vz0 = (int64_t)(z * zScale * d0);

    for (int o = firstOctave; o < octaves; o++) {
        const int sh = o - firstOctave;
        const NoiseTable& n = gen[o];
        const uint8_t* p = n.perm;
        Axis ax[16], ay[17], az[16];

        const int64_t dx = dx0 >> sh, dy = dy0 >> sh, dz = dz0 >> sh;
        int64_t v = (vx0 >> sh) + n.xo;
        for (int i = 0; i < sx; i++, v += dx) ax[i] = makeAxis(v);
        v = (vy0 >> sh) + n.yo;
        for (int i = 0; i < sy; i++, v += dy) ay[i] = makeAxis(v);
        v = (vz0 >> sh) + n.zo;
        for (int i = 0; i < sz; i++, v += dz) az[i] = makeAxis(v);

        int index = 0;
        for (int i = 0; i < sx; i++) {
            const int32_t fx = ax[i].frac;
            const int32_t fx1 = fx - NOISE_ONE;
            const int32_t u = ax[i].fade;
            const int pX0 = p[ax[i].cell];
            const int pX1 = p[ax[i].cell + 1];

            for (int k = 0; k < sz; k++) {
                const int32_t fz = az[k].frac;
                const int32_t fz1 = fz - NOISE_ONE;
                const int32_t w = az[k].fade;
                const int Z = az[k].cell;

                int cell = -1;
                int32_t ac = 0, bdDiff = 0;
                for (int j = 0; j < sy; j++) {
                    const int Y = ay[j].cell;
                    if (j == 0 || Y != cell) {
                        cell = Y;
                        const int32_t fy = ay[j].frac;   // "congelado" até mudar de célula
                        const int32_t fy1 = fy - NOISE_ONE;
                        const int A = pX0 + Y, AA = p[A] + Z, AB = p[A + 1] + Z;
                        const int B = pX1 + Y, BA = p[B] + Z, BB = p[B + 1] + Z;

                        const int32_t a = lerpQ24(u, grad3(p[AA], fx, fy, fz),
                                                     grad3(p[BA], fx1, fy, fz));
                        const int32_t b = lerpQ24(u, grad3(p[AB], fx, fy1, fz),
                                                     grad3(p[BB], fx1, fy1, fz));
                        const int32_t c = lerpQ24(u, grad3(p[AA + 1], fx, fy, fz1),
                                                     grad3(p[BA + 1], fx1, fy, fz1));
                        const int32_t e = lerpQ24(u, grad3(p[AB + 1], fx, fy1, fz1),
                                                     grad3(p[BB + 1], fx1, fy1, fz1));
                        // Interpolação em z movida para cá: só roda quando a célula Y muda.
                        ac = lerpQ24(w, a, c);
                        bdDiff = lerpQ24(w, b, e) - ac;
                    }
                    const int32_t value = ac + mulQ24(ay[j].fade, bdDiff);
                    out[index++] += (int64_t)value << o;
                }
            }
        }
    }
}

void perlinOctaves2D(const NoiseTable* gen, int octaves, int64_t* out,
                     double x, double z, int sx, int sz, double xScale, double zScale) {
    if (!s_lutReady) noiseInit();
    memset(out, 0, (size_t)(sx * sz) * sizeof(int64_t));

    const double d0 = 4294967296.0;
    const int64_t dx0 = (int64_t)(xScale * d0);
    const int64_t dz0 = (int64_t)(zScale * d0);
    const int64_t vx0 = (int64_t)(x * xScale * d0);
    const int64_t vz0 = (int64_t)(z * zScale * d0);

    for (int o = 0; o < octaves; o++) {
        const NoiseTable& n = gen[o];
        const uint8_t* p = n.perm;
        Axis az[16];

        const int64_t dx = dx0 >> o, dz = dz0 >> o;
        int64_t vx = (vx0 >> o) + n.xo;
        int64_t vz = (vz0 >> o) + n.zo;
        for (int i = 0; i < sz; i++, vz += dz) az[i] = makeAxis(vz);

        int index = 0;
        for (int i = 0; i < sx; i++) {
            const Axis ax = makeAxis(vx);
            vx += dx;
            const int32_t fx = ax.frac;
            const int32_t fx1 = fx - NOISE_ONE;
            const int32_t u = ax.fade;
            const int A = p[p[ax.cell]], B = p[p[ax.cell + 1]];

            for (int k = 0; k < sz; k++) {
                const int AA = A + az[k].cell, BA = B + az[k].cell;
                const int32_t fz = az[k].frac;
                const int32_t fz1 = fz - NOISE_ONE;
                const int32_t near = lerpQ24(u, grad2(p[AA], fx, fz),
                                                grad3(p[BA], fx1, 0, fz));
                const int32_t far = lerpQ24(u, grad3(p[AA + 1], fx, 0, fz1),
                                               grad3(p[BA + 1], fx1, 0, fz1));
                out[index++] += (int64_t)lerpQ24(az[k].fade, near, far) << o;
            }
        }
    }
}

int32_t simplexOctavesQ24(const NoiseTable* gen, int octaves, int x, int z, const int64_t* steps) {
    if (!s_lutReady) noiseInit();
    static const int8_t grad[12][2] = {
        {1,1}, {-1,1}, {1,-1}, {-1,-1}, {1,0}, {-1,0}, {1,0}, {-1,0}, {0,1}, {0,-1}, {0,1}, {0,-1}
    };
    const int64_t F2 = 6140887;   // (sqrt(3) - 1) / 2 em Q24
    const int64_t G2 = 3545443;   // (3 - sqrt(3)) / 6 em Q24
    const int32_t ONE = NOISE_ONE;

    int32_t sum = 0;
    for (int o = 0; o < octaves; o++) {
        const NoiseTable& n = gen[o];
        const int64_t px = (x * steps[o] + n.xo) >> 8;
        const int64_t pz = (z * steps[o] + n.yo) >> 8;
        const int64_t s = ((px + pz) * F2) >> 24;
        const int64_t i = (px + s) >> 24, j = (pz + s) >> 24;
        const int64_t t = (i + j) * G2;

        // A partir daqui os deltas cabem com folga em int32_t (permite smull em 1 instrução).
        const int32_t x0 = (int32_t)(px - (i * (int64_t)ONE - t));
        const int32_t y0 = (int32_t)(pz - (j * (int64_t)ONE - t));
        const int i1 = x0 > y0 ? 1 : 0, j1 = 1 - i1;
        const int32_t cx[3] = { x0, x0 - i1 * ONE + (int32_t)G2, x0 - ONE + 2 * (int32_t)G2 };
        const int32_t cy[3] = { y0, y0 - j1 * ONE + (int32_t)G2, y0 - ONE + 2 * (int32_t)G2 };

        const int ii = (int)(i & 255), jj = (int)(j & 255);
        const uint8_t* p = n.perm;
        const int g[3] = {
            s_mod12[p[ii + p[jj]]],
            s_mod12[p[ii + i1 + p[jj + j1]]],
            s_mod12[p[ii + 1 + p[jj + 1]]]
        };

        int32_t value = 0;
        for (int c = 0; c < 3; c++) {
            int32_t a = (ONE >> 1) - mulQ24(cx[c], cx[c]) - mulQ24(cy[c], cy[c]);
            if (a <= 0) continue;
            a = mulQ24(a, a);
            a = mulQ24(a, a);
            value += mulQ24(a, grad[g[c]][0] * cx[c] + grad[g[c]][1] * cy[c]);
        }
        sum += value << o;           // persistência 0.5: cada oitava vale o dobro da anterior
    }
    // 70.0 * 0.55 = 38.5 = 77 / 2 (exato, sem ponto flutuante).
    return (int32_t)(((int64_t)sum * 77) >> 1);
}

double simplexOctaves(const NoiseTable* gen, int octaves, int x, int z, const int64_t* steps) {
    return (double)simplexOctavesQ24(gen, octaves, x, z, steps) * (1.0 / (double)NOISE_ONE);
}