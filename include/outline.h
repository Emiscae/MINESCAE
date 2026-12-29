#pragma once
#include "target.h"

// Contorno preto em volta do bloco mirado.
void drawBlockOutline(const BlockHit& hit);
// Rachaduras de quebra (estágio 0..9, linha 15 do atlas, que deve estar ativo).
void drawBlockCrack(const BlockHit& hit, int stage);
