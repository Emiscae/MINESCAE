#pragma once
#include <stdint.h>

enum ItemUse : uint8_t {
    USE_NONE,      // só aparece no inventário (e bate)
    USE_PLACE,     // coloca o bloco
    USE_POUR,      // balde cheio: coloca o líquido e vira balde vazio
    USE_BUCKET,    // balde vazio: recolhe água ou lava parada
    USE_HOE        // ara grama ou terra
};

struct Item {
    const char* name;
    uint8_t col, row;          // posição em gui/items.png
    ItemUse use;
    uint8_t block;             // para USE_PLACE e USE_POUR
    uint8_t damage;            // dano do golpe (vida de um porco = 10)
};

extern const Item ITEMS[];
extern const int ITEM_COUNT;
int findItem(ItemUse use, uint8_t block);     // -1 se não houver
