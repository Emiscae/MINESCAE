#include <math.h>

#include "mobs.h"
#include "blocks.h"
#include "settings.h"
#include "world.h"

namespace {

uint32_t s_random = 1;
int s_spawnTimer = 0;

int random(int n) {
    s_random ^= s_random << 13;
    s_random ^= s_random >> 17;
    s_random ^= s_random << 5;
    return (int)(s_random % (uint32_t)n);
}

inline bool isAnimal(EntityType type) { return type <= ENTITY_CHICKEN; }

// Nasce um grupo de um mesmo animal sobre a grama, a 10..24 blocos do jogador.
void spawnGroup(float x, float z) {
    const float angle = random(628) * 0.01f;
    const int distance = 10 + random(15);
    const int cx = (int)floorf(x + sinf(angle) * distance), cz = (int)floorf(z + cosf(angle) * distance);
    const EntityType type = (EntityType)(ENTITY_PIG + random(4));
    const int group = 1 + random(3);

    for (int n = 0; n < group; n++) {
        if (mobsCount() >= (g_fastGraphics ? MAX_ANIMALS / 2 : MAX_ANIMALS)) return;
        const int bx = cx + random(5) - 2, bz = cz + random(5) - 2;
        if (!worldIsLoaded(bx, bz)) continue;
        int top = CHUNK_HEIGHT - 3;
        while (top > 0 && worldGetBlock(bx, top, bz) == AIR) top--;
        if (worldGetBlock(bx, top, bz) != GRASS) continue;
        if (worldGetBlock(bx, top + 1, bz) != AIR || worldGetBlock(bx, top + 2, bz) != AIR) continue;

        Entity* e = entitySpawn(type, bx + 0.5f, top + 1, bz + 0.5f);
        if (!e) return;
        e->yaw = e->animal.targetYaw = random(628) * 0.01f;
    }
}

} // namespace

void mobsReset(uint32_t seed) {
    s_random = seed | 1;
    s_spawnTimer = 0;
}

int mobsCount() {
    int n = 0;
    const Entity* list = entities();
    for (int i = 0; i < MAX_ENTITIES; i++) n += list[i].active && isAnimal(list[i].type);
    return n;
}

void mobsSpawn(float x, float z) {
    if (--s_spawnTimer > 0) return;
    s_spawnTimer = 40;
    if (mobsCount() < (g_fastGraphics ? MAX_ANIMALS / 2 : MAX_ANIMALS)) spawnGroup(x, z);
}

void animalTick(Entity& e) {
    auto& a = e.animal;
    if (e.health > 0 && --a.think <= 0) {          // parar ou escolher outro rumo
        a.walking = random(100) < 55;
        a.targetYaw = random(628) * 0.01f;
        a.think = 30 + random(80);
    }
    walkEntity(e, e.hurtTime ? 0.06f : 0.025f);    // ferido, corre
}

void walkEntity(Entity& e, float accel) {
    auto& a = e.animal;
    float turn = a.targetYaw - e.yaw;
    while (turn > 3.14159265f) turn -= 6.2831853f;
    while (turn < -3.14159265f) turn += 6.2831853f;
    e.yaw += turn > 0.3f ? 0.3f : turn < -0.3f ? -0.3f : turn;

    const uint8_t here = worldGetBlock((int)floorf(e.x), (int)floorf(e.y + 0.2f), (int)floorf(e.z));
    const bool wet = blockIsLiquid(here);
    if (a.walking && e.health > 0) {
        const float a0 = accel * (e.onGround || wet ? 1.0f : 0.2f);       // no ar quase não acelera
        e.vx += sinf(e.yaw) * a0;
        e.vz += cosf(e.yaw) * a0;
    }
    if (wet) e.vy += 0.04f;                        // boia

    // O pulo entra antes de mover, senão a gravidade come parte do impulso.
    if (a.jump && e.onGround) e.vy = 0.42f;
    a.jump = false;
    const float x = e.x, z = e.z;
    if (entityMove(e) && a.walking) {
        if (wet) e.vy = 0.3f;                      // sobe a borda da água
        else a.jump = true;
    }

    e.vy = wet ? e.vy * 0.8f - 0.02f : (e.vy - 0.08f) * 0.98f;
    if (e.type == ENTITY_CHICKEN && !e.onGround && e.vy < 0) e.vy *= 0.6f;   // plana
    const float friction = e.onGround ? 0.546f : 0.91f;
    e.vx *= friction;
    e.vz *= friction;

    float swing = sqrtf((e.x - x) * (e.x - x) + (e.z - z) * (e.z - z)) * 4.0f;
    if (swing > 1.0f) swing = 1.0f;
    a.amount += (swing - a.amount) * 0.4f;
    a.phase += a.amount;
}

void animalHurt(Entity& e, float dx, float dz) {
    const float len = sqrtf(dx * dx + dz * dz);
    if (len > 0.01f) {                             // recua e foge
        e.vx += dx / len * 0.3f;
        e.vz += dz / len * 0.3f;
        e.animal.targetYaw = atan2f(dx, dz);
    }
    e.vy = 0.3f;
    e.onGround = false;
    e.animal.walking = true;
    e.animal.think = 60;
}
