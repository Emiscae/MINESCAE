#pragma once
#include <stdint.h>
#include "entity.h"
#include "survival.h"

// Itens caídos: saltam, flutuam na água, juntam-se e são recolhidos ao passar perto.
// false = não há lugar para mais uma entidade.
bool dropSpawn(float x, float y, float z, int id, int count);
// Na morte: tudo o que o jogador tinha salta para os lados. O que não couber no
// limite de entidades continua com ele.
void dropsScatter(Survival& s, float x, float y, float z);
// Recolhe os que estão ao alcance de um jogador com os pés em (x, y, z).
void dropsCollect(Survival& s, float x, float y, float z);

void dropTick(Entity& e);
void dropDraw(const Entity& e);              // em drop_model.cpp
void dropModelInit();                        // envia os ícones dos itens para a VRAM D
