#include <nds.h>

#include "death.h"
#include "hud.h"
#include "render.h"

namespace {

// Coordenadas de tela (256x192) direto no espaço de recorte.
inline void corner(int x, int y, v16 depth) {
    glVertex3v16((v16)((x - 128) * 32), (v16)((96 - y) * 4096 / 96), depth);
}

void rect(int x, int y, int w, int h, v16 depth) {
    corner(x, y, depth);
    corner(x, y + h, depth);
    corner(x + w, y + h, depth);
    corner(x + w, y, depth);
}

int glyphWidth(const uint8_t* font, char ch) {
    if (ch == ' ') return 4;
    int used = 0;
    for (int row = 0; row < 8; row++) used |= font[((ch >> 4) * 8 + row) * 16 + (ch & 15)];
    int width = 0;
    while (used) { used >>= 1; width++; }
    return width + 1;
}

// Cada sequência de pixels de uma linha da fonte vira um retângulo.
void text(const uint8_t* font, const char* s, int x, int y, int scale, v16 depth) {
    for (; *s; s++) {
        for (int row = 0; row < 8; row++) {
            const int bits = font[((*s >> 4) * 8 + row) * 16 + (*s & 15)];
            for (int col = 0; col < 8; col++) {
                if (!(bits & (1 << col))) continue;
                int end = col;
                while (end < 8 && (bits & (1 << end))) end++;
                rect(x + col * scale, y + row * scale, (end - col) * scale, scale, depth);
                col = end;
            }
        }
        x += glyphWidth(font, *s) * scale;
    }
}

} // namespace

void deathOverlayDraw() {
    const uint8_t* font = hudFont();
    const char* message = "You died!";
    const int scale = 3;
    int width = 0;
    for (const char* s = message; *s; s++) width += glyphWidth(font, *s) * scale;
    const int x = (256 - width) / 2, y = 40;

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glDisable(GL_TEXTURE_2D);

    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE);
    glBegin(GL_QUADS);
    glColor(RGB15(31, 31, 31));
    text(font, message, x, y, scale, floattov16(-0.999f));
    glColor(RGB15(6, 0, 0));                                    // sombra
    text(font, message, x + scale, y + scale, scale, floattov16(-0.998f));
    glEnd();

    glPolyFmt(POLY_ALPHA(16) | POLY_CULL_NONE | POLY_ID(3));    // meio transparente
    glBegin(GL_QUADS);
    glColor(RGB15(16, 0, 0));
    rect(0, 0, 256, 192, floattov16(-0.99f));
    glEnd();

    glEnable(GL_TEXTURE_2D);
    glColor(RGB15(31, 31, 31));
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
    glPopMatrix(1);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix(1);
    glMatrixMode(GL_MODELVIEW);
}
