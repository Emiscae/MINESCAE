#include <nds.h>
#include <stdio.h>
#include "prof.h"

namespace {
uint32_t s_frame[PROF_COUNT], s_window[PROF_COUNT], s_peak[PROF_COUNT];
uint32_t s_stepPeak; int s_stepStage;
int tenths(uint32_t ticks) { return (int)(ticks / (BUS_CLOCK / 10000)); }
}

void profInit() { cpuStartTiming(0); }
uint32_t profNow() { return cpuGetTiming(); }
void profAdd(ProfTask task, uint32_t since) { s_frame[task] += profNow() - since; }

void profGenStep(int stage, uint32_t since) {
    const uint32_t t = profNow() - since;
    if (t > s_stepPeak) { s_stepPeak = t; s_stepStage = stage; }
}

void profFrame() {
    for (int i = 0; i < PROF_COUNT; i++) {
        if (s_frame[i] > s_window[i]) s_window[i] = s_frame[i];
        if (s_frame[i] > s_peak[i]) s_peak[i] = s_frame[i];
        s_frame[i] = 0;
    }
}

void profResetPeaks() { for (int i = 0; i < PROF_COUNT; i++) s_peak[i] = 0; s_stepPeak = 0; }

void profPrint() {
    static const char* const names[PROF_COUNT] = { "Light", "Mesh", "Gen", "Liquid", "Net", "Draw" };
    iprintf("ms/frame   now   peak\n");
    for (int i = 0; i < PROF_COUNT; i++) {
        const int a = tenths(s_window[i]), b = tenths(s_peak[i]);
        iprintf("%-7s %4d.%d %4d.%d\n", names[i], a / 10, a % 10, b / 10, b % 10);
        s_window[i] = 0;
    }
    const int step = tenths(s_stepPeak);
    iprintf("Gen step %d: %d.%d  \n", s_stepStage, step / 10, step % 10);
}
