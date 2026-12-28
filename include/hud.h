#pragma once
#include <stdint.h>

// Tela de baixo durante o jogo: hotbar de 9 espaços e grade com todos os blocos.

// Guarda os ícones (16x16) a partir do atlas 256x256. Chamar uma vez, ao carregar.
void hudLoadIcons(const uint16_t* atlas, const uint8_t* blocks, const char* const* names, int count);

// hud = conteúdo no formato de data/hud.bin; precisa continuar na memória.
void hudSetImages(const uint8_t* hud);

void hudSetSneaking(bool sneaking);  // destaca o botão (redesenha no próximo hudShow)
void hudShow();                    // liga o modo bitmap e desenha tudo
enum HudAction { HUD_NONE, HUD_DEBUG, HUD_VIEW, HUD_SNEAK };
HudAction hudTouch(int x, int y);  // trata um toque e diz qual botão foi apertado
uint8_t hudBlock();                // bloco do espaço selecionado
