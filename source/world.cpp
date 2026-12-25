#include <nds.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "world.h"
#include "render.h"
#include "biome.h"

namespace {

const int R = WORLD_LOAD_RADIUS;
const int WINDOW = 2 * R + 1;
const int SLOT_COUNT = WINDOW * WINDOW;

enum SlotState : uint8_t { SLOT_EMPTY = 0, SLOT_GENERATING, SLOT_READY };

struct Slot {
    int cx, cz;
    uint8_t state;
    bool meshed;                       // dentro do raio de malha
    bool dirty[MESH_BAND_COUNT];       // faixas que precisam ser remontadas
    ChunkMesh mesh;
    uint8_t blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE];
};

// Mapeamento toroidal: dentro de qualquer janela WINDOW x WINDOW cada (cx, cz)
// cai em um slot diferente, então achar um chunk é O(1) e "descarregar" é só
// reaproveitar o slot quando um chunk novo entra na janela.
Slot s_slots[SLOT_COUNT];

inline int chunkOf(int v) { return v >> 4; }       // floor(v / 16), também para negativos
inline int localOf(int v) { return v & 15; }

inline int slotIndex(int cx, int cz) {
    int sx = cx % WINDOW; if (sx < 0) sx += WINDOW;
    int sz = cz % WINDOW; if (sz < 0) sz += WINDOW;
    return sz * WINDOW + sx;
}

Slot* findReady(int cx, int cz) {
    Slot& s = s_slots[slotIndex(cx, cz)];
    return (s.state == SLOT_READY && s.cx == cx && s.cz == cz) ? &s : nullptr;
}

inline int absInt(int v) { return v < 0 ? -v : v; }
inline int cheb(int dx, int dz) { dx = absInt(dx); dz = absInt(dz); return dx > dz ? dx : dz; }

// Cantos da janela não precisam existir: a malha só olha vizinhos em cruz.
bool inWindow(int dx, int dz) {
    if (cheb(dx, dz) > R) return false;
    if (absInt(dx) == R && absInt(dz) == R) return false;
    return true;
}

// ---------------------------------------------------------------------------
// Registro de edições (sobrevive ao chunk ser descarregado)
// ---------------------------------------------------------------------------

struct Edit { int32_t x, z; uint8_t y, block; };
const int EDIT_CAPACITY = 2048;
Edit s_edits[EDIT_CAPACITY];
int s_editCount = 0;
int s_editNext = 0;

void recordEdit(int x, int y, int z, uint8_t block) {
    for (int i = 0; i < s_editCount; i++) {
        if (s_edits[i].x == x && s_edits[i].z == z && s_edits[i].y == y) {
            s_edits[i].block = block;
            return;
        }
    }
    Edit e = { x, z, (uint8_t)y, block };
    if (s_editCount < EDIT_CAPACITY) {
        s_edits[s_editCount++] = e;
    } else {
        s_edits[s_editNext] = e;               // cheio: sobrescreve a mais antiga
        s_editNext = (s_editNext + 1) % EDIT_CAPACITY;
    }
}

void applyEdits(Slot& s) {
    for (int i = 0; i < s_editCount; i++) {
        const Edit& e = s_edits[i];
        if (chunkOf(e.x) == s.cx && chunkOf(e.z) == s.cz)
            s.blocks[localOf(e.x)][e.y][localOf(e.z)] = e.block;
    }
}

// ---------------------------------------------------------------------------
// Malha
// ---------------------------------------------------------------------------

void releaseMesh(Slot& s) {
    meshFree(s.mesh);
    s.meshed = false;
    for (int b = 0; b < MESH_BAND_COUNT; b++) s.dirty[b] = false;
}

void markAllDirty(Slot& s) {
    for (int b = 0; b < MESH_BAND_COUNT; b++) s.dirty[b] = true;
}

void markBandsAround(Slot& s, int y) {
    for (int ay = y - 1; ay <= y + 1; ay++) {
        if (ay < 0 || ay >= CHUNK_HEIGHT) continue;
        s.dirty[ay / MESH_BAND_HEIGHT] = true;
    }
}

// Um chunk acabou de ficar pronto: vizinhos que já têm malha escondiam a face da
// borda (vizinho inexistente). Remonta só as faixas onde isso passa a ser visível.
void notifyNeighbors(const Slot& s) {
    static const int dirs[4][2] = { {-1, 0}, {1, 0}, {0, -1}, {0, 1} };
    for (int d = 0; d < 4; d++) {
        Slot* n = findReady(s.cx + dirs[d][0], s.cz + dirs[d][1]);
        if (!n || !n->meshed) continue;

        for (int y = 0; y < CHUNK_HEIGHT; y++) {
            for (int i = 0; i < CHUNK_SIZE; i++) {
                uint8_t mine, theirs;   // mine = borda do vizinho n, theirs = borda do chunk novo
                if (d == 0)      { mine = n->blocks[CHUNK_SIZE - 1][y][i]; theirs = s.blocks[0][y][i]; }
                else if (d == 1) { mine = n->blocks[0][y][i];              theirs = s.blocks[CHUNK_SIZE - 1][y][i]; }
                else if (d == 2) { mine = n->blocks[i][y][CHUNK_SIZE - 1]; theirs = s.blocks[i][y][0]; }
                else             { mine = n->blocks[i][y][0];              theirs = s.blocks[i][y][CHUNK_SIZE - 1]; }
                if (blockOccludes(mine) && !blockOccludes(theirs)) { n->dirty[y / MESH_BAND_HEIGHT] = true; }
            }
        }
    }
}

void updateMembership(int pcx, int pcz) {
    for (int i = 0; i < SLOT_COUNT; i++) {
        Slot& s = s_slots[i];
        if (s.state != SLOT_READY) continue;

        bool want = cheb(s.cx - pcx, s.cz - pcz) <= WORLD_MESH_RADIUS;
        if (want && !s.meshed) {
            s.meshed = true;
            markAllDirty(s);
        } else if (!want && s.meshed) {
            releaseMesh(s);
        }
    }
}

// Remonta UMA faixa, priorizando o chunk mais perto do jogador e a faixa mais
// perto da altura dele. Retorna false se não havia nada para remontar.
bool rebuildOneBand(int pcx, int pcz, int playerY) {
    Slot* best = nullptr;
    int bestDist = 0x7fffffff;
    for (int i = 0; i < SLOT_COUNT; i++) {
        Slot& s = s_slots[i];
        if (s.state != SLOT_READY || !s.meshed) continue;

        bool any = false;
        for (int b = 0; b < MESH_BAND_COUNT; b++) any = any || s.dirty[b];
        if (!any) continue;

        int dx = s.cx - pcx, dz = s.cz - pcz;
        int dist = dx * dx + dz * dz;
        if (dist < bestDist) { bestDist = dist; best = &s; }
    }
    if (!best) return false;

    int band = -1, bandDist = 0x7fffffff;
    for (int b = 0; b < MESH_BAND_COUNT; b++) {
        if (!best->dirty[b]) continue;
        int d = absInt(b * MESH_BAND_HEIGHT + MESH_BAND_HEIGHT / 2 - playerY);
        if (d < bandDist) { bandDist = d; band = b; }
    }

    ChunkNeighbors nb;
    Slot* n;
    n = findReady(best->cx - 1, best->cz); nb.negX = n ? n->blocks : nullptr;
    n = findReady(best->cx + 1, best->cz); nb.posX = n ? n->blocks : nullptr;
    n = findReady(best->cx, best->cz - 1); nb.negZ = n ? n->blocks : nullptr;
    n = findReady(best->cx, best->cz + 1); nb.posZ = n ? n->blocks : nullptr;

    meshRebuildBand(best->mesh, best->blocks, nb,
                    best->cx * CHUNK_SIZE, best->cz * CHUNK_SIZE, band);
    best->dirty[band] = false;
    return true;
}

// ---------------------------------------------------------------------------
// Geração
// ---------------------------------------------------------------------------

bool s_jobActive = false;
Slot* s_jobSlot = nullptr;

void startJob(int cx, int cz) {
    Slot& s = s_slots[slotIndex(cx, cz)];
    releaseMesh(s);                      // o slot pode estar guardando um chunk que saiu da janela
    s.cx = cx;
    s.cz = cz;
    s.state = SLOT_GENERATING;
    chunkGenBegin(cx, cz, s.blocks);
    s_jobSlot = &s;
    s_jobActive = true;
}

void abortJob() {
    if (s_jobSlot) s_jobSlot->state = SLOT_EMPTY;
    s_jobSlot = nullptr;
    s_jobActive = false;
}

void finishJob() {
    Slot& s = *s_jobSlot;
    applyEdits(s);
    s.state = SLOT_READY;
    s.meshed = false;
    s_jobSlot = nullptr;
    s_jobActive = false;
    notifyNeighbors(s);
}

// Escolhe o chunk que falta mais perto do jogador. Retorna false se a janela está completa.
bool pickMissing(int pcx, int pcz, int& outCx, int& outCz) {
    bool found = false;
    int bestDist = 0x7fffffff;
    for (int dz = -R; dz <= R; dz++) {
        for (int dx = -R; dx <= R; dx++) {
            if (!inWindow(dx, dz)) continue;
            if (findReady(pcx + dx, pcz + dz)) continue;
            int dist = dx * dx + dz * dz;
            if (dist < bestDist) { bestDist = dist; outCx = pcx + dx; outCz = pcz + dz; found = true; }
        }
    }
    return found;
}

inline int playerChunk(float v) { return chunkOf((int)floorf(v)); }

} // namespace

// ===========================================================================
// API pública
// ===========================================================================

void worldInit(uint64_t seed) {
    for (int i = 0; i < SLOT_COUNT; i++) {
        meshFree(s_slots[i].mesh);
        s_slots[i].state = SLOT_EMPTY;
        s_slots[i].meshed = false;
    }
    s_editCount = 0;
    s_editNext = 0;
    s_jobActive = false;
    s_jobSlot = nullptr;
    chunkGenInit(seed);
    biomeInit(seed);
}

void worldPreload(int cx, int cz) {
    startJob(cx, cz);
    while (!chunkGenStep()) {}
    finishJob();
    updateMembership(cx, cz);
    while (rebuildOneBand(cx, cz, CHUNK_HEIGHT / 2)) {}
}

void worldUpdate(float playerX, float playerY, float playerZ) {
    int pcx = playerChunk(playerX);
    int pcz = playerChunk(playerZ);

    updateMembership(pcx, pcz);

    if (s_jobActive && !inWindow(s_jobSlot->cx - pcx, s_jobSlot->cz - pcz)) abortJob();

    // Malha primeiro: é o que o jogador vê (e o que ele acabou de editar).
    if (rebuildOneBand(pcx, pcz, (int)playerY)) return;

    int tcx = 0, tcz = 0;
    if (!s_jobActive) {
        if (!pickMissing(pcx, pcz, tcx, tcz)) return;
        startJob(tcx, tcz);
    }

    int jdist = cheb(s_jobSlot->cx - pcx, s_jobSlot->cz - pcz);
    int steps = (jdist <= 1) ? WORLD_GEN_STEPS_URGENT : WORLD_GEN_STEPS_NORMAL;
    for (int i = 0; i < steps; i++) {
        if (chunkGenStep()) {
            finishJob();
            break;
        }
    }
}

uint8_t worldGetBlock(int x, int y, int z) {
    if (y < 0 || y >= CHUNK_HEIGHT) return 0;
    Slot* s = findReady(chunkOf(x), chunkOf(z));
    return s ? s->blocks[localOf(x)][y][localOf(z)] : 0;
}

bool worldIsLoaded(int x, int z) {
    return findReady(chunkOf(x), chunkOf(z)) != nullptr;
}

bool worldIsSolid(int x, int y, int z) {
    if (y < 0 || y >= CHUNK_HEIGHT) return true;

    Slot* s = findReady(chunkOf(x), chunkOf(z));
    if (!s) return true;

    uint8_t block = s->blocks[localOf(x)][y][localOf(z)];

    // Blocos sem colisão física.
    if (block == BLOCK_AIR || block == BLOCK_COBWEB)
        return false;

    return true;
}

bool worldSetBlock(int x, int y, int z, uint8_t block, bool allowUnloaded) {
    if (y < 0 || y >= CHUNK_HEIGHT) return false;

    int cx = chunkOf(x), cz = chunkOf(z);
    int lx = localOf(x), lz = localOf(z);
    Slot* s = findReady(cx, cz);
    if (!s) {
        if (!allowUnloaded) return false;
        recordEdit(x, y, z, block);
        return true;
    }

    s->blocks[lx][y][lz] = block;
    recordEdit(x, y, z, block);

    if (s->meshed) markBandsAround(*s, y);

    // Bloco na borda: a face do bloco vizinho (no outro chunk) também muda.
    Slot* n;
    if (lx == 0                  && (n = findReady(cx - 1, cz)) && n->meshed) markBandsAround(*n, y);
    if (lx == CHUNK_SIZE - 1     && (n = findReady(cx + 1, cz)) && n->meshed) markBandsAround(*n, y);
    if (lz == 0                  && (n = findReady(cx, cz - 1)) && n->meshed) markBandsAround(*n, y);
    if (lz == CHUNK_SIZE - 1     && (n = findReady(cx, cz + 1)) && n->meshed) markBandsAround(*n, y);
    return true;
}

int worldPendingChunkCount(float playerX, float playerZ) {
    int pcx = playerChunk(playerX), pcz = playerChunk(playerZ);
    int n = 0;
    for (int dz = -R; dz <= R; dz++)
        for (int dx = -R; dx <= R; dx++)
            if (inWindow(dx, dz) && !findReady(pcx + dx, pcz + dz)) n++;
    return n;
}

bool worldGenerating() {
    return s_jobActive;
}

// ---------------------------------------------------------------------------
// Desenho
// ---------------------------------------------------------------------------

namespace {

// O chunk (círculo de raio ~11.4 em torno do centro) toca o campo de visão?
// d = vetor olho -> centro do chunk; f = direção horizontal da câmera.
bool chunkInView(float dx, float dz, float fx, float fz) {
    const float r = 11.4f;
    const float k = 1.15f;                       // tan(~49°): FOV horizontal ~87° + folga
    const float invS = 0.6563f;                  // 1 / sqrt(1 + k*k)

    float dist2 = dx * dx + dz * dz;
    const float nearR = r + 8.0f;                // perto o bastante: sempre desenha (olhando para baixo, etc.)
    if (dist2 <= nearR * nearR) return true;

    float a = dx * fx + dz * fz;                 // distância ao longo da direção da câmera
    float l = fabsf(-dx * fz + dz * fx);         // distância lateral
    if (l <= k * a) return true;                 // centro dentro do cone

    float t = (a + k * l) * invS;
    float distCone = (t < 0.0f) ? sqrtf(dist2) : (l - k * a) * invS;
    return distCone <= r;
}

} // namespace

void worldRender(float playerX, float playerY, float playerZ, float camRotY) {
    const float rad = camRotY * (3.14159265f / 180.0f);
    const float fx = sinf(rad);
    const float fz = -cosf(rad);

    // Candidatos visíveis, ordenados do mais perto para o mais longe: se o limite
    // de polígonos estourar, o que fica de fora é o que está mais longe.
    Slot* order[SLOT_COUNT];
    float orderDist[SLOT_COUNT];
    int count = 0;

    for (int i = 0; i < SLOT_COUNT; i++) {
        Slot& s = s_slots[i];
        if (s.state != SLOT_READY || !s.meshed) continue;

        float dx = s.cx * CHUNK_SIZE + CHUNK_SIZE * 0.5f - playerX;
        float dz = s.cz * CHUNK_SIZE + CHUNK_SIZE * 0.5f - playerZ;
        if (!chunkInView(dx, dz, fx, fz)) continue;

        float dist = dx * dx + dz * dz;
        int j = count++;
        while (j > 0 && orderDist[j - 1] > dist) {
            order[j] = order[j - 1];
            orderDist[j] = orderDist[j - 1];
            j--;
        }
        order[j] = &s;
        orderDist[j] = dist;
    }

    int minY = (int)playerY - 16;
    int maxY = (int)playerY + 16;
    if (minY < 0) minY = 0;
    if (maxY >= CHUNK_HEIGHT) maxY = CHUNK_HEIGHT - 1;
    int minBand = minY / MESH_BAND_HEIGHT;
    int maxBand = maxY / MESH_BAND_HEIGHT;

    for (int i = 0; i < count; i++) {
        Slot* s = order[i];
        if (!meshDraw(s->mesh, s->cx * CHUNK_SIZE, s->cz * CHUNK_SIZE, minBand, maxBand)) break;
    }

    // Crossed Mesh depois de todo o terreno: se faltar polígono, somem as teias antes.
    for (int i = 0; i < count; i++) {
        Slot* s = order[i];
        if (!meshDrawCrossed(s->mesh, s->cx * CHUNK_SIZE, s->cz * CHUNK_SIZE, minBand, maxBand)) break;
    }

    // Restaura o estado dos blocos convencionais (e do que for desenhado depois).
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
}
