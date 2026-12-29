#pragma once

// Ciclo de dia e noite como na Beta: 0 = amanhecer, 6000 = meio-dia,
// 12000 = entardecer, 18000 = meia-noite. 20 ticks por segundo.
#define DAY_LENGTH 24000       // um dia = 20 minutos
#define DAY_SPEED  1           // aumente (ex.: 40) para testar rápido

void daytimeReset();
void daytimeTick();
int daytimeNow();
float dayFactor();              // 1 = dia claro, 0 = noite fechada
inline bool isNight() { return dayFactor() < 0.2f; }

// Quanto a hora tira da luz do céu (0..11), em poucos degraus para remontar pouco.
int daytimeSkyDarkness();
void daytimeSkyColor(int* r, int* g, int* b);    // céu e neblina, 0..31
// Sol e lua em volta do ponto de onde se olha.
void daytimeDrawSky(float x, float eyeY, float z);
