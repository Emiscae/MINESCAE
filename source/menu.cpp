#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "menu.h"

#define BUTTON_X 32
#define BUTTON_W 192
#define BUTTON_H 40
static const int BUTTON_Y2[2] = {56, 112};
static const int BUTTON_Y3[3] = {40, 88, 136};
static const int* BUTTON_Y = BUTTON_Y2;
static int s_buttons = 2;

// Retângulo no fundo bitmap de 8 bits (a VRAM só aceita escrita de 2 pixels).
static void fill(u16* gfx, int x, int y, int w, int h, int color) {
    for (int row = y; row < y + h; row++)
        for (int col = x; col < x + w; col += 2)
            gfx[row * 128 + col / 2] = (u16)(color | (color << 8));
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
    s_buttons = third ? 3 : 2;
    BUTTON_Y = third ? BUTTON_Y3 : BUTTON_Y2;
    // O modo 5 deixa o BG3 ser um bitmap atrás do texto do console.
    videoSetModeSub(MODE_5_2D);
    videoBgEnableSub(0);   // trocar o modo desliga os fundos, inclusive o do texto
    const int bg = bgInitSub(3, BgType_Bmp8, BgSize_B8_256x256, 4, 0);
    bgSetPriority(bg, 3);
    bgShow(bg);
    BG_PALETTE_SUB[1] = RGB15(31, 31, 31);
    BG_PALETTE_SUB[2] = RGB15(8, 8, 8);
    BG_PALETTE_SUB[3] = RGB15(8, 16, 8);
    u16* gfx = (u16*)bgGetGfxPtr(bg);
    fill(gfx, 0, 0, 256, 192, 0);

    consoleClear();
    printCentered(3, title);
    const char* labels[3] = {first, second, third};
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

    bgHide(bg);
    videoSetModeSub(MODE_0_2D);
    videoBgEnableSub(0);
    consoleClear();
    return result;
}
