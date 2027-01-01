#include <nds.h>
#include <math.h>

#include "player_model.h"
#include "multiplayer.h"
#include "light.h"
#include "world.h"

namespace {

const int SKIN_BYTES = 64 * 32 * 2;
int s_textures[MULTIPLAYER_MAX_PLAYERS + 1];
const uint8_t* s_default = nullptr;
const uint8_t* s_pending[MULTIPLAYER_MAX_PLAYERS + 1];
int s_atlas = 0;

// body = direção do tronco; head/pitch = para onde olha (suavizados).
struct State { bool ready; float x, y, z, body, head, pitch, phase, amount; };
State s_state[MULTIPLAYER_MAX_PLAYERS + 1];

// Posições em meio pixel de skin. 32 pixels = 1,8 bloco, então meio pixel = 115,2 em v16.
inline v16 unit(int half) { return (v16)(half * 1152 / 10); }

struct Part {
    int u, v;          // canto da peça na skin
    int w, h, d;       // tamanho em pixels
    int cx, y0;        // centro em x e base em y, em pixels
    int pivot;         // altura do eixo de giro, em pixels
    int swing;         // +1 / -1 balança com o passo; 0 parada
    bool mirror;       // lado esquerdo usa a textura espelhada do direito
    int grow;          // folga em meio pixel (chapéu)
    bool head;         // gira com o olhar
};

// O boneco olha para +z; a mão direita dele fica em -x.
const Part PARTS[] = {
    { 0,  0, 8,  8, 8,  0, 24, 24,  0, false, 0, true},    // cabeça
    {32,  0, 8,  8, 8,  0, 24, 24,  0, false, 1, true},    // chapéu
    {16, 16, 8, 12, 4,  0, 12, 12,  0, false, 0, false},   // tronco
    {40, 16, 4, 12, 4, -6, 12, 22,  1, false, 0, false},   // braço direito
    {40, 16, 4, 12, 4,  6, 12, 22, -1, true,  0, false},   // braço esquerdo
    { 0, 16, 4, 12, 4, -2,  0, 12, -1, false, 0, false},   // perna direita
    { 0, 16, 4, 12, 4,  2,  0, 12,  1, true,  0, false},   // perna esquerda
};

// Um retângulo: cantos vistos de fora (cima-esq, cima-dir, baixo-dir, baixo-esq).
void face(const int p[4][3], int u, int v, int fw, int fh, bool mirror) {
    const int left = mirror ? u + fw : u, right = mirror ? u : u + fw;
    const int us[4] = {left, right, right, left};
    const int vs[4] = {v, v, v + fh, v + fh};
    for (int i = 0; i < 4; i++) {
        glTexCoord2t16(inttot16(us[i]), inttot16(vs[i]));
        glVertex3v16(unit(p[i][0]), unit(p[i][1]), unit(p[i][2]));
    }
}

void box(const Part& part) {
    const int g = part.grow;
    const int x0 = part.cx * 2 - part.w - g, x1 = part.cx * 2 + part.w + g;
    const int y0 = (part.y0 - part.pivot) * 2 - g, y1 = (part.y0 + part.h - part.pivot) * 2 + g;
    const int z0 = -part.d - g, z1 = part.d + g;
    const int u = part.u, v = part.v, w = part.w, h = part.h, d = part.d;
    const bool m = part.mirror;

    const int front[4][3]  = {{x0, y1, z1}, {x1, y1, z1}, {x1, y0, z1}, {x0, y0, z1}};
    const int back[4][3]   = {{x1, y1, z0}, {x0, y1, z0}, {x0, y0, z0}, {x1, y0, z0}};
    const int right[4][3]  = {{x0, y1, z0}, {x0, y1, z1}, {x0, y0, z1}, {x0, y0, z0}};   // -x
    const int left[4][3]   = {{x1, y1, z1}, {x1, y1, z0}, {x1, y0, z0}, {x1, y0, z1}};   // +x
    const int top[4][3]    = {{x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}};
    const int bottom[4][3] = {{x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}};

    glBegin(GL_QUADS);
    face(front, u + d, v + d, w, h, m);
    face(back, u + d + w + d, v + d, w, h, m);
    face(right, m ? u + d + w : u, v + d, d, h, m);
    face(left, m ? u : u + d + w, v + d, d, h, m);
    face(top, u + d, v, w, d, m);
    face(bottom, u + d + w, v, w, d, m);
    glEnd();
}

inline int angle(float radians) { return (int)(radians * (32768.0f / 6.2831853f)); }

// Ângulo equivalente entre -pi e pi.
inline float wrap(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

// Suaviza o que vem da rede em saltos. Como na Beta, a cabeça segue o olhar e o
// tronco vem atrás: alinha ao andar e nunca fica mais de 50 graus da cabeça.
void animate(State& s, float x, float y, float z, float yaw, float pitch, bool local) {
    if (!s.ready || fabsf(x - s.x) > 8 || fabsf(z - s.z) > 8) {
        s = {true, x, y, z, yaw, yaw, pitch, 0, 0};
        return;
    }
    const float follow = local ? 1.0f : 0.25f, turn = local ? 1.0f : 0.4f;
    const float dx = (x - s.x) * follow, dz = (z - s.z) * follow;
    s.x += dx;
    s.y += (y - s.y) * follow;
    s.z += dz;
    s.head += wrap(yaw - s.head) * turn;
    s.pitch += (pitch - s.pitch) * turn;

    const float moved = sqrtf(dx * dx + dz * dz);
    if (moved > 0.01f) s.body += wrap(s.head - s.body) * 0.2f;
    const float limit = 0.87f;                          // 50 graus
    const float neck = wrap(s.head - s.body);
    if (neck > limit) s.body = s.head - limit;
    else if (neck < -limit) s.body = s.head + limit;

    s.phase += moved * 4.0f;
    const float target = moved > 0.005f ? 1.0f : 0.0f;
    s.amount += (target - s.amount) * 0.15f;
}

} // namespace

void playerModelInit(int atlasTexture, const uint8_t* defaultSkin) {
    s_atlas = atlasTexture;
    s_default = defaultSkin;

    vramSetBankD(VRAM_D_TEXTURE);             // os bancos A e B já estão cheios
    static u16 buffer[64 * 32] __attribute__((aligned(32)));
    const u16* skin = (const u16*)defaultSkin;
    for (int k = 0; k < 64 * 32; k++) buffer[k] = skin[k];
    for (int id = 0; id <= MULTIPLAYER_MAX_PLAYERS; id++) {
        glGenTextures(1, &s_textures[id]);
        glBindTexture(0, s_textures[id]);
        glTexImage2D(0, 0, GL_RGBA, TEXTURE_SIZE_64, TEXTURE_SIZE_32, 0, TEXGEN_TEXCOORD, (u8*)buffer);
    }
    glBindTexture(0, s_atlas);
}

void playerModelSetSkin(int id, const uint8_t* skin) { s_pending[id] = skin ? skin : s_default; }

void playerModelUpload() {
    for (int id = 0; id <= MULTIPLAYER_MAX_PLAYERS; id++) {
        if (!s_pending[id] || !s_textures[id]) continue;
        u16* vram = (u16*)glGetTexturePointer(s_textures[id]);
        vramSetBankD(VRAM_D_LCD);
        const u16* skin = (const u16*)s_pending[id];
        for (int k = 0; k < SKIN_BYTES / 2; k++) vram[k] = skin[k];
        vramSetBankD(VRAM_D_TEXTURE);
        s_pending[id] = nullptr;
    }
}

void playerModelReset(int id) { s_state[id].ready = false; }

void playerModelDraw(int id, float x, float y, float z, float yaw, float pitch, bool local,
                     bool sneaking, int deathTime) {
    if (!s_default) return;
    State& s = s_state[id];
    animate(s, x, y, z, yaw, pitch, local);

    glBindTexture(0, s_textures[id]);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG);
    const int level = worldLight((int)floorf(s.x), (int)floorf(s.y + 1.0f), (int)floorf(s.z));
    const int v = lightShade(level < 0 ? 15 : level);
    glColor(RGB15(v, v, v));

    glPushMatrix();
    glTranslatef32(floattof32(s.x), floattof32(s.y), floattof32(s.z));
    glRotatef32i(angle(s.body), 0, inttof32(1), 0);
    if (deathTime) {                                   // tomba de lado, como os mobs
        const float fall = deathTime >= 12 ? 1.0f : deathTime / 12.0f;
        glRotatef32i((int)(fall * 8192.0f), 0, 0, inttof32(1));
        glColor(RGB15(v, v * 2 / 5, v * 2 / 5));
    }
    const float swing = sinf(s.phase) * s.amount * 0.7f;
    if (sneaking) glTranslatef32(0, -unit(4), 0);          // pose da Beta: tudo 2 px abaixo
    for (const Part& part : PARTS) {
        const bool torso = !part.head && !part.swing;
        const bool leg = part.swing && part.pivot == 12;
        glPushMatrix();
        if (sneaking && torso) {                           // dobra a partir do pescoço
            glTranslatef32(0, unit(48), 0);
            glRotatef32i(angle(0.5f), inttof32(1), 0, 0);
            glTranslatef32(0, -unit(24), 0);
        } else {
            int up = part.pivot * 2, back = 0;
            if (sneaking && leg) { up += 6; back = 8; }
            if (sneaking && part.head) up -= 2;
            glTranslatef32(0, unit(up), -unit(back));      // v16 e f32 têm a mesma escala
        }
        if (part.swing) glRotatef32i(angle(swing * part.swing + (sneaking && !leg ? 0.4f : 0.0f)),
                                     inttof32(1), 0, 0);
        if (part.head) {                                 // cabeça e chapéu
            glRotatef32i(angle(wrap(s.head - s.body)), 0, inttof32(1), 0);
            glRotatef32i(angle(s.pitch * (3.14159265f / 180.0f)), inttof32(1), 0, 0);
        }
        box(part);
        glPopMatrix(1);
    }
    glPopMatrix(1);
}

void playerModelFinish() {
    glColor(RGB15(31, 31, 31));
    glBindTexture(0, s_atlas);
}
