// Modelos da Beta 1.7.3 (ModelQuadruped, ModelCow, ModelSheep, ModelChicken),
// nas coordenadas originais: pixels, y para baixo, frente em -z, chão em y = 24.
#include <nds.h>
#include <math.h>

#include "mob_model.h"
#include "entity.h"

namespace {

int s_textures[MOB_SKINS];

enum Anim : uint8_t { STILL, HEAD, BODY, LEG_A, LEG_B, ARM_A, ARM_B };

struct Box {
    int8_t u, v;                 // canto na textura
    int8_t x, y, z;              // canto da caixa, relativo ao eixo
    int8_t w, h, d;
    int8_t px, py, pz;           // eixo de giro
    Anim anim;
    int16_t grow;                // folga em v16 (256 = 1 pixel)
    bool mirror;                 // textura espelhada (lado esquerdo do bípede)
};

#define QUAD_LEGS(x, L, back, front, g)                                  \
    {0, 16, -2, 0, -2, 4, L, 4, -x, 24 - L, back, LEG_A, g},             \
    {0, 16, -2, 0, -2, 4, L, 4,  x, 24 - L, back, LEG_B, g},             \
    {0, 16, -2, 0, -2, 4, L, 4, -x, 24 - L, front, LEG_B, g},            \
    {0, 16, -2, 0, -2, 4, L, 4,  x, 24 - L, front, LEG_A, g}

const Box PIG[] = {
    {0, 0, -4, -4, -8, 8, 8, 8, 0, 12, -6, HEAD, 0},
    {28, 8, -5, -10, -7, 10, 16, 8, 0, 11, 2, BODY, 0},
    QUAD_LEGS(3, 6, 7, -5, 0),
};
const Box COW[] = {
    {0, 0, -4, -4, -6, 8, 8, 6, 0, 4, -8, HEAD, 0},
    {22, 0, -5, -5, -4, 1, 3, 1, 0, 4, -8, HEAD, 0},       // chifres
    {22, 0, 4, -5, -4, 1, 3, 1, 0, 4, -8, HEAD, 0},
    {18, 4, -6, -10, -7, 12, 18, 10, 0, 5, 2, BODY, 0},
    {52, 0, -2, 2, -8, 4, 6, 1, 0, 5, 2, BODY, 0},         // úbere
    QUAD_LEGS(4, 12, 7, -6, 0),
};
const Box SHEEP[] = {
    {0, 0, -3, -4, -6, 6, 6, 8, 0, 6, -8, HEAD, 0},
    {28, 8, -4, -10, -7, 8, 16, 6, 0, 5, 2, BODY, 0},
    QUAD_LEGS(3, 12, 7, -5, 0),
};
const Box WOOL[] = {
    {0, 0, -3, -4, -4, 6, 6, 6, 0, 6, -8, HEAD, 154},
    {28, 8, -4, -10, -7, 8, 16, 6, 0, 5, 2, BODY, 448},
    {0, 16, -2, 0, -2, 4, 6, 4, -3, 12, 7, LEG_A, 128},
    {0, 16, -2, 0, -2, 4, 6, 4, 3, 12, 7, LEG_B, 128},
    {0, 16, -2, 0, -2, 4, 6, 4, -3, 12, -5, LEG_B, 128},
    {0, 16, -2, 0, -2, 4, 6, 4, 3, 12, -5, LEG_A, 128},
};
const Box CHICKEN[] = {
    {0, 0, -2, -6, -2, 4, 6, 3, 0, 15, -4, HEAD, 0},
    {14, 0, -2, -4, -4, 4, 2, 2, 0, 15, -4, HEAD, 0},      // bico
    {14, 4, -1, -2, -3, 2, 2, 2, 0, 15, -4, HEAD, 0},      // papo
    {0, 9, -3, -4, -3, 6, 8, 6, 0, 16, 0, BODY, 0},
    {26, 0, -1, 0, -3, 3, 5, 3, -2, 19, 1, LEG_A, 0},
    {26, 0, -1, 0, -3, 3, 5, 3, 1, 19, 1, LEG_B, 0},
    {24, 13, 0, 0, -3, 1, 4, 6, -4, 13, 0, STILL, 0},      // asas
    {24, 13, -1, 0, -3, 1, 4, 6, 4, 13, 0, STILL, 0},
};

const Box ZOMBIE[] = {
    {0, 0, -4, -8, -4, 8, 8, 8, 0, 0, 0, HEAD, 0},
    {32, 0, -4, -8, -4, 8, 8, 8, 0, 0, 0, HEAD, 128},                 // chapéu
    {16, 16, -4, 0, -2, 8, 12, 4, 0, 0, 0, STILL, 0},
    {40, 16, -3, -2, -2, 4, 12, 4, -5, 2, 0, ARM_A, 0},
    {40, 16, -1, -2, -2, 4, 12, 4, 5, 2, 0, ARM_B, 0, true},
    {0, 16, -2, 0, -2, 4, 12, 4, -2, 12, 0, LEG_A, 0},
    {0, 16, -2, 0, -2, 4, 12, 4, 2, 12, 0, LEG_B, 0, true},
};

inline v16 px(int pixels) { return (v16)(pixels * 256); }       // 16 pixels = 1 bloco

void face(const v16 p[8], int a, int b, int c, int d, int u, int v, int w, int h, bool mirror) {
    const int corner[4] = {a, b, c, d};
    const int left = mirror ? u + w : u, right = mirror ? u : u + w;
    const int us[4] = {left, right, right, left}, vs[4] = {v, v, v + h, v + h};
    for (int i = 0; i < 4; i++) {
        glTexCoord2t16(inttot16(us[i]), inttot16(vs[i]));
        const v16* q = p + corner[i] * 3;
        glVertex3v16(q[0], q[1], q[2]);
    }
}

// Caixa com o desdobramento de textura da Beta; já convertida para y para cima e frente +z.
void drawBox(const Box& b) {
    const int g = b.grow;
    const v16 x0 = (v16)(px(b.x) - g), x1 = (v16)(px(b.x + b.w) + g);
    const v16 y0 = (v16)(px(-(b.y + b.h)) - g), y1 = (v16)(px(-b.y) + g);
    const v16 z0 = (v16)(px(-(b.z + b.d)) - g), z1 = (v16)(px(-b.z) + g);
    // bit 0 = x1, bit 1 = y1, bit 2 = z1
    v16 p[24];
    for (int i = 0; i < 8; i++) {
        p[i * 3] = (i & 1) ? x1 : x0;
        p[i * 3 + 1] = (i & 2) ? y1 : y0;
        p[i * 3 + 2] = (i & 4) ? z1 : z0;
    }
    const int u = b.u, v = b.v, w = b.w, h = b.h, d = b.d;
    glBegin(GL_QUADS);
    const bool m = b.mirror;
    face(p, 6, 7, 5, 4, u + d, v + d, w, h, m);             // frente
    face(p, 3, 2, 0, 1, u + d + w + d, v + d, w, h, m);     // trás
    face(p, 2, 6, 4, 0, m ? u + d + w : u, v + d, d, h, m); // -x
    face(p, 7, 3, 1, 5, m ? u : u + d + w, v + d, d, h, m); // +x
    face(p, 2, 3, 7, 6, u + d, v, w, d, m);                 // topo
    face(p, 0, 1, 5, 4, u + d + w, v, w, d, m);             // base
    glEnd();
}

inline int angle(float radians) { return (int)(radians * (32768.0f / 6.2831853f)); }

void drawParts(const Box* boxes, int count, float swing) {
    for (int i = 0; i < count; i++) {
        const Box& b = boxes[i];
        glPushMatrix();
        glTranslatef32(px(b.px), px(24 - b.py), px(-b.pz));   // v16 e f32: mesma escala
        if (b.anim == BODY) glRotatef32i(angle(1.5707963f), inttof32(1), 0, 0);
        else if (b.anim == LEG_A) glRotatef32i(angle(swing), inttof32(1), 0, 0);
        else if (b.anim == LEG_B) glRotatef32i(angle(-swing), inttof32(1), 0, 0);
        else if (b.anim == ARM_A || b.anim == ARM_B)      // braços estendidos para a frente
            glRotatef32i(angle(-1.5707963f + (b.anim == ARM_A ? swing : -swing) * 0.1f), inttof32(1), 0, 0);
        drawBox(b);
        glPopMatrix(1);
    }
}

#define PARTS(list) list, (int)(sizeof(list) / sizeof(list[0]))

} // namespace

void mobModelInit(const uint8_t* skins) {
    vramSetBankD(VRAM_D_TEXTURE);
    static u16 buffer[64 * 32] __attribute__((aligned(32)));
    for (int i = 0; i < MOB_SKINS; i++) {
        const u16* skin = (const u16*)(skins + i * MOB_SKIN_BYTES);
        for (int k = 0; k < 64 * 32; k++) buffer[k] = skin[k];
        glGenTextures(1, &s_textures[i]);
        glBindTexture(0, s_textures[i]);
        glTexImage2D(0, 0, GL_RGBA, TEXTURE_SIZE_64, TEXTURE_SIZE_32, 0, TEXGEN_TEXCOORD, (u8*)buffer);
    }
}

static inline float legSwing(const Entity& e) { return cosf(e.animal.phase * 0.6662f) * 1.4f * e.animal.amount; }

void drawPig(const Entity& e) {
    glBindTexture(0, s_textures[0]);
    drawParts(PARTS(PIG), legSwing(e));
}

void drawCow(const Entity& e) {
    glBindTexture(0, s_textures[1]);
    drawParts(PARTS(COW), legSwing(e));
}

void drawSheep(const Entity& e) {
    glBindTexture(0, s_textures[2]);
    drawParts(PARTS(SHEEP), legSwing(e));
    glBindTexture(0, s_textures[3]);              // a lã por cima
    drawParts(PARTS(WOOL), legSwing(e));
}

void drawChicken(const Entity& e) {
    glBindTexture(0, s_textures[4]);
    drawParts(PARTS(CHICKEN), legSwing(e));
}

void drawZombie(const Entity& e) {
    glBindTexture(0, s_textures[5]);
    drawParts(PARTS(ZOMBIE), legSwing(e));
}
