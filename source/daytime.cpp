#include <nds.h>
#include <math.h>

#include "daytime.h"

namespace {
int s_time = 1000;             // começa de manhã
}

void daytimeReset() { s_time = 1000; }
void daytimeTick() { s_time = (s_time + DAY_SPEED) % DAY_LENGTH; }
int daytimeNow() { return s_time; }

float dayFactor() {
    const float v = cosf((s_time - DAY_LENGTH / 4) * (6.2831853f / DAY_LENGTH)) * 2.0f + 0.5f;
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

int daytimeSkyDarkness() {
    const int v = (int)((1.0f - dayFactor()) * 11.0f + 0.5f);
    return v >= 10 ? 11 : v & ~3;              // 0, 4, 8, 11 (3 remontagens)
}

void daytimeSkyColor(int* r, int* g, int* b) {
    const float d = dayFactor();
    // De azul-marinho a azul do dia; alaranjado no nascer e no pôr do sol.
    const float dusk = 1.0f - fabsf(d - 0.5f) * 2.0f;
    *r = (int)(2 + (18 - 2) * d + 10 * dusk);
    *g = (int)(3 + (20 - 3) * d);
    *b = (int)(8 + (24 - 8) * d - 7 * dusk);
    if (*r > 31) *r = 31;
}
