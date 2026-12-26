#pragma once
#include <stdint.h>

// Medidor de tempo por tarefa. Um único timer (0 e 1) fica correndo o tempo todo;
// quem precisa de um intervalo subtrai dois valores de profNow().
enum ProfTask { PROF_LIGHT, PROF_MESH, PROF_GEN, PROF_LIQUID, PROF_NET, PROF_DRAW, PROF_COUNT };

void profInit();
uint32_t profNow();                              // em ticks de BUS_CLOCK
void profAdd(ProfTask task, uint32_t since);     // soma (agora - since) ao frame atual
void profGenStep(int stage, uint32_t since);     // guarda a etapa mais lenta
void profFrame();                                // fecha o frame
void profResetPeaks();
void profPrint();                                // no console; zera o máximo da janela
