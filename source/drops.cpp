#include <math.h>

#include "drops.h"
#include "blocks.h"
#include "world.h"

namespace {
uint32_t s_random = 123456789u;
float spread() {                                   // -0,08 .. 0,08
    s_random ^= s_random << 13;
    s_random ^= s_random >> 17;
    s_random ^= s_random << 5;
    return ((int)(s_random % 161) - 80) * 0.001f;
}
}

bool dropSpawn(float x, float y, float z, int id, int count) {
    if (id < 0 || count <= 0) return true;
    // Junta com um igual que já esteja por perto.
    Entity* list = entities();
    for (int i = 0; i < MAX_ENTITIES; i++) {
        Entity& e = list[i];
        if (e.active && e.type == ENTITY_ITEM && e.drop.id == id && e.drop.count + count <= 64 &&
            fabsf(e.x - x) < 1.0f && fabsf(e.y - y) < 1.0f && fabsf(e.z - z) < 1.0f && id < ID_ITEM) {
            e.drop.count = (uint8_t)(e.drop.count + count);
            return true;
        }
    }
    Entity* e = entitySpawn(ENTITY_ITEM, x, y, z);
    if (!e) return false;
    e->drop.id = (int16_t)id;
    e->drop.count = (uint8_t)count;
    e->drop.age = 0;
    e->vx = spread();
    e->vz = spread();
    e->vy = 0.2f;
    return true;
}

void dropsScatter(Survival& s, float x, float y, float z) {
    Stack* const groups[2] = {s.inv, s.grid};
    const int sizes[2] = {INV_SLOTS, 9};
    for (int g = 0; g < 2; g++)
        for (int i = 0; i < sizes[g]; i++) {
            Stack& stack = groups[g][i];
            if (!stack.count) continue;
            Entity* e = entitySpawn(ENTITY_ITEM, x, y + 1.0f, z);
            if (!e) return;
            e->drop.id = stack.id;
            e->drop.count = stack.count;
            e->drop.age = 0;
            e->vx = spread() * 3.0f;
            e->vz = spread() * 3.0f;
            e->vy = 0.25f + spread();
            stack.count = 0;
        }
    s.changed = true;
}

void dropTick(Entity& e) {
    if (++e.drop.age >= 6000) { e.active = false; return; }      // some em 5 minutos
    e.yaw = e.drop.age * 0.1f;

    const uint8_t here = worldGetBlock((int)floorf(e.x), (int)floorf(e.y + 0.1f), (int)floorf(e.z));
    if (blockIsWater(here)) e.vy += 0.06f;                       // sobe até a superfície
    else if (!blockIsPassable(here) && !blockIsPartial(here)) e.y += 0.2f;   // soterrado: sai por cima
    e.vy -= 0.04f;
    entityMove(e);
    e.vy *= 0.98f;
    const float friction = e.onGround ? 0.588f : 0.98f;
    e.vx *= friction;
    e.vz *= friction;
}

void dropsCollect(Survival& s, float x, float y, float z) {
    Entity* list = entities();
    for (int i = 0; i < MAX_ENTITIES; i++) {
        Entity& e = list[i];
        if (!e.active || e.type != ENTITY_ITEM || e.drop.age < 10) continue;
        if (fabsf(e.x - x) > 1.3f || fabsf(e.z - z) > 1.3f || e.y < y - 0.8f || e.y > y + 2.0f) continue;
        // Um por um: o que não couber continua no chão.
        while (e.drop.count && survivalAdd(s, e.drop.id, 1)) e.drop.count--;
        if (!e.drop.count) e.active = false;
    }
}
