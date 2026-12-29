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
    return v >= 10 ? 11 : v & ~1;              // 0, 2, 4, 6, 8, 11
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

void daytimeDrawSky(float x, float eyeY, float z) {
    const float angle = s_time * (6.2831853f / DAY_LENGTH);
    const float c = cosf(angle), s = sinf(angle);

    glDisable(GL_TEXTURE_2D);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE);       // sem neblina
    for (int body = 0; body < 2; body++) {            // 0 = sol, 1 = lua
        const float side = body ? -1.0f : 1.0f;
        const float dx = c * side, dy = s * side;
        if (dy < -0.15f) continue;                    // abaixo do horizonte
        const float half = body ? 2.2f : 3.0f;
        const v16 ux = floattov16(-dy * half), uy = floattov16(dx * half), w = floattov16(half);

        glPushMatrix();
        glTranslatef32(floattof32(x + dx * 34.0f), floattof32(eyeY + dy * 34.0f), floattof32(z));
        glColor(body ? RGB15(27, 28, 31) : RGB15(31, 30, 18));
        glBegin(GL_QUADS);
        glVertex3v16(-ux, -uy, -w);
        glVertex3v16(ux, uy, -w);
        glVertex3v16(ux, uy, w);
        glVertex3v16(-ux, -uy, w);
        glEnd();
        glPopMatrix(1);
    }
    glColor(RGB15(31, 31, 31));
    glEnable(GL_TEXTURE_2D);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
}
