#pragma once
#include <stdint.h>
#include "survival.h"

// Crafting da Beta: a grade guarda itens tirados do inventário.
// Na fornalha, grid[0] é o que assar e grid[1] o combustível.
Stack craftResult(const Survival& s);               // count 0 = nenhuma receita
void craftPut(Survival& s, int cell, int slot);     // põe 1 do espaço na célula
void craftTake(Survival& s, int cell);              // devolve a célula ao inventário
bool craftTakeResult(Survival& s);                  // fabrica uma vez
void craftClose(Survival& s);                       // devolve tudo e volta à grade 2x2
