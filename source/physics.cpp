#include <math.h>

#include "physics.h"
#include "blocks.h"
#include "world.h"

#define EPS 0.001f   // folga para erros de arredondamento do float

bool blockCollisionBox(uint8_t block, int x, int y, int z, Aabb* out) {
    // Em dezesseis avos, com os valores da Beta 1.7.3.
    int x0 = 0, z0 = 0, x1 = 16, y1 = 16, z1 = 16;
    switch (block) {
        case STONE_SLAB:    y1 = 8; break;
        case BED:           y1 = 9; break;
        case CAKE:          x0 = 1; z0 = 1; x1 = 15; y1 = 7; z1 = 15; break;
        case SOUL_SAND:     y1 = 14; break;
        case CACTUS:        x0 = 1; z0 = 1; x1 = 15; y1 = 15; z1 = 15; break;
        case TRAPDOOR:      y1 = 3; break;
        case REPEATER:      y1 = 2; break;
        case LADDER:        z1 = 2; break;
        case WOOD_DOOR:
        case WOOD_DOOR_TOP:
        case IRON_DOOR:
        case IRON_DOOR_TOP: z1 = 3; break;
        // FARMLAND é desenhada com 15/16, mas na Beta colide como cubo inteiro.
        case FARMLAND:      break;
        // Teia, plantas, 1 camada de neve, tochas, trilhos, redstone e líquidos.
        default:
            if (blockIsPassable(block)) return false;
            break;
    }
    *out = {x + x0 / 16.0f, (float)y,          z + z0 / 16.0f,
            x + x1 / 16.0f, y + y1 / 16.0f,    z + z1 / 16.0f};
    return true;
}

// Caixa na célula do mundo. Fora da altura ou chunk não carregado = cubo sólido.
static bool cellBox(int x, int y, int z, Aabb* out) {
    if (y < 0 || y >= CHUNK_HEIGHT || !worldIsLoaded(x, z)) {
        *out = {(float)x, (float)y, (float)z, x + 1.0f, y + 1.0f, z + 1.0f};
        return true;
    }
    return blockCollisionBox(worldGetBlock(x, y, z), x, y, z, out);
}

static Aabb playerBox(float x, float y, float z, float half = PLAYER_HALF_WIDTH,
                      float height = PLAYER_HEIGHT) {
    return {x - half, y, z - half, x + half, y + height, z + half};
}

static inline bool overlap(float a0, float a1, float b0, float b1) {
    return a1 > b0 + EPS && a0 < b1 - EPS;
}

bool collides(float x, float y, float z) {
    const Aabb p = playerBox(x, y, z);
    Aabb b;
    for (int cx = (int)floorf(p.x0); cx <= (int)floorf(p.x1); cx++)
        for (int cz = (int)floorf(p.z0); cz <= (int)floorf(p.z1); cz++)
            for (int cy = (int)floorf(p.y0); cy <= (int)floorf(p.y1); cy++)
                if (cellBox(cx, cy, cz, &b) && overlap(p.x0, p.x1, b.x0, b.x1) &&
                    overlap(p.y0, p.y1, b.y0, b.y1) && overlap(p.z0, p.z1, b.z0, b.z1))
                    return true;
    return false;
}

// Quanto do deslocamento `d` no eixo (0=X, 1=Y, 2=Z) cabe antes de bater; move a caixa.
static float sweep(Aabb* p, int axis, float d) {
    if (d == 0.0f) return 0.0f;
    float lo[3] = {p->x0, p->y0, p->z0}, hi[3] = {p->x1, p->y1, p->z1};
    float from[3] = {lo[0], lo[1], lo[2]}, to[3] = {hi[0], hi[1], hi[2]};
    if (d > 0) to[axis] += d; else from[axis] += d;

    Aabb b;
    for (int cx = (int)floorf(from[0]); cx <= (int)floorf(to[0]); cx++)
        for (int cz = (int)floorf(from[2]); cz <= (int)floorf(to[2]); cz++)
            for (int cy = (int)floorf(from[1] - EPS); cy <= (int)floorf(to[1]); cy++) {
                if (!cellBox(cx, cy, cz, &b)) continue;
                const float bLo[3] = {b.x0, b.y0, b.z0}, bHi[3] = {b.x1, b.y1, b.z1};
                const int u = (axis + 1) % 3, v = (axis + 2) % 3;
                if (!overlap(lo[u], hi[u], bLo[u], bHi[u]) || !overlap(lo[v], hi[v], bLo[v], bHi[v]))
                    continue;
                if (d > 0 && hi[axis] <= bLo[axis] + EPS && bLo[axis] - hi[axis] < d)
                    d = bLo[axis] - hi[axis];
                else if (d < 0 && lo[axis] >= bHi[axis] - EPS && bHi[axis] - lo[axis] > d)
                    d = bHi[axis] - lo[axis];
            }

    if (axis == 0) { p->x0 += d; p->x1 += d; }
    else if (axis == 1) { p->y0 += d; p->y1 += d; }
    else { p->z0 += d; p->z1 += d; }
    return d;
}

bool movePlayer(float* x, float* y, float* z, float dx, float dy, float dz,
                bool wasGrounded, bool* hitY,
                float half, float height) {
    const Aabb start = playerBox(*x, *y, *z, half, height);
    Aabb p = start;
    const float my = sweep(&p, 1, dy);
    float mx = sweep(&p, 0, dx);
    float mz = sweep(&p, 2, dz);
    *hitY = my != dy;
    bool grounded = dy < 0 && my != dy;

    // Degrau: repete o movimento 0,5 mais alto e depois desce. Vale o que andar mais.
    if ((grounded || wasGrounded) && dy <= 0 && (mx != dx || mz != dz)) {
        Aabb s = start;
        sweep(&s, 1, my);
        const float up = sweep(&s, 1, STEP_HEIGHT);
        const float sx = sweep(&s, 0, dx);
        const float sz = sweep(&s, 2, dz);
        const float down = sweep(&s, 1, -up);
        if (sx * sx + sz * sz > mx * mx + mz * mz + 0.000001f) {
            p = s;
            mx = sx;
            mz = sz;
            grounded = grounded || down != -up;
        }
    }

    *x += mx;
    *z += mz;
    *y = p.y0;
    return grounded;
}
