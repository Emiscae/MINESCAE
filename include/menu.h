#pragma once
#include <stdint.h>

// Fundo de terra dos menus: o tile 16x16 (RGBA5551), mostrado escurecido e em dobro.
void menuSetBackground(const uint16_t* tile);
// Teclado na tela para escrever até max-1 letras em text. false = cancelado.
bool menuKeyboard(const char* title, char* text, int max);

// Menu de 2 ou 3 botões na tela de baixo: caneta, ou cima/baixo + A.
// Retorna o botão escolhido, -2 se apertou B, ou -1 se o console pediu para sair.
// third = nullptr faz um menu de dois; selected é o botão destacado ao abrir.
int menuChoose(const char* title, const char* first, const char* second,
               const char* third = nullptr, int selected = 0);

// Como menuChoose, com 2 a 4 botões.
int menuChooseList(const char* title, const char* const* labels, int count, int selected = 0);
