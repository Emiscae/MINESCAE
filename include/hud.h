#pragma once
#include <stdint.h>

// Tela de baixo durante o jogo: hotbar de 9 espaços e grade com todos os blocos.

// Guarda os ícones (16x16) a partir do atlas 256x256. Chamar uma vez, ao carregar.
void hudLoadIcons(const uint16_t* atlas, const uint8_t* blocks, const char* const* names, int count);

// hud = conteúdo no formato de data/hud.bin; precisa continuar na memória.
void hudSetImages(const uint8_t* hud);

void hudSetSneaking(bool sneaking);  // destaca o botão (redesenha no próximo hudShow)
void hudShow();                    // liga o modo bitmap e desenha tudo
enum HudAction { HUD_NONE, HUD_DEBUG, HUD_VIEW, HUD_SNEAK, HUD_RESPAWN };

// Sobrevivência: a hotbar e a mochila passam a ser as de state (nullptr = criativo).
struct Survival;
void hudSetSurvival(Survival* state);
bool hudIsSurvival();
void hudOpenStation(int station);   // Station de survival.h: mesa ou fornalha
HudAction hudTouch(int x, int y);  // trata um toque e diz qual botão foi apertado
// Ícones dos itens, a partir da folha gui/items.png (256x256). Chamar ao carregar.
void hudLoadItems(const uint16_t* sheet);

const uint16_t* hudItemIcon(int item);   // 16x16, para o item no chão
int hudSlot();                     // espaço selecionado (0..8)
int hudItem();                     // item selecionado, ou -1 se for um bloco
void hudReplaceItem(int item);     // troca o item do espaço selecionado
const uint8_t* hudFont();          // fonte 128x128, 1 bit por pixel
void hudShowRespawning();          // troca o botão da tela de morte por um aviso
void hudRefresh();                 // redesenha nome e hotbar
uint8_t hudBlock();                // bloco do espaço selecionado
