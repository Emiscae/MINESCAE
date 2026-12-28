#pragma once

// Menu de 2 ou 3 botões na tela de baixo: caneta, ou cima/baixo + A.
// Retorna o botão escolhido, ou -1 se o console pediu para sair.
// third = nullptr faz um menu de dois; selected é o botão destacado ao abrir.
int menuChoose(const char* title, const char* first, const char* second,
               const char* third = nullptr, int selected = 0);
