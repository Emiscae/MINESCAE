#include <nds.h>
#include <string.h>

#include "title.h"

namespace {

// Letras 5x7 (bit 4 = coluna da esquerda).
struct Glyph { char letter; u8 rows[7]; };
const Glyph GLYPHS[] = {
    {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}},
    {'I', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x1F}},
    {'N', {0x11, 0x19, 0x19, 0x15, 0x13, 0x13, 0x11}},
    {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
    {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}},
    {'A', {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
};

const int SCALE = 5, ADVANCE = 6 * SCALE;

inline void pixel(u16* screen, int x, int y, u16 color) {
    if (x >= 0 && x < 256 && y >= 0 && y < 192) screen[y * 256 + x] = color;
}

// Desenha a palavra deslocada de (dx, dy), com cada "pixel" engordado em grow.
void word(u16* screen, const char* text, int x, int y, int dx, int dy, int grow, int shade) {
    for (; *text; text++, x += ADVANCE)
        for (const Glyph& g : GLYPHS) {
            if (g.letter != *text) continue;
            for (int row = 0; row < 7; row++)
                for (int col = 0; col < 5; col++) {
                    if (!(g.rows[row] & (16 >> col))) continue;
                    for (int j = -grow; j < SCALE + grow; j++)
                        for (int i = -grow; i < SCALE + grow; i++) {
                            const int py = y + row * SCALE + j;
                            u16 color = RGB15(4, 2, 0);                  // contorno e sombra
                            if (shade) {                                 // degradê dourado
                                const int line = (py - y) / SCALE;
                                color = RGB15(31, 29 - line * 2, line < 2 ? 14 : 3);
                            }
                            pixel(screen, x + col * SCALE + i + dx, py + dy, color | BIT(15));
                        }
                }
        }
}

} // namespace

void titleShow(const uint16_t* dirtTile) {
    vramSetBankA(VRAM_A_LCD);
    videoSetMode(MODE_FB0);
    u16* screen = VRAM_A;

    // Terra em dobro do tamanho e escurecida.
    for (int y = 0; y < 192; y++)
        for (int x = 0; x < 256; x++) {
            const u16 c = dirtTile[((y / 2) & 15) * 16 + ((x / 2) & 15)];
            screen[y * 256 + x] = (u16)(RGB15((c & 31) * 2 / 5, ((c >> 5) & 31) * 2 / 5,
                                              ((c >> 10) & 31) * 2 / 5) | BIT(15));
        }

    const char* name = "MINESCAE";
    const int x = (256 - ((int)strlen(name) * ADVANCE - SCALE)) / 2, y = 60;
    word(screen, name, x, y, 4, 5, 2, 0);      // sombra
    word(screen, name, x, y, 0, 0, 2, 0);      // contorno
    word(screen, name, x, y, 0, 0, 0, 1);      // letras
}

void titleHide() {
    videoSetMode(MODE_0_3D);
    vramSetBankA(VRAM_A_TEXTURE);
}
