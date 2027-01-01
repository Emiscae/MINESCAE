#pragma once
#include <stdint.h>
#include "physics.h"

// Tudo que se move no mundo sem ser bloco: um conjunto fixo, com a parte comum
// (vida, física, mira, distância, interpolação) e uma tabela de funções por tipo.
enum EntityType : uint8_t { ENTITY_PIG, ENTITY_COW, ENTITY_SHEEP, ENTITY_CHICKEN, ENTITY_ZOMBIE, ENTITY_ITEM, ENTITY_TYPES };

#define MAX_ENTITIES 64

struct Entity {
    bool active;
    EntityType type;
    uint16_t id;                     // único na partida (vai servir para a rede)
    float x, y, z, px, py, pz;       // posição atual e a do tick anterior
    float vx, vy, vz;
    float yaw;                       // radianos, 0 = +z
    int health, hurtTime, deathTime;
    bool onGround;
    int cooldown;                    // até o próximo ataque
    union {                          // estado próprio de cada família de tipos
        struct {
            float targetYaw, phase, amount;
            int think;
            bool walking, jump;      // jump = pular no próximo tick
        } animal;
        struct {
            int16_t id;              // como no inventário
            uint8_t count;
            uint16_t age;            // ticks no chão
        } drop;
    };
};

struct EntityKind {
    float half, height;              // caixa de colisão
    int health;
    void (*tick)(Entity&);                        // um passo de 1/20 s
    void (*hurt)(Entity&, float dx, float dz);    // reação a um golpe vindo nessa direção
    void (*draw)(const Entity&);                  // na origem, já virada para o yaw
};
extern const EntityKind ENTITY_KINDS[ENTITY_TYPES];

Entity* entities();                  // MAX_ENTITIES posições
void entitiesReset();
void entitiesRemoveMobs();           // os itens no chão ficam
Entity* entitySpawn(EntityType type, float x, float y, float z);    // nullptr se lotado
// Move todas em volta do jogador em (x, y, z); some quem passar de 32 blocos
// ou sair do mundo carregado.
void entitiesTick(float x, float y, float z);
void entitiesTarget(float* x, float* y, float* z);   // o jogador do último tick
// Dano que os mobs causaram ao jogador (e a direção do empurrão); zera ao ler.
void entitiesHitPlayer(int damage, float dx, float dz);
int entitiesTakeHits(float* dx, float* dz);
// Física com a caixa do tipo. Retorna true se bateu de lado.
bool entityMove(Entity& e);
// Golpeia a primeira que o raio atinge antes de maxDistance. true = acertou.
bool entitiesAttack(float ox, float oy, float oz, float dx, float dy, float dz, float maxDistance,
                    int damage = 1, const Entity** killed = nullptr);   // preenchido se morreu
bool entitiesIntersect(const Aabb& box);
// Desenha as visíveis, da mais próxima à mais distante (em entity_render.cpp).
void entitiesRender(float blend, float x, float z, float rotY, int atlasTexture);
