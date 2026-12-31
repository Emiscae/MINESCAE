// A tabela de tipos. Um mob novo ganha uma linha aqui e um valor em EntityType.
#include "entity.h"
#include "mobs.h"
#include "mob_model.h"
#include "zombie.h"
#include "drops.h"

static void noHurt(Entity&, float, float) {}

// Tamanhos e vida da Beta 1.7.3.
const EntityKind ENTITY_KINDS[ENTITY_TYPES] = {
    // meia largura, altura, vida, atualizar, apanhar, desenhar
    {0.45f, 0.9f, 10, animalTick, animalHurt, drawPig},
    {0.45f, 1.3f, 10, animalTick, animalHurt, drawCow},
    {0.45f, 1.3f, 10, animalTick, animalHurt, drawSheep},
    {0.15f, 0.4f, 4, animalTick, animalHurt, drawChicken},
    {0.3f, 1.8f, 20, zombieTick, zombieHurt, drawZombie},
    {0.125f, 0.25f, 1, dropTick, noHurt, dropDraw},
};
