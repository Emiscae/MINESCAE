#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "menu.h"

#define BUTTON_X 32
#define BUTTON_W 192
static int BUTTON_H = 40;
static const int BUTTON_Y2[2] = {56, 112};
static const int BUTTON_Y3[3] = {40, 88, 136};
static const int BUTTON_Y4[4] = {32, 70, 108, 146};
static const int* BUTTON_Y = BUTTON_Y2;
static int s_buttons = 2;

// Retângulo no fundo bitmap de 8 bits (a VRAM só aceita escrita de 2 pixels).
static void fill(u16* gfx, int x, int y, int w, int h, int color) {
    for (int row = y; row < y + h; row++)
        for (int col = x; col < x + w; col += 2)
            gfx[row * 128 + col / 2] = (u16)(color | (color << 8));
}

static u16 s_tile[256];
static bool s_hasTile = false;
#define DIRT_COLOR 64                 // índices 64..78; o 79 é do console
#define DIRT_COLORS 15

void menuSetBackground(const uint16_t* tile) {
    memcpy(s_tile, tile, sizeof(s_tile));
    s_hasTile = true;
}

// Pinta a tela com o tile de terra (cada pixel vira 2x2), a 1/4 do brilho como na Beta.
static void drawBackground(u16* gfx) {
    if (!s_hasTile) return;
    u16 palette[DIRT_COLORS];
    int colors = 0;
    u8 index[256];
    for (int i = 0; i < 256; i++) {
        const u16 c = s_tile[i];
        const u16 dark = RGB15((c & 31) * 2 / 7, ((c >> 5) & 31) * 2 / 7, ((c >> 10) & 31) * 2 / 7);
        int k = 0;
        while (k < colors && palette[k] != dark) k++;
        if (k == colors) {
            if (colors < DIRT_COLORS) palette[colors++] = dark;
            else k = DIRT_COLORS - 1;
        }
        index[i] = (u8)k;
    }
    for (int k = 0; k < colors; k++) BG_PALETTE_SUB[DIRT_COLOR + k] = palette[k];
    for (int y = 0; y < 192; y++)
        for (int x = 0; x < 128; x++) {       // um u16 = 2 pixels = 1 texel dobrado
            const int c = DIRT_COLOR + index[((y / 2) & 15) * 16 + (x & 15)];
            gfx[y * 128 + x] = (u16)(c | (c << 8));
        }
}

// Liga o bitmap atrás do texto e devolve onde desenhar.
static int openScreen(u16** gfx) {
    videoSetModeSub(MODE_5_2D);
    videoBgEnableSub(0);   // trocar o modo desliga os fundos, inclusive o do texto
    const int bg = bgInitSub(3, BgType_Bmp8, BgSize_B8_256x256, 4, 0);
    bgSetPriority(bg, 3);
    bgShow(bg);
    BG_PALETTE_SUB[1] = RGB15(31, 31, 31);
    BG_PALETTE_SUB[2] = RGB15(8, 8, 8);
    BG_PALETTE_SUB[3] = RGB15(8, 16, 8);
    *gfx = (u16*)bgGetGfxPtr(bg);
    fill(*gfx, 0, 0, 256, 192, 0);
    drawBackground(*gfx);
    consoleClear();
    return bg;
}

static void closeScreen(int bg) {
    bgHide(bg);
    videoSetModeSub(MODE_0_2D);
    videoBgEnableSub(0);
    consoleClear();
}

static void drawButtons(u16* gfx, int selected) {
    for (int i = 0; i < s_buttons; i++) {
        fill(gfx, BUTTON_X, BUTTON_Y[i], BUTTON_W, BUTTON_H, i == selected ? 1 : 2);   // borda
        fill(gfx, BUTTON_X + 4, BUTTON_Y[i] + 4, BUTTON_W - 8, BUTTON_H - 8, i == selected ? 3 : 2);
    }
}

static void printCentered(int row, const char* text) {
    iprintf("\x1b[%d;%dH%s", row, (32 - (int)strlen(text)) / 2, text);
}

static int buttonAt(const touchPosition& t) {
    for (int i = 0; i < s_buttons; i++)
        if (t.px >= BUTTON_X && t.px < BUTTON_X + BUTTON_W &&
            t.py >= BUTTON_Y[i] && t.py < BUTTON_Y[i] + BUTTON_H) return i;
    return -1;
}

int menuChoose(const char* title, const char* first, const char* second,
               const char* third, int selected) {
    const char* const labels[3] = {first, second, third};
    return menuChooseList(title, labels, third ? 3 : 2, selected);
}

int menuChooseList(const char* title, const char* const* labels, int count, int selected) {
    s_buttons = count;
    BUTTON_Y = count == 4 ? BUTTON_Y4 : count == 3 ? BUTTON_Y3 : BUTTON_Y2;
    BUTTON_H = count == 4 ? 32 : 40;
    u16* gfx;
    const int bg = openScreen(&gfx);

    printCentered(3, title);
    for (int i = 0; i < s_buttons; i++) printCentered((BUTTON_Y[i] + BUTTON_H / 2) / 8, labels[i]);
    printCentered(23, "Touch, or UP/DOWN and A");

    int touched = -1, result = -1;
    drawButtons(gfx, selected);
    while (pmMainLoop()) {
        swiWaitForVBlank();
        scanKeys();
        const u16 down = keysDown();
        const int before = selected;
        if ((down & KEY_UP) && selected > 0) selected--;
        if ((down & KEY_DOWN) && selected < s_buttons - 1) selected++;
        if (down & KEY_A) { result = selected; break; }
        if (down & KEY_B) { result = -2; break; }

        // Toque: destaca enquanto segura e só escolhe ao soltar em cima do botão.
        if (keysHeld() & KEY_TOUCH) {
            touchPosition t;
            touchRead(&t);
            touched = buttonAt(t);
            if (touched >= 0) selected = touched;
        } else if ((keysUp() & KEY_TOUCH) && touched >= 0) {
            result = touched;
            break;
        }
        if (selected != before) drawButtons(gfx, selected);
    }

    closeScreen(bg);
    return result;
}

// Teclas em grade de 10 colunas, cada uma com 24x28 pixels.
bool menuKeyboard(const char* title, char* text, int max) {
    static const char* const ROWS[4] = {"1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm ._"};
    static const int KEY_X0 = 8, KEY_Y0 = 56, KEY_W = 24, KEY_H = 24;
    u16* gfx;
    const int bg = openScreen(&gfx);
    printCentered(1, title);

    int col = 0, row = 0;
    bool redraw = true, ok = false;
    while (pmMainLoop()) {
        if (redraw) {
            redraw = false;
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 10; c++) {
                    const bool on = r == row && c == col;
                    fill(gfx, KEY_X0 + c * KEY_W, KEY_Y0 + r * KEY_H, KEY_W - 2, KEY_H - 2, on ? 3 : 2);
                    iprintf("\x1b[%d;%dH%c", (KEY_Y0 + r * KEY_H + 11) / 8, (KEY_X0 + c * KEY_W + 11) / 8, ROWS[r][c]);
                }
            fill(gfx, 8, 160, 118, 24, row == 4 && col < 5 ? 3 : 2);
            fill(gfx, 130, 160, 118, 24, row == 4 && col >= 5 ? 3 : 2);
            iprintf("\x1b[21;6HDelete (B)");
            iprintf("\x1b[21;19HDone (START)");
            iprintf("\x1b[4;2H%-28s", text);
        }
        swiWaitForVBlank();
        scanKeys();
        const u32 down = keysDown();
        const int before = row * 10 + col;
        if ((down & KEY_UP) && row > 0) row--;
        if ((down & KEY_DOWN) && row < 4) row++;
        if ((down & KEY_LEFT) && col > 0) col--;
        if ((down & KEY_RIGHT) && col < 9) col++;

        int press = -1;                       // 0..39 tecla, 40 apagar, 41 pronto
        if (down & KEY_A) press = row < 4 ? row * 10 + col : (col < 5 ? 40 : 41);
        if (down & KEY_B) press = 40;
        if (down & KEY_START) press = 41;
        if (down & KEY_TOUCH) {
            touchPosition t;
            touchRead(&t);
            const int c = (t.px - KEY_X0) / KEY_W, r = (t.py - KEY_Y0) / KEY_H;
            if (t.py >= 160 && t.py < 184) press = t.px < 128 ? 40 : 41;
            else if (t.px >= KEY_X0 && c < 10 && t.py >= KEY_Y0 && r < 4) { press = r * 10 + c; row = r; col = c; }
        }

        const int length = (int)strlen(text);
        if (press >= 0 && press < 40 && length < max - 1) {
            text[length] = ROWS[press / 10][press % 10];
            text[length + 1] = 0;
            redraw = true;
        } else if (press == 40 && length > 0) {
            text[length - 1] = 0;
            redraw = true;
        } else if (press == 41) {
            ok = true;
            break;
        }
        if (before != row * 10 + col) redraw = true;
    }
    closeScreen(bg);
    return ok;
}
