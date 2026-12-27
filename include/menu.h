#pragma once

// Menu de dois botões na tela de baixo: caneta, ou cima/baixo + A.
// Retorna 0 ou 1 (o botão escolhido), ou -1 se o console pediu para sair.
int menuChoose(const char* title, const char* first, const char* second);
