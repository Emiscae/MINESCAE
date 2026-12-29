#include <nds.h>

#include "outline.h"

void drawBlockOutline(const BlockHit& hit) {
    const Aabb& b = hit.box;
    const float grow = 1.0f / 128;   // um pouco maior que o bloco, para não sumir nas faces
    const v16 x0 = floattov16(b.x0 - hit.x - grow), x1 = floattov16(b.x1 - hit.x + grow);
    const v16 y0 = floattov16(b.y0 - hit.y - grow), y1 = floattov16(b.y1 - hit.y + grow);
    const v16 z0 = floattov16(b.z0 - hit.z - grow), z1 = floattov16(b.z1 - hit.z + grow);
    const v16 v[8][3] = {
        {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1},
        {x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}
    };
    static const uint8_t faces[6][4] = {
        {0, 1, 2, 3}, {4, 7, 6, 5}, {0, 4, 5, 1},
        {1, 5, 6, 2}, {2, 6, 7, 3}, {3, 7, 4, 0}
    };

    glDisable(GL_TEXTURE_2D);
    glPolyFmt(POLY_ALPHA(0) | POLY_CULL_NONE);   // alpha 0 = só as arestas (wireframe)
    glPushMatrix();
    glTranslatef32(inttof32(hit.x), inttof32(hit.y), inttof32(hit.z));
    glColor(RGB15(0, 0, 0));
    glBegin(GL_QUADS);
    for (int f = 0; f < 6; f++)
        for (int c = 0; c < 4; c++)
            glVertex3v16(v[faces[f][c]][0], v[faces[f][c]][1], v[faces[f][c]][2]);
    glEnd();
    glPopMatrix(1);
    glColor(RGB15(31, 31, 31));
    glEnable(GL_TEXTURE_2D);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
}

void drawBlockCrack(const BlockHit& hit, int stage) {
    const Aabb& b = hit.box;
    const float grow = 1.0f / 256;
    const v16 x0 = floattov16(b.x0 - hit.x - grow), x1 = floattov16(b.x1 - hit.x + grow);
    const v16 y0 = floattov16(b.y0 - hit.y - grow), y1 = floattov16(b.y1 - hit.y + grow);
    const v16 z0 = floattov16(b.z0 - hit.z - grow), z1 = floattov16(b.z1 - hit.z + grow);
    const v16 v[8][3] = {
        {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1},
        {x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}
    };
    static const uint8_t faces[6][4] = {
        {0, 1, 2, 3}, {4, 7, 6, 5}, {0, 4, 5, 1},
        {1, 5, 6, 2}, {2, 6, 7, 3}, {3, 7, 4, 0}
    };
    const int u = stage * 16, t = 15 * 16;

    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG);
    glPushMatrix();
    glTranslatef32(inttof32(hit.x), inttof32(hit.y), inttof32(hit.z));
    glColor(RGB15(31, 31, 31));
    glBegin(GL_QUADS);
    for (int f = 0; f < 6; f++)
        for (int c = 0; c < 4; c++) {
            glTexCoord2t16(inttot16(u + ((c == 1 || c == 2) ? 16 : 0)), inttot16(t + (c >= 2 ? 16 : 0)));
            glVertex3v16(v[faces[f][c]][0], v[faces[f][c]][1], v[faces[f][c]][2]);
        }
    glEnd();
    glPopMatrix(1);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
}
