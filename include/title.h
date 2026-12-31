#pragma once
#include <stdint.h>

// Tela de cima enquanto o menu está aberto: terra ao fundo e o nome do jogo.
// Usa a VRAM A como framebuffer, então titleHide() tem que vir antes das texturas.
void titleShow(const uint16_t* dirtTile);    // tile 16x16 RGBA5551
void titleHide();
