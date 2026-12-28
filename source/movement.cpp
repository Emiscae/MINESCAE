// Fórmulas de EntityLiving/Entity da Beta 1.7.3.
#include <math.h>

#include "movement.h"
#include "physics.h"
#include "blocks.h"
#include "world.h"

namespace {

// Há algum bloco que passe no teste entre os limites dados (em relação aos pés)?
template <typename Test>
bool anyBlock(const Mover& m, float half, float y0, float y1, Test test) {
    for (int x = (int)floorf(m.x - half); x <= (int)floorf(m.x + half); x++)
        for (int y = (int)floorf(m.y + y0); y <= (int)floorf(m.y + y1); y++)
            for (int z = (int)floorf(m.z - half); z <= (int)floorf(m.z + half); z++)
                if (test(worldGetBlock(x, y, z))) return true;
    return false;
}

// Direção da correnteza (do nível mais alto de água para o mais baixo).
void waterFlow(int x, int y, int z, float* fx, float* fz) {
    *fx = *fz = 0;
    const uint8_t here = worldGetBlock(x, y, z);
    if (!blockIsWater(here)) return;
    const int level = waterLevel(here) & 7;
    static const int dirs[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    for (int d = 0; d < 4; d++) {
        const uint8_t b = worldGetBlock(x + dirs[d][0], y, z + dirs[d][1]);
        if (!blockIsWater(b)) continue;
        const int diff = (waterLevel(b) & 7) - level;
        *fx += dirs[d][0] * diff;
        *fz += dirs[d][1] * diff;
    }
    const float len = sqrtf(*fx * *fx + *fz * *fz);
    if (len > 0) { *fx /= len; *fz /= len; }
}

// Anda com a velocidade atual. Zera os eixos que bateram e retorna se bateu de lado.
bool move(Mover& m, bool inWeb, bool sneak) {
    float dx = m.vx, dy = m.vy, dz = m.vz;
    if (inWeb) {                       // a teia reduz o passo e não deixa acumular
        dx *= 0.25f; dy *= 0.05f; dz *= 0.25f;
        m.vx = m.vy = m.vz = 0;
    }
    const float x = m.x, y = m.y, z = m.z;
    if (sneak && m.onGround) {         // agachado não passa da borda
        auto shrink = [](float& d) { d = d > 0.05f ? d - 0.05f : d < -0.05f ? d + 0.05f : 0.0f; };
        while (dx != 0 && !collides(x + dx, y - 1, z)) shrink(dx);
        while (dz != 0 && !collides(x, y - 1, z + dz)) shrink(dz);
        while (dx != 0 && dz != 0 && !collides(x + dx, y - 1, z + dz)) { shrink(dx); shrink(dz); }
    }
    const bool wasGrounded = m.onGround;
    bool hitY = false;
    m.onGround = movePlayer(&m.x, &m.y, &m.z, dx, dy, dz, wasGrounded, &hitY);
    const bool hitX = fabsf((m.x - x) - dx) > 0.001f;
    const bool hitZ = fabsf((m.z - z) - dz) > 0.001f;
    if (hitX) m.vx = 0;
    if (hitZ) m.vz = 0;
    if (hitY) m.vy = 0;
    if (wasGrounded && dy <= 0 && m.y > y + 0.01f) m.stepOffset += m.y - y;   // subiu um degrau

    if (anyBlock(m, 0.299f, 0.001f, 1.799f, [](uint8_t b) { return b == SOUL_SAND; })) {
        m.vx *= 0.4f;
        m.vz *= 0.4f;
    }
    return hitX || hitZ;
}

// Soma a aceleração na direção das teclas (diagonal não é mais rápida).
void accelerate(Mover& m, float forward, float strafe, float accel, float yaw) {
    float length = sqrtf(forward * forward + strafe * strafe);
    if (length < 0.01f) return;
    if (length < 1.0f) length = 1.0f;
    forward *= accel / length;
    strafe *= accel / length;
    const float s = sinf(yaw), c = cosf(yaw);
    m.vx += forward * s + strafe * c;
    m.vz += -forward * c + strafe * s;
}

} // namespace

void movementTick(Mover& m, int forwardKey, int strafeKey, bool jump, float yaw,
                  bool sneak) {
    const bool inWater = anyBlock(m, 0.299f, 0.4f, 1.4f, [](uint8_t b) { return blockIsWater(b); });
    const bool inLava = anyBlock(m, 0.2f, 0.4f, 1.4f, [](uint8_t b) { return blockIsLava(b); });
    const bool inWeb = anyBlock(m, 0.299f, 0.001f, 1.799f, [](uint8_t b) { return b == COBWEB; });
    const float pace = sneak ? 0.3f * 0.98f : 0.98f;
    const float forward = forwardKey * pace, strafe = strafeKey * pace;
    m.stepOffset *= 0.4f;
    if (sneak && m.stepOffset < 0.2f) m.stepOffset = 0.2f;       // a câmera abaixa

    if (inWater) {                       // correnteza
        float fx, fz;
        waterFlow((int)floorf(m.x), (int)floorf(m.y + 0.4f), (int)floorf(m.z), &fx, &fz);
        m.vx += fx * 0.014f;
        m.vz += fz * 0.014f;
    }
    if (jump) {
        if (inWater || inLava) m.vy += 0.04f;
        else if (m.onGround) m.vy = 0.42f;
    }

    if (inWater || inLava) {
        const float startY = m.y, drag = inWater ? 0.8f : 0.5f;
        accelerate(m, forward, strafe, 0.02f, yaw);
        const bool hitWall = move(m, inWeb, sneak);
        m.vx *= drag; m.vy *= drag; m.vz *= drag;
        m.vy -= 0.02f;
        // Encostou numa borda que dá para subir: salta para fora do líquido.
        const float ty = m.y + m.vy + 0.6f - (m.y - startY);
        if (hitWall && !collides(m.x + m.vx, ty, m.z + m.vz)) {
            const bool wet = anyBlock(Mover{m.x + m.vx, ty, m.z + m.vz, 0, 0, 0, 0, false}, 0.299f,
                                      0.001f, 1.799f, [](uint8_t b) { return blockIsLiquid(b); });
            if (!wet) m.vy = 0.3f;
        }
        return;
    }

    accelerate(m, forward, strafe, m.onGround ? (worldGetBlock((int)floorf(m.x), (int)floorf(m.y - 1),
               (int)floorf(m.z)) == ICE ? 0.0229f : 0.1f) : 0.02f, yaw);

    const bool onLadder = worldGetBlock((int)floorf(m.x), (int)floorf(m.y), (int)floorf(m.z)) == LADDER;
    if (onLadder && m.vy < -0.15f) m.vy = -0.15f;
    if (onLadder && sneak && m.vy < 0) m.vy = 0;      // agachado segura na escada
    const bool hitWall = move(m, inWeb, sneak);
    if (hitWall && onLadder) m.vy = 0.2f;

    m.vy = (m.vy - 0.08f) * 0.98f;
    float friction = 0.91f;
    if (m.onGround) {                    // o gelo escorrega mais
        const bool ice = worldGetBlock((int)floorf(m.x), (int)floorf(m.y - 1), (int)floorf(m.z)) == ICE;
        friction = (ice ? 0.98f : 0.6f) * 0.91f;
    }
    m.vx *= friction;
    m.vz *= friction;
}
