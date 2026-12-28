#include <nds.h>
#include <string.h>

#include "hud.h"
#include "blocks.h"
#include "render.h"

namespace {

const int SLOTS = 9;
const int COLS = 9, ROWS = 6, PER_PAGE = COLS * ROWS, CELL = 20;
const int GRID_X = 38, GRID_Y = 28;
const int BAR_X = 37, BAR_Y = 166;
const int MAX_ICONS = 120;

u16 s_icons[MAX_ICONS][16 * 16];
const uint8_t* s_blocks;
const char* const* s_names;
int s_count = 0;
int s_hotbar[SLOTS];
int s_slot = 0, s_page = 0;
u16* s_gfx;
bool s_sneaking = false;
const u8* s_hud;                  // hotbar, seletor e fonte (formato de hud.bin)

inline u16 hudColor(int r, int g, int b) { return (u16)(RGB15(r, g, b) | BIT(15)); }

// Cores fixas dos ícones que no mundo recebem a cor do bioma (0..31).
bool iconTint(uint8_t block, int* r, int* g, int* b) {
    switch (block) {
        case LEAVES:        *r = 9;  *g = 22; *b = 3;  return true;
        case BIRCH_LEAVES:  *r = 16; *g = 21; *b = 10; return true;
        case SPRUCE_LEAVES: *r = 12; *g = 19; *b = 12; return true;
        case TALL_GRASS:
        case FERN:          *r = 15; *g = 23; *b = 13; return true;
        default:            return false;
    }
}

void fill(int x, int y, int w, int h, u16 color) {
    for (int row = y; row < y + h; row++)
        for (int col = x; col < x + w; col++) s_gfx[row * 256 + col] = color;
}

// Desenha uma imagem pulando os pixels transparentes (bit 15 zerado).
void blit(int x, int y, const u16* image, int w, int h) {
    for (int row = 0; row < h; row++)
        for (int col = 0; col < w; col++) {
            const u16 c = image[row * w + col];
            if (c & BIT(15)) s_gfx[(y + row) * 256 + x + col] = c;
        }
}

const u8* fontData() { return s_hud + (182 * 22 + 24 * 24) * 2; }

// Largura de cada letra: até a última coluna com pixel, mais 1 de espaço.
int glyphWidth(unsigned char ch) {
    if (ch == ' ') return 4;
    int used = 0;
    for (int row = 0; row < 8; row++)
        used |= fontData()[((ch >> 4) * 8 + row) * 16 + (ch & 15)];
    int width = 0;
    while (used) { used >>= 1; width++; }
    return width + 1;
}

int textWidth(const char* text) {
    int w = 0;
    for (; *text; text++) w += glyphWidth((unsigned char)*text);
    return w;
}

void drawText(int x, int y, const char* text, u16 color) {
    for (; *text; text++) {
        const unsigned char ch = (unsigned char)*text;
        for (int row = 0; row < 8; row++) {
            const int bits = fontData()[((ch >> 4) * 8 + row) * 16 + (ch & 15)];
            for (int col = 0; col < 8; col++)
                if (bits & (1 << col)) {
                    s_gfx[(y + row + 1) * 256 + x + col + 1] = hudColor(7, 7, 7);    // sombra
                    s_gfx[(y + row) * 256 + x + col] = color;
                }
        }
        x += glyphWidth(ch);
    }
}

// Caixa em relevo no estilo do inventário da Beta.
void panel(int x, int y, int w, int h) {
    fill(x, y, w, h, hudColor(24, 24, 24));
    fill(x, y, w, 2, hudColor(31, 31, 31));
    fill(x, y, 2, h, hudColor(31, 31, 31));
    fill(x, y + h - 2, w, 2, hudColor(10, 10, 10));
    fill(x + w - 2, y, 2, h, hudColor(10, 10, 10));
}

void button(int x, int y, int w, int h, const char* label) {
    panel(x, y, w, h);
    drawText(x + (w - textWidth(label)) / 2, y + (h - 8) / 2, label, hudColor(31, 31, 31));
}

void drawSneak() {
    button(2, 120, 34, 28, "Sneak");
    fill(6, 144, 26, 2, s_sneaking ? hudColor(8, 31, 8) : hudColor(10, 10, 10));   // luz de ligado
}

int pageCount() { return (s_count + PER_PAGE - 1) / PER_PAGE; }

void drawName() {
    fill(0, 0, 140, 24, hudColor(6, 6, 6));
    if (s_count) drawText(8, 8, s_names[s_hotbar[s_slot]], hudColor(31, 31, 31));
}

void drawGrid() {
    panel(GRID_X - 4, GRID_Y - 4, COLS * CELL + 8, ROWS * CELL + 8);
    for (int i = 0; i < PER_PAGE; i++) {
        const int x = GRID_X + (i % COLS) * CELL, y = GRID_Y + (i / COLS) * CELL;
        fill(x + 1, y + 1, 18, 18, hudColor(17, 17, 17));
        const int index = s_page * PER_PAGE + i;
        if (index < s_count) blit(x + 2, y + 2, s_icons[index], 16, 16);
    }
    fill(GRID_X, 154, COLS * CELL, 10, hudColor(6, 6, 6));
    char page[] = "Page 1/1";
    page[5] = (char)('1' + s_page);
    page[7] = (char)('0' + pageCount());
    drawText(128 - textWidth(page) / 2, 154, page, hudColor(20, 20, 20));
}

void drawHotbar() {
    const u16* images = (const u16*)s_hud;
    fill(0, BAR_Y - 1, 256, 25, hudColor(6, 6, 6));
    blit(BAR_X, BAR_Y, images, 182, 22);
    for (int i = 0; i < SLOTS && i < s_count; i++)
        blit(BAR_X + 3 + i * CELL, BAR_Y + 3, s_icons[s_hotbar[i]], 16, 16);
    blit(BAR_X - 1 + s_slot * CELL, BAR_Y - 1, images + 182 * 22, 24, 24);
}

} // namespace

void hudLoadIcons(const uint16_t* atlas, const uint8_t* blocks, const char* const* names, int count) {
    s_blocks = blocks;
    s_names = names;
    s_count = count < MAX_ICONS ? count : MAX_ICONS;
    for (int i = 0; i < SLOTS; i++) s_hotbar[i] = i < s_count ? i : 0;

    for (int i = 0; i < s_count; i++) {
        int tileX, tileY, r, g, b;
        blockIconTile(blocks[i], &tileX, &tileY);
        const bool tinted = iconTint(blocks[i], &r, &g, &b);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) {
                u16 c = atlas[(tileY * 16 + y) * 256 + tileX * 16 + x];
                if (tinted)
                    c = (u16)((c & BIT(15)) | RGB15((c & 31) * r / 31, ((c >> 5) & 31) * g / 31,
                                                    ((c >> 10) & 31) * b / 31));
                s_icons[i][y * 16 + x] = c;
            }
    }
}

void hudSetImages(const uint8_t* hud) { s_hud = hud; }

void hudShow() {
    videoSetModeSub(MODE_5_2D);
    const int bg = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    s_gfx = (u16*)bgGetGfxPtr(bg);
    fill(0, 0, 256, 192, hudColor(6, 6, 6));
    drawName();
    button(142, 3, 52, 18, "View");
    button(198, 3, 54, 18, "Debug");
    button(4, GRID_Y + 40, 26, 40, "<");
    button(226, GRID_Y + 40, 26, 40, ">");
    drawGrid();
    //drawSneak();
    drawHotbar();
}

void hudSetSneaking(bool sneaking) { s_sneaking = sneaking; }

HudAction hudTouch(int x, int y) {
    if (y < 24) return x >= 198 ? HUD_DEBUG : x >= 142 && x < 194 ? HUD_VIEW : HUD_NONE;

    if (y >= BAR_Y - 2) {                                          // hotbar
        const int i = (x - BAR_X - 1) / CELL;
        if (x >= BAR_X + 1 && i < SLOTS) { s_slot = i; drawName(); drawHotbar(); }
    } else if (x < 36 && y >= 118 && y < 150) {
        return HUD_SNEAK;
    } else if (x < 34 || x >= 222) {                               // setas de página
        s_page = (s_page + (x < 34 ? pageCount() - 1 : 1)) % pageCount();
        drawGrid();
    } else if (x >= GRID_X && y >= GRID_Y) {                       // grade
        const int col = (x - GRID_X) / CELL, row = (y - GRID_Y) / CELL;
        const int index = s_page * PER_PAGE + row * COLS + col;
        if (col < COLS && row < ROWS && index < s_count) {
            s_hotbar[s_slot] = index;
            drawName();
            drawHotbar();
        }
    }
    return HUD_NONE;
}

uint8_t hudBlock() { return s_blocks[s_hotbar[s_slot]]; }
