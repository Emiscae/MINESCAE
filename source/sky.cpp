#include <nds.h>
#include <math.h>
#include <string.h>

#include "sky.h"
#include "daytime.h"
#include "settings.h"
#include "render.h"

namespace {

int s_sun, s_moon, s_clouds;
const float CLOUD_HEIGHT = 108.33f;     // como na Beta
const float CLOUD_PIXEL = 12.0f;        // um pixel de clouds.png = 12x12 blocos
const float DOME = 37.0f;               // o desenho fica dentro do alcance da câmera (40)

// Textura 32x32 de 256 cores; a cor 0 é transparente.
int uploadBody(const u16* pixels) {
    static u8 indices[32 * 32] __attribute__((aligned(4)));
    static u16 palette[256] __attribute__((aligned(4)));
    int colors = 1;
    palette[0] = 0;
    for (int i = 0; i < 32 * 32; i++) {
        const u16 c = pixels[i];
        // A Beta soma o sol e a lua ao céu, então o halo escuro quase não se vê; como o
        // DS não soma cores, o que é escuro fica transparente.
        const int red = c & 31, green = (c >> 5) & 31, blue = (c >> 10) & 31;
        const bool dim = red < 10 && green < 10 && blue < 10;
        if (!(c & BIT(15)) || dim) { indices[i] = 0; continue; }
        int k = 1;
        while (k < colors && palette[k] != (c & 0x7FFF)) k++;
        if (k == colors) {
            if (colors < 256) palette[colors++] = c & 0x7FFF;
            else k = 255;
        }
        indices[i] = (u8)k;
    }
    int name;
    glGenTextures(1, &name);
    glBindTexture(0, name);
    glTexImage2D(0, 0, GL_RGB256, TEXTURE_SIZE_32, TEXTURE_SIZE_32, 0,
                 TEXGEN_TEXCOORD | GL_TEXTURE_COLOR0_TRANSPARENT, indices);
    glColorTableEXT(0, 0, 256, 0, 0, palette);
    return name;
}

int uploadClouds(const u8* bits) {
    static u8 packed[128 * 128 / 4] __attribute__((aligned(4)));   // 2 bits por pixel
    memset(packed, 0, sizeof(packed));
    for (int i = 0; i < 128 * 128; i++)
        if (bits[i >> 3] & (1 << (i & 7))) packed[i >> 2] |= 1 << ((i & 3) * 2);
    static const u16 palette[4] __attribute__((aligned(4))) = {0, RGB15(31, 31, 31), 0, 0};
    int name;
    glGenTextures(1, &name);
    glBindTexture(0, name);
    glTexImage2D(0, 0, GL_RGB4, TEXTURE_SIZE_128, TEXTURE_SIZE_128, 0,
                 TEXGEN_TEXCOORD | GL_TEXTURE_COLOR0_TRANSPARENT | GL_TEXTURE_WRAP_S | GL_TEXTURE_WRAP_T,
                 packed);
    glColorTableEXT(0, 0, 4, 0, 0, palette);
    return name;
}

// Quadrado virado para a câmera na direção (dx, dy, 0).
void body(int texture, float x, float eyeY, float z, float dx, float dy, float half) {
    if (dy < -0.2f) return;                              // abaixo do horizonte
    const v16 ux = floattov16(-dy * half / 2), uy = floattov16(dx * half / 2), w = floattov16(half / 2);
    glBindTexture(0, texture);
    glPushMatrix();
    glTranslatef32(floattof32(x + dx * 38.0f), floattof32(eyeY + dy * 38.0f), floattof32(z));
    glScalef32(inttof32(2), inttof32(2), inttof32(2));   // passa do limite de ±8 dos vértices
    glBegin(GL_QUADS);
    glTexCoord2t16(0, 0);                        glVertex3v16(-ux, -uy, -w);
    glTexCoord2t16(inttot16(32), 0);             glVertex3v16(-ux, -uy, w);
    glTexCoord2t16(inttot16(32), inttot16(32));  glVertex3v16(ux, uy, w);
    glTexCoord2t16(0, inttot16(32));             glVertex3v16(ux, uy, -w);
    glEnd();
    glPopMatrix(1);
}

// O plano das nuvens, projetado numa cúpula: cada ponto fica na direção certa, mas a
// DOME blocos de distância, para aparecer até perto do horizonte.
void clouds(float x, float eyeY, float z, uint32_t drift) {
    static const float GRID[9] = {-384, -144, -64, -24, 0, 24, 64, 144, 384};
    float height = CLOUD_HEIGHT - eyeY;
    if (height > -1.0f && height < 1.0f) height = height < 0 ? -1.0f : 1.0f;

    // A forma da cúpula só muda com a altura: recalcula quando ela varia meio bloco.
    static v16 position[9][9][3];
    static t16 offset[9];
    static float built = 1e9f;
    if (fabsf(height - built) > 0.5f) {
        built = height;
        for (int i = 0; i < 9; i++) {
            offset[i] = floattot16(GRID[i] / CLOUD_PIXEL);
            for (int k = 0; k < 9; k++) {
                const float scale = DOME / 8.0f / sqrtf(GRID[i] * GRID[i] + height * height + GRID[k] * GRID[k]);
                position[i][k][0] = floattov16(GRID[i] * scale);
                position[i][k][1] = floattov16(height * scale);
                position[i][k][2] = floattov16(GRID[k] * scale);
            }
        }
    }
    const t16 u0 = floattot16(fmodf((x + drift * 0.01f) / CLOUD_PIXEL, 128.0f));
    const t16 v0 = floattot16(fmodf(z / CLOUD_PIXEL, 128.0f));

    const float day = dayFactor();
    glBindTexture(0, s_clouds);
    glPolyFmt(POLY_ALPHA(24) | POLY_CULL_NONE | POLY_ID(2));
    glColor(RGB15((int)(5 + 26 * day), (int)(5 + 26 * day), (int)(8 + 23 * day)));
    glPushMatrix();
    glTranslatef32(floattof32(x), floattof32(eyeY), floattof32(z));
    glScalef32(inttof32(8), inttof32(8), inttof32(8));
    glBegin(GL_QUADS);
    for (int i = 0; i < 8; i++)
        for (int k = 0; k < 8; k++) {
            static const int corner[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
            for (const auto& c : corner) {
                const int a = i + c[0], b = k + c[1];
                glTexCoord2t16((t16)(u0 + offset[a]), (t16)(v0 + offset[b]));
                glVertex3v16(position[a][b][0], position[a][b][1], position[a][b][2]);
            }
        }
    glEnd();
    glPopMatrix(1);
}

} // namespace

void skyInit(const uint8_t* data) {
    vramSetBankF(VRAM_F_TEX_PALETTE);
    s_sun = uploadBody((const u16*)data);
    s_moon = uploadBody((const u16*)(data + 32 * 32 * 2));
    s_clouds = uploadClouds(data + 32 * 32 * 2 * 2);
}

void skyDraw(float x, float eyeY, float z, uint32_t drift) {
    const float angle = daytimeNow() * (6.2831853f / DAY_LENGTH);
    const float c = cosf(angle), s = sinf(angle);

    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE);          // sem neblina
    glColor(RGB15(31, 31, 31));
    body(s_sun, x, eyeY, z, c, s, 11.0f);                // tamanhos da Beta
    body(s_moon, x, eyeY, z, -c, -s, 7.4f);
    if (!g_fastGraphics) clouds(x, eyeY, z, drift);

    glColor(RGB15(31, 31, 31));
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
    renderBindAtlas();
}
