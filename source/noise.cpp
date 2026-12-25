#include "noise.h"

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

// Uma coordenada já separada em célula, fração e curva de suavização.
struct Axis { int32_t cell; int32_t frac; int32_t fade; };

inline int32_t mulQ24(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 24); }
inline int32_t lerpQ24(int32_t t, int32_t a, int32_t b) { return a + mulQ24(t, b - a); }

inline Axis makeAxis(int64_t v) {          // v em Q32
    Axis a;
    a.cell = (int32_t)((v >> 32) & 255);
    a.frac = (int32_t)((uint32_t)v >> 8);
    const int32_t t = a.frac;
    const int32_t t3 = mulQ24(mulQ24(t, t), t);
    const int32_t inner = mulQ24(t, 6 * t - 15 * NOISE_ONE) + 10 * NOISE_ONE;
    a.fade = mulQ24(t3, inner);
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

void perlinOctaves3D(const NoiseTable* gen, int octaves, int64_t* out,
                     double x, double y, double z, int sx, int sy, int sz,
                     double xScale, double yScale, double zScale, int firstOctave) {
    for (int i = 0; i < sx * sy * sz; i++) out[i] = 0;

    double d = 4294967296.0 / (1 << firstOctave);       // inclui a conversão para Q32
    for (int o = firstOctave; o < octaves; o++, d *= 0.5) {
        const NoiseTable& n = gen[o];
        const uint8_t* p = n.perm;
        Axis ax[16], ay[17], az[16];
        // Um cálculo em double por eixo; o resto é soma de inteiros.
        const double kx = xScale * d, ky = yScale * d, kz = zScale * d;
        const int64_t dx = (int64_t)kx, dy = (int64_t)ky, dz = (int64_t)kz;
        int64_t v = (int64_t)(x * kx) + n.xo;
        for (int i = 0; i < sx; i++, v += dx) ax[i] = makeAxis(v);
        v = (int64_t)(y * ky) + n.yo;
        for (int i = 0; i < sy; i++, v += dy) ay[i] = makeAxis(v);
        v = (int64_t)(z * kz) + n.zo;
        for (int i = 0; i < sz; i++, v += dz) az[i] = makeAxis(v);

        int index = 0;
        for (int i = 0; i < sx; i++) {
            const int32_t fx = ax[i].frac;
            for (int k = 0; k < sz; k++) {
                const int32_t fz = az[k].frac;
                int cell = -1;
                int32_t a = 0, b = 0, c = 0, e = 0;
                for (int j = 0; j < sy; j++) {
                    const int Y = ay[j].cell;
                    if (j == 0 || Y != cell) {
                        cell = Y;
                        const int32_t fy = ay[j].frac;   // fica "congelado" até mudar de célula
                        const int A = p[ax[i].cell] + Y, AA = p[A] + az[k].cell, AB = p[A + 1] + az[k].cell;
                        const int B = p[ax[i].cell + 1] + Y, BA = p[B] + az[k].cell, BB = p[B + 1] + az[k].cell;
                        const int32_t u = ax[i].fade;
                        a = lerpQ24(u, grad3(p[AA], fx, fy, fz),
                                       grad3(p[BA], fx - NOISE_ONE, fy, fz));
                        b = lerpQ24(u, grad3(p[AB], fx, fy - NOISE_ONE, fz),
                                       grad3(p[BB], fx - NOISE_ONE, fy - NOISE_ONE, fz));
                        c = lerpQ24(u, grad3(p[AA + 1], fx, fy, fz - NOISE_ONE),
                                       grad3(p[BA + 1], fx - NOISE_ONE, fy, fz - NOISE_ONE));
                        e = lerpQ24(u, grad3(p[AB + 1], fx, fy - NOISE_ONE, fz - NOISE_ONE),
                                       grad3(p[BB + 1], fx - NOISE_ONE, fy - NOISE_ONE, fz - NOISE_ONE));
                    }
                    const int32_t v = ay[j].fade;
                    const int32_t value = lerpQ24(az[k].fade, lerpQ24(v, a, b), lerpQ24(v, c, e));
                    out[index++] += (int64_t)value * (1 << o);
                }
            }
        }
    }
}

void perlinOctaves2D(const NoiseTable* gen, int octaves, int64_t* out,
                     double x, double z, int sx, int sz, double xScale, double zScale) {
    for (int i = 0; i < sx * sz; i++) out[i] = 0;

    double d = 4294967296.0;
    for (int o = 0; o < octaves; o++, d *= 0.5) {
        const NoiseTable& n = gen[o];
        const uint8_t* p = n.perm;
        Axis az[16];
        const double kx = xScale * d, kz = zScale * d;
        const int64_t dx = (int64_t)kx, dz = (int64_t)kz;
        int64_t vx = (int64_t)(x * kx) + n.xo;
        int64_t vz = (int64_t)(z * kz) + n.zo;
        for (int i = 0; i < sz; i++, vz += dz) az[i] = makeAxis(vz);

        int index = 0;
        for (int i = 0; i < sx; i++) {
            const Axis ax = makeAxis(vx);
            vx += dx;
            const int A = p[p[ax.cell]], B = p[p[ax.cell + 1]];
            for (int k = 0; k < sz; k++) {
                const int AA = A + az[k].cell, BA = B + az[k].cell;
                const int32_t fx = ax.frac, fz = az[k].frac;
                const int32_t near = lerpQ24(ax.fade, grad2(p[AA], fx, fz),
                                                      grad3(p[BA], fx - NOISE_ONE, 0, fz));
                const int32_t far = lerpQ24(ax.fade, grad3(p[AA + 1], fx, 0, fz - NOISE_ONE),
                                                     grad3(p[BA + 1], fx - NOISE_ONE, 0, fz - NOISE_ONE));
                out[index++] += (int64_t)lerpQ24(az[k].fade, near, far) * (1 << o);
            }
        }
    }
}

double simplexOctaves(const NoiseTable* gen, int octaves, int x, int z, const int64_t* steps) {
    static const int8_t grad[12][2] = {
        {1,1}, {-1,1}, {1,-1}, {-1,-1}, {1,0}, {-1,0}, {1,0}, {-1,0}, {0,1}, {0,-1}, {0,1}, {0,-1}
    };
    const int64_t F2 = 6140887;   // (sqrt(3) - 1) / 2 em Q24
    const int64_t G2 = 3545443;   // (3 - sqrt(3)) / 6 em Q24
    const int64_t ONE = NOISE_ONE;

    int64_t sum = 0;
    for (int o = 0; o < octaves; o++) {
        const NoiseTable& n = gen[o];
        const int64_t px = (x * steps[o] + n.xo) >> 8;
        const int64_t pz = (z * steps[o] + n.yo) >> 8;
        const int64_t s = ((px + pz) * F2) >> 24;
        const int64_t i = (px + s) >> 24, j = (pz + s) >> 24;
        const int64_t t = (i + j) * G2;

        const int64_t x0 = px - (i * ONE - t), y0 = pz - (j * ONE - t);
        const int i1 = x0 > y0 ? 1 : 0, j1 = 1 - i1;
        const int64_t cx[3] = { x0, x0 - i1 * ONE + G2, x0 - ONE + 2 * G2 };
        const int64_t cy[3] = { y0, y0 - j1 * ONE + G2, y0 - ONE + 2 * G2 };

        const int ii = (int)(i & 255), jj = (int)(j & 255);
        const uint8_t* p = n.perm;
        const int g[3] = { p[ii + p[jj]] % 12, p[ii + i1 + p[jj + j1]] % 12, p[ii + 1 + p[jj + 1]] % 12 };

        int64_t value = 0;
        for (int c = 0; c < 3; c++) {
            int64_t a = ONE / 2 - ((cx[c] * cx[c]) >> 24) - ((cy[c] * cy[c]) >> 24);
            if (a < 0) continue;
            a = (a * a) >> 24;
            a = (a * a) >> 24;
            value += (a * (grad[g[c]][0] * cx[c] + grad[g[c]][1] * cy[c])) >> 24;
        }
        sum += value * (1 << o);           // persistência 0.5: cada oitava vale o dobro da anterior
    }
    return (double)sum * (70.0 * 0.55 / (double)NOISE_ONE);
}
