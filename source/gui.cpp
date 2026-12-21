#include <nds.h>
#include <gl2d.h>
#include "gui.h"

void drawCrosshair(){
    uint8_t x = 128;
    uint8_t y = 96;

    int color = RGB15(255, 255, 255);

    glBegin2D();

    glBoxFilled(x - 4, y, x + 5, y + 1, color);
    glBoxFilled(x, y - 4, x + 1, y + 5, color);

    glEnd2D();
}
