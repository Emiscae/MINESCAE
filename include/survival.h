#pragma once
#include <stdint.h>

// Regras de sobrevivência no estilo da Beta 1.7.3 (sem fome: comida cura na hora).
#define INV_SLOTS 36                 // 0..8 = hotbar, 9..35 = mochila
#define MAX_HEALTH 20
#define MAX_AIR 300
#define ID_ITEM 256                  // id < 256 é bloco; id >= 256 é item (ITEMS[id - 256])

struct Stack { int16_t id; uint8_t count; };       // count 0 = vazio

struct Survival {
    Stack inv[INV_SLOTS];
    int health, air, invulnerable, lavaTimer;
    float fall;                                    // blocos caídos até agora
    bool changed;                                  // a tela precisa redesenhar
};

struct SurvivalEnv {                 // o que cerca o jogador neste tick
    float fallen;                    // quanto desceu neste tick
    bool onGround, inLiquid, softLanding;          // softLanding: água, teia ou escada
    bool headInWater, inLava, onCactus, inVoid;
};

void survivalReset(Survival& s);
void survivalTick(Survival& s, const SurvivalEnv& env);
void survivalDamage(Survival& s, int amount);      // com 0,5 s de invulnerabilidade
bool survivalAdd(Survival& s, int id, int count);  // false = sem espaço
void survivalUse(Survival& s, int slot);           // gasta um
void survivalSwap(Survival& s, int a, int b);      // junta pilhas iguais
bool survivalEat(Survival& s, int slot);           // true = comeu

// Quantos ticks segurando o botão para quebrar o bloco com o item na mão
// (item = índice em ITEMS ou -1). -1 = inquebrável.
int breakTicks(uint8_t block, int item, bool slow);
// O que o bloco deixa ao quebrar. count 0 = nada. roll = número aleatório.
Stack blockDrop(uint8_t block, uint32_t roll);
Stack mobDrop(int entityType, uint32_t roll);
