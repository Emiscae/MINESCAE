#pragma once
// Funções pequenas e muito chamadas vão para a ITCM, a memória rápida do ARM9.
// Se o link reclamar de falta de ITCM, mude para 0.
#define USE_ITCM 1
#if defined(ARM9) && USE_ITCM
#define IN_ITCM __attribute__((section(".itcm"), noinline))
#else
#define IN_ITCM
#endif
