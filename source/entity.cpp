#include <math.h>
#include <string.h>

#include "entity.h"
#include "world.h"

namespace {

Entity s_entities[MAX_ENTITIES];
uint16_t s_nextId = 1;
float s_targetX, s_targetY, s_targetZ;
int s_hits = 0;
float s_pushX, s_pushZ;

Aabb entityBox(const Entity& e) {
    const EntityKind& k = ENTITY_KINDS[e.type];
    return {e.x - k.half, e.y, e.z - k.half, e.x + k.half, e.y + k.height, e.z + k.half};
}

} // namespace

Entity* entities() { return s_entities; }

void entitiesReset() {
    memset(s_entities, 0, sizeof(s_entities));
    s_nextId = 1;
}

void entitiesRemoveMobs() {
    for (Entity& e : s_entities)
        if (e.type != ENTITY_ITEM) e.active = false;
}

Entity* entitySpawn(EntityType type, float x, float y, float z) {
    for (Entity& e : s_entities) {
        if (e.active) continue;
        memset(&e, 0, sizeof(e));
        e.active = true;
        e.type = type;
        e.id = s_nextId++;
        e.x = e.px = x;
        e.y = e.py = y;
        e.z = e.pz = z;
        e.health = ENTITY_KINDS[type].health;
        return &e;
    }
    return nullptr;
}

void entitiesTarget(float* x, float* y, float* z) { *x = s_targetX; *y = s_targetY; *z = s_targetZ; }

void entitiesHitPlayer(int damage, float dx, float dz) {
    s_hits += damage;
    s_pushX = dx;
    s_pushZ = dz;
}

int entitiesTakeHits(float* dx, float* dz) {
    const int hits = s_hits;
    *dx = s_pushX;
    *dz = s_pushZ;
    s_hits = 0;
    return hits;
}

void entitiesTick(float x, float y, float z) {
    s_targetX = x;
    s_targetY = y;
    s_targetZ = z;
    for (Entity& e : s_entities) {
        if (!e.active) continue;
        const float dx = e.x - x, dz = e.z - z;
        // Itens não somem por distância: esperam parados até o lugar voltar a carregar.
        const bool loaded = worldIsLoaded((int)floorf(e.x), (int)floorf(e.z));
        if (e.type == ENTITY_ITEM && !loaded) continue;
        if ((e.type != ENTITY_ITEM && (dx * dx + dz * dz > 32.0f * 32.0f || !loaded)) || e.y < -10) {
            e.active = false;
            continue;
        }
        e.px = e.x; e.py = e.y; e.pz = e.z;
        if (e.hurtTime > 0) e.hurtTime--;
        if (e.health <= 0 && ++e.deathTime >= 20) { e.active = false; continue; }
        ENTITY_KINDS[e.type].tick(e);
    }
}

bool entityMove(Entity& e) {
    const EntityKind& k = ENTITY_KINDS[e.type];
    const float x = e.x, z = e.z, dx = e.vx, dz = e.vz;
    bool hitY = false;
    e.onGround = movePlayer(&e.x, &e.y, &e.z, dx, e.vy, dz, e.onGround, &hitY, k.half, k.height);
    if (hitY) e.vy = 0;
    return fabsf((e.x - x) - dx) > 0.001f || fabsf((e.z - z) - dz) > 0.001f;
}

bool entitiesAttack(float ox, float oy, float oz, float dx, float dy, float dz, float maxDistance,
                    int damage, const Entity** killed) {
    Entity* target = nullptr;
    float best = maxDistance;
    for (Entity& e : s_entities) {
        if (!e.active || e.health <= 0 || e.type == ENTITY_ITEM) continue;
        const Aabb b = entityBox(e);
        const float o[3] = {ox, oy, oz}, d[3] = {dx, dy, dz};
        const float lo[3] = {b.x0, b.y0, b.z0}, hi[3] = {b.x1, b.y1, b.z1};
        float enter = 0, leave = best;
        bool hit = true;
        for (int i = 0; i < 3 && hit; i++) {
            if (fabsf(d[i]) < 1e-6f) { hit = o[i] >= lo[i] && o[i] <= hi[i]; continue; }
            float a = (lo[i] - o[i]) / d[i], c = (hi[i] - o[i]) / d[i];
            if (a > c) { const float s = a; a = c; c = s; }
            if (a > enter) enter = a;
            if (c < leave) leave = c;
            hit = enter <= leave;
        }
        if (hit) { best = enter; target = &e; }
    }
    if (!target) return false;
    if (target->hurtTime > 0) return true;         // ainda invulnerável

    target->health -= damage;
    if (killed && target->health <= 0) *killed = target;
    target->hurtTime = 10;
    ENTITY_KINDS[target->type].hurt(*target, dx, dz);
    return true;
}

bool entitiesIntersect(const Aabb& box) {
    for (const Entity& e : s_entities) {
        if (!e.active || e.type == ENTITY_ITEM) continue;
        const Aabb b = entityBox(e);
        if (b.x0 < box.x1 && b.x1 > box.x0 && b.y0 < box.y1 && b.y1 > box.y0 && b.z0 < box.z1 && b.z1 > box.z0)
            return true;
    }
    return false;
}
