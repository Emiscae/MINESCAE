#include <math.h>

#include "zombie.h"
#include "blocks.h"
#include "daytime.h"
#include "settings.h"
#include "mobs.h"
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

// Nada além de ar entre a cabeça e o céu?
bool seesSky(int x, int y, int z) {
    for (; y < CHUNK_HEIGHT; y++)
        if (worldGetBlock(x, y, z) != AIR) return false;
    return true;
}

} // namespace

void zombiesReset(uint32_t seed) {
    s_random = (seed * 2654435761u) | 1;
    s_spawnTimer = 0;
}

int zombiesCount() {
    int n = 0;
    const Entity* list = entities();
    for (int i = 0; i < MAX_ENTITIES; i++) n += list[i].active && list[i].type == ENTITY_ZOMBIE;
    return n;
}

// Nascem onde a luz é 7 ou menos: cavernas a qualquer hora, superfície à noite.
void zombiesSpawn(float x, float y, float z) {
    if (--s_spawnTimer > 0) return;
    s_spawnTimer = 40;
    if (zombiesCount() >= (g_fastGraphics ? 2 : MAX_ZOMBIES)) return;

    for (int attempt = 0; attempt < 12; attempt++) {
        const float angle = random(628) * 0.01f;
        const int distance = 10 + random(13);      // só há luz calculada por perto
        const int bx = (int)floorf(x + sinf(angle) * distance), bz = (int)floorf(z + cosf(angle) * distance);
        // Metade das tentativas perto da altura do jogador, metade em qualquer lugar.
        int by = (attempt & 1) ? (int)y + random(25) - 12 : 1 + random(CHUNK_HEIGHT - 4);
        if (by < 2 || by > CHUNK_HEIGHT - 3 || !worldIsLoaded(bx, bz)) continue;
        while (by > 1 && worldGetBlock(bx, by - 1, bz) == AIR) by--;     // desce até o chão
        const uint8_t ground = worldGetBlock(bx, by - 1, bz);
        if (blockIsPassable(ground) || blockIsLiquid(ground)) continue;
        if (worldGetBlock(bx, by, bz) != AIR || worldGetBlock(bx, by + 1, bz) != AIR) continue;
        const int light = worldLight(bx, by, bz);
        if (light < 0 || light > 7) continue;
        entitySpawn(ENTITY_ZOMBIE, bx + 0.5f, by, bz + 0.5f);
        return;
    }
}

void zombieTick(Entity& e) {
    auto& a = e.animal;
    float px, py, pz;
    entitiesTarget(&px, &py, &pz);
    const float dx = px - e.x, dz = pz - e.z, distance = sqrtf(dx * dx + dz * dz);
    const bool chasing = distance < 16.0f && fabsf(py - e.y) < 8.0f;

    // Sob o sol ele queima até morrer (na água, não).
    const int bx = (int)floorf(e.x), bz = (int)floorf(e.z);
    if (e.health > 0 && dayFactor() > 0.8f && daytimeNow() % 20 < DAY_SPEED &&
        !blockIsLiquid(worldGetBlock(bx, (int)floorf(e.y + 0.2f), bz)) &&
        seesSky(bx, (int)floorf(e.y + 1.8f), bz)) {
        e.health -= 2;
        e.hurtTime = 10;
    }

    if (chasing) {
        a.targetYaw = atan2f(dx, dz);
        a.walking = distance > 0.8f;           // encosta e para
        a.think = 20;
    } else if (--a.think <= 0) {
        a.walking = random(100) < 40;
        a.targetYaw = random(628) * 0.01f;
        a.think = 40 + random(80);
    }
    // Ataca uma vez por segundo quando encosta (5 = dano da Beta no normal).
    if (e.cooldown > 0) e.cooldown--;
    if (e.health > 0 && e.cooldown == 0 && distance < 1.1f && fabsf(py - e.y) < 1.5f) {
        entitiesHitPlayer(5, distance > 0.01f ? dx / distance : 0, distance > 0.01f ? dz / distance : 0);
        e.cooldown = 20;
    }
    walkEntity(e, chasing ? 0.045f : 0.025f);
}

void zombieHurt(Entity& e, float dx, float dz) {
    const float len = sqrtf(dx * dx + dz * dz);
    if (len > 0.01f) {
        e.vx += dx / len * 0.3f;
        e.vz += dz / len * 0.3f;
    }
    e.vy = 0.3f;
    e.onGround = false;
}
