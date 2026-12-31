#pragma once
#include <stdint.h>

// Formato de data/sky.bin: sol e lua 32x32 (RGBA5551) e nuvens 128x128 (1 bit).
#define SKY_BYTES (32 * 32 * 2 * 2 + 128 * 128 / 8)

void skyInit(const uint8_t* data);      // envia as texturas (VRAM D e paleta na F)
// Sol, lua e nuvens em volta do olho em (x, eyeY, z). drift = tempo para as nuvens andarem.
void skyDraw(float x, float eyeY, float z, uint32_t drift);
