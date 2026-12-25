#include <nds.h>
#include <gl2d.h>
#include "gui.h"

static u16* framebuffer = nullptr;

void initGUI() {
    framebuffer = (u16*)bgGetGfxPtr(3);
}

void drawCrosshair(){
    uint8_t x = 128;
    uint8_t y = 96;

    int color = RGB15(255, 255, 255);

    glBegin2D();

    glBoxFilled(x - 4, y, x + 5, y + 1, color);
    glBoxFilled(x, y - 4, x + 1, y + 5, color);

    glEnd2D();
}

void drawRect(int x, int y, int width, int height, u16 color) {
    if (!framebuffer) return;

    for (int py = y; py < y + height; py++) {
        for (int px = x; px < x + width; px++) {

            if (px < 0 || px >= 256 ||
                py < 0 || py >= 192)
                continue;

            framebuffer[py * 256 + px] = color;
        }
    }
}

void drawGUI(){
    drawRect(50, 50, 216, 30, RGB15(31, 31, 31));
}
