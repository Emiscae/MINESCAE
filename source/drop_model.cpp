#include <nds.h>
#include <math.h>

#include "drops.h"
#include "blocks.h"
#include "hud.h"
#include "items.h"
#include "light.h"
#include "render.h"
#include "world.h"

namespace {

const int MAX_DROP_TEXTURES = 144;
int s_textures[MAX_DROP_TEXTURES];
int s_count = 0;

// Quad com o tile 16x16 que começa em (u, v) na textura ativa; cantos em sentido de leitura.
void quad(const v16 p[4][3], int u, int v) {
    for (int i = 0; i < 4; i++) {
        glTexCoord2t16(inttot16(u + ((i == 1 || i == 2) ? 16 : 0)), inttot16(v + (i >= 2 ? 16 : 0)));
        glVertex3v16(p[i][0], p[i][1], p[i][2]);
    }
}

// Cor fixa (0..31) de quem, no mundo, usa a cor do bioma.
void tintOf(uint8_t block, int face, int* r, int* g, int* b) {
    *r = *g = *b = 31;
    if (block == GRASS && face == 5) { *r = 15; *g = 23; *b = 13; }
    else if (block == LEAVES) { *r = 9; *g = 22; *b = 3; }
    else if (block == BIRCH_LEAVES) { *r = 16; *g = 21; *b = 10; }
    else if (block == SPRUCE_LEAVES) { *r = 12; *g = 19; *b = 12; }
    else if (block == TALL_GRASS || block == FERN) { *r = 15; *g = 23; *b = 13; }
}

void blockColor(uint8_t block, int face, int light) {
    int r, g, b;
    tintOf(block, face, &r, &g, &b);
    glColor(RGB15(r * light / 31, g * light / 31, b * light / 31));
}

} // namespace

void dropModelInit() {
    static u16 buffer[16 * 16] __attribute__((aligned(32)));
    s_count = ITEM_COUNT < MAX_DROP_TEXTURES ? ITEM_COUNT : MAX_DROP_TEXTURES;
    for (int i = 0; i < s_count; i++) {
        const uint16_t* icon = hudItemIcon(i);
        for (int k = 0; k < 16 * 16; k++) buffer[k] = icon[k];
        glGenTextures(1, &s_textures[i]);
        glBindTexture(0, s_textures[i]);
        glTexImage2D(0, 0, GL_RGBA, TEXTURE_SIZE_16, TEXTURE_SIZE_16, 0, TEXGEN_TEXCOORD, (u8*)buffer);
    }
}

void dropDraw(const Entity& e) {
    const int level = worldLight((int)floorf(e.x), (int)floorf(e.y + 0.1f), (int)floorf(e.z));
    const int light = lightShade(level < 0 ? 15 : level);
    const float bob = 0.1f + sinf(e.drop.age * 0.1f) * 0.05f;
    glTranslatef32(0, floattof32(bob), 0);

    const v16 h = floattov16(0.125f), big = floattov16(0.25f), top = floattov16(0.25f), tall = floattov16(0.45f);
    const int id = e.drop.id;

    if (id >= ID_ITEM) {                                   // item: figura chata girando
        const int item = id - ID_ITEM;
        if (item >= s_count) return;
        const v16 p[4][3] = {{(v16)-big, tall, 0}, {big, tall, 0}, {big, 0, 0}, {(v16)-big, 0, 0}};
        glBindTexture(0, s_textures[item]);
        glColor(RGB15(light, light, light));
        glBegin(GL_QUADS);
        quad(p, 0, 0);
        glEnd();
        return;
    }

    const uint8_t block = (uint8_t)id;
    int tx, ty;
    renderBindAtlas();
    const bool flat = blockIsPassable(block) && block != SNOW_LAYER;
    if (flat || (blockIsPartial(block) && block != STONE_SLAB && block != SNOW_LAYER)) {
        const v16 p[4][3] = {{(v16)-big, tall, 0}, {big, tall, 0}, {big, 0, 0}, {(v16)-big, 0, 0}};
        blockIconTile(block, 1, &tx, &ty);
        blockColor(block, 1, light);
        glBegin(GL_QUADS);
        quad(p, tx * 16, ty * 16);
        glEnd();
        return;
    }

    const v16 m = (v16)-h;                                  // cubo de 1/4 de bloco
    const v16 front[4][3] = {{m, top, h}, {h, top, h}, {h, 0, h}, {m, 0, h}};
    const v16 back[4][3] = {{h, top, m}, {m, top, m}, {m, 0, m}, {h, 0, m}};
    const v16 right[4][3] = {{h, top, h}, {h, top, m}, {h, 0, m}, {h, 0, h}};
    const v16 left[4][3] = {{m, top, m}, {m, top, h}, {m, 0, h}, {m, 0, m}};
    const v16 up[4][3] = {{m, top, m}, {h, top, m}, {h, top, h}, {m, top, h}};
    const struct { const v16 (*p)[3]; int face, shade; } faces[5] = {
        {front, 1, 13}, {back, 1, 13}, {right, 2, 10}, {left, 2, 10}, {up, 5, 16}};
    for (const auto& f : faces) {
        blockIconTile(block, f.face, &tx, &ty);
        if (block == GRASS && f.face != 5) { tx = 3; ty = 0; }
        blockColor(block, f.face, light * f.shade / 16);
        glBegin(GL_QUADS);
        quad(f.p, tx * 16, ty * 16);
        glEnd();
    }
}
