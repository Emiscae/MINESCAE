#include <nds.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "world.h"
#include "water.h"
#include "light.h"
#include "prof.h"
#include <new>
#include "render.h"
#include "biome.h"
#include "multiplayer.h"
#include "hot.h"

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
    OpenMask openMask;
    uint8_t* light;                    // só chunks com malha
    bool lightDirty;
    bool noLight;                      // faltou memória: desenha claro
    BlockData blocks;                  // buffer do conjunto abaixo (32 KB)
};

// Mapeamento toroidal: dentro de qualquer janela WINDOW x WINDOW cada (cx, cz)
// cai em um slot diferente, então achar um chunk é O(1) e "descarregar" é só
// reaproveitar o slot quando um chunk novo entra na janela.
Slot s_slots[SLOT_COUNT];

// A janela nunca usa os 4 cantos, então há 4 buffers de blocos a menos que slots.
const int BUFFER_COUNT = SLOT_COUNT - 4;
uint8_t s_buffers[BUFFER_COUNT][CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE];
int s_buffersUsed = 0;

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
// Registro de edições com hash de 256 buckets (reaproveita os 2 bytes de padding)
// ---------------------------------------------------------------------------

struct Edit { int32_t x, z; uint8_t y, block; int16_t next; };
const int EDIT_CAPACITY = 6144;        // a água corrente gera muitas edições
const int EDIT_BUCKETS = 256;
Edit s_edits[EDIT_CAPACITY];
int16_t s_bucketHead[EDIT_BUCKETS];
int s_editCount = 0;
int s_editNext = 0;

inline int editBucket(int cx, int cz) {
    return (int)((((uint32_t)cx * 31u) ^ ((uint32_t)cz * 17u)) & (EDIT_BUCKETS - 1));
}

void unlinkEdit(int idx) {
    const int b = editBucket(chunkOf(s_edits[idx].x), chunkOf(s_edits[idx].z));
    int prev = -1;
    for (int cur = s_bucketHead[b]; cur >= 0; cur = s_edits[cur].next) {
        if (cur == idx) {
            if (prev < 0) s_bucketHead[b] = s_edits[cur].next;
            else s_edits[prev].next = s_edits[cur].next;
            return;
        }
        prev = cur;
    }
}

void recordEdit(int x, int y, int z, uint8_t block) {
    const int b = editBucket(chunkOf(x), chunkOf(z));
    for (int i = s_bucketHead[b]; i >= 0; i = s_edits[i].next) {
        if (s_edits[i].x == x && s_edits[i].z == z && s_edits[i].y == y) {
            s_edits[i].block = block;
            return;
        }
    }
    int idx;
    if (s_editCount < EDIT_CAPACITY) {
        idx = s_editCount++;
    } else {
        idx = s_editNext;
        s_editNext = (s_editNext + 1) % EDIT_CAPACITY;
        unlinkEdit(idx);               // cheio: remove a ligação antiga antes de sobrescrever
    }
    s_edits[idx] = { x, z, (uint8_t)y, block, s_bucketHead[b] };
    s_bucketHead[b] = (int16_t)idx;
}

// ---------------------------------------------------------------------------
// Filas dos líquidos (offline). Atraso fixo, então a ordem de chegada é a de execução.
// ---------------------------------------------------------------------------
struct LiquidCell { int32_t x, z; int32_t y; uint32_t due; };
const int LIQUID_QUEUE = 1024;
struct LiquidQueue {
    uint32_t delay;                       // em vblanks
    LiquidCell cells[LIQUID_QUEUE];
    int head, count;
};
LiquidQueue s_waterQueue = { 15 };        // 0,25 s
LiquidQueue s_lavaQueue = { 90 };         // 1,5 s
uint32_t s_liquidNow = 0;

void scheduleLiquid(LiquidQueue& q, int x, int y, int z) {
    if (y < 0 || y >= CHUNK_HEIGHT || q.count == LIQUID_QUEUE) return;
    for (int i = 0; i < q.count; i++) {
        const LiquidCell& c = q.cells[(q.head + i) & (LIQUID_QUEUE - 1)];
        if (c.x == x && c.y == y && c.z == z) return;
    }
    LiquidCell c = { x, z, y, s_liquidNow + q.delay };
    q.cells[(q.head + q.count++) & (LIQUID_QUEUE - 1)] = c;
}

void applyEdits(Slot& s) {
    const int b = editBucket(s.cx, s.cz);
    for (int i = s_bucketHead[b]; i >= 0; i = s_edits[i].next) {
        const Edit& e = s_edits[i];
        if (chunkOf(e.x) == s.cx && chunkOf(e.z) == s.cz)
            s.blocks[localOf(e.x)][e.y][localOf(e.z)] = e.block;
    }
}

// ---------------------------------------------------------------------------
// Malha
// ---------------------------------------------------------------------------

// Cálculo de luz em andamento (um por vez).
Slot* s_lightSlot = nullptr;
// Faixa sendo montada, um quadrante por vez.
Slot* s_meshSlot = nullptr;
int s_meshBand = 0, s_meshQuadrant = 0;

void releaseMesh(Slot& s) {
    meshFree(s.mesh);
    if (s_meshSlot == &s) s_meshSlot = nullptr;
    if (s_lightSlot == &s) s_lightSlot = nullptr;   // cancela o cálculo
    delete[] s.light;
    s.noLight = false;
    s.light = nullptr;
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
            const int band = y / MESH_BAND_HEIGHT;
            // Se a faixa já está suja, pula direto para a próxima.
            if (n->dirty[band]) { y = (band + 1) * MESH_BAND_HEIGHT - 1; continue; }
            for (int i = 0; i < CHUNK_SIZE; i++) {
                uint8_t mine, theirs;   // mine = borda do vizinho n, theirs = borda do chunk novo
                if (d == 0)      { mine = n->blocks[CHUNK_SIZE - 1][y][i]; theirs = s.blocks[0][y][i]; }
                else if (d == 1) { mine = n->blocks[0][y][i];              theirs = s.blocks[CHUNK_SIZE - 1][y][i]; }
                else if (d == 2) { mine = n->blocks[i][y][CHUNK_SIZE - 1]; theirs = s.blocks[i][y][0]; }
                else             { mine = n->blocks[i][y][0];              theirs = s.blocks[i][y][CHUNK_SIZE - 1]; }
                if ((blockOccludes(mine) || blockIsLiquid(mine)) && !blockOccludes(theirs)) {
                    n->dirty[band] = true;
                    y = (band + 1) * MESH_BAND_HEIGHT - 1;
                    break;
                }
            }
        }
    }
}

// Só as faixas perto da altura do jogador ocupam memória: cavernas muito acima ou
// abaixo dele não têm malha. A folga evita remontar a cada pulo.
inline bool bandWanted(int band, int playerY) {
    const int lo = (playerY - 16) / MESH_BAND_HEIGHT, hi = (playerY + 16) / MESH_BAND_HEIGHT;
    return band >= lo - 1 && band <= hi + 1;
}

// Libera as faixas que ficaram longe; elas voltam a ser montadas se o jogador se aproximar.
void trimBands(int playerY) {
    for (int i = 0; i < SLOT_COUNT; i++) {
        Slot& s = s_slots[i];
        if (s.state != SLOT_READY || !s.meshed) continue;
        for (int b = 0; b < MESH_BAND_COUNT; b++) {
            if (bandWanted(b, playerY) || s.dirty[b]) continue;
            meshFreeBand(s.mesh, b);
            s.dirty[b] = true;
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
            s.lightDirty = true;
            markAllDirty(s);
        } else if (!want && s.meshed) {
            releaseMesh(s);
        }
    }
}

// Debaixo da terra, as paredes de caverna passam a fazer parte da malha.
bool s_underground = false;
int s_outsideFrames = 0;

void updateUnderground(int x, int y, int z) {
    if (!CAVE_CULLING) return;               // tudo já é desenhado
    Slot* s = findReady(chunkOf(x), chunkOf(z));
    if (!s || y < 0 || y >= CHUNK_HEIGHT) return;
    const bool open = (s->openMask.open[localOf(x)][y] >> localOf(z)) & 1;
    bool change = false;
    if (!open) {
        s_outsideFrames = 0;
        change = !s_underground;
    } else if (s_underground && ++s_outsideFrames > 90) {      // evita alternar na entrada
        change = true;
    }
    if (!change) return;
    s_underground = !s_underground;
    for (int i = 0; i < SLOT_COUNT; i++)
        if (s_slots[i].state == SLOT_READY && s_slots[i].meshed) markAllDirty(s_slots[i]);
}

const int SIDES[4][2] = { {-1, 0}, {1, 0}, {0, -1}, {0, 1} };

// Publicação do resultado, também em fatias.
Slot* s_lastLit = nullptr;
int s_publish = -1;                 // próximo byte a copiar; -1 = ainda calculando
bool s_publishFirst;
uint32_t s_edge[4], s_changed;
int s_channel = 0;      // um bit por faixa

// Escolhe o próximo chunk: primeiro os sem luz, depois o mais perto. O último
// calculado só repete se não houver outro (água correndo não monopoliza).
Slot* pickLight(int pcx, int pcz) {
    Slot* best = nullptr;
    int bestScore = 0x7fffffff;
    for (int i = 0; i < SLOT_COUNT; i++) {
        Slot& s = s_slots[i];
        if (s.state != SLOT_READY || !s.meshed || !s.lightDirty) continue;
        const int dx = s.cx - pcx, dz = s.cz - pcz;
        const int score = dx * dx + dz * dz + (s.light ? 1000 : 0) + (&s == s_lastLit ? 10000 : 0);
        if (score < bestScore) { bestScore = score; best = &s; }
    }
    return best;
}

// Prepara um canal (0 = céu, 1 = blocos) do chunk em s_lightSlot.
void beginChannel(int channel) {
    const Slot& s = *s_lightSlot;
    const uint8_t* sides[4];
    for (int d = 0; d < 4; d++) {
        Slot* n = findReady(s.cx + SIDES[d][0], s.cz + SIDES[d][1]);
        sides[d] = n && n->light ? n->light + channel * LIGHT_BYTES : nullptr;
    }
    lightBegin(s.blocks, sides, channel == 0);
    s_channel = channel;
    s_publish = -1;
}

bool startLight(int pcx, int pcz) {
    Slot* s = pickLight(pcx, pcz);
    if (!s) return false;
    s->lightDirty = false;          // mudanças durante o cálculo pedem outro
    s_lightSlot = s;
    beginChannel(0);
    return true;
}

// Um passo curto. Ao terminar, marca o que precisa ser remontado.
void lightJobStep() {
    Slot& s = *s_lightSlot;
    if (s_publish < 0) {
        if (!lightStep()) return;
        if (s_channel == 0) {
            s_publishFirst = !s.light;
            if (s_publishFirst) s.light = new (std::nothrow) uint8_t[LIGHT_TOTAL]();
            if (!s.light) { s.noLight = true; s_lastLit = &s; s_lightSlot = nullptr; return; }
            s_changed = 0;
            for (int d = 0; d < 4; d++) s_edge[d] = s_publishFirst ? 0xffffffffu : 0;
        }
        s_publish = 0;
        return;
    }

    uint8_t* light = s.light + s_channel * LIGHT_BYTES;
    const uint8_t* work = lightResult();
    const int end = (s_publish + 256 < LIGHT_BYTES) ? (s_publish + 256) : LIGHT_BYTES;
    if (s_publishFirst) {
        const uint8_t* src = work + (s_publish << 1);
        for (int i = s_publish; i < end; i++, src += 2)
            light[i] = (uint8_t)(src[0] | (src[1] << 4));
    } else {
        for (int i = s_publish; i < end; i++) {
            const uint8_t value = (uint8_t)(work[2 * i] | (work[2 * i + 1] << 4));
            if (value == light[i]) continue;
            const int x = i >> 10, y = (i >> 3) & 127, z = (i & 7) * 2;
            const uint32_t bit = 1u << (y / MESH_BAND_HEIGHT);
            s_changed |= bit;
            if ((y % MESH_BAND_HEIGHT) == 0 && y > 0) s_changed |= bit >> 1;
            if ((y % MESH_BAND_HEIGHT) == MESH_BAND_HEIGHT - 1) s_changed |= bit << 1;
            if (x == 0) s_edge[0] |= bit;
            if (x == 15) s_edge[1] |= bit;
            if (z == 0 && (value & 15) != (light[i] & 15)) s_edge[2] |= bit;
            if (z == 14 && (value >> 4) != (light[i] >> 4)) s_edge[3] |= bit;
            light[i] = value;
        }
    }
    s_publish = end;
    if (s_publish < LIGHT_BYTES) return;
    if (s_channel == 0) { beginChannel(1); return; }

    for (int b = 0; b < MESH_BAND_COUNT; b++)
        if (s_publishFirst || (s_changed & (1u << b))) s.dirty[b] = true;
    // O vizinho usa essa borda nas faces e na própria luz.
    for (int d = 0; d < 4; d++) {
        if (!s_edge[d]) continue;
        Slot* n = findReady(s.cx + SIDES[d][0], s.cz + SIDES[d][1]);
        if (!n || !n->meshed) continue;
        for (int b = 0; b < MESH_BAND_COUNT; b++)
            if (s_edge[d] & (1u << b)) n->dirty[b] = true;
        if (n->light) n->lightDirty = true;
    }
    s_lastLit = &s;
    s_lightSlot = nullptr;
}

// Trabalha na luz até gastar o orçamento (em ticks). Retorna false se não havia nada.
bool lightWork(int pcx, int pcz, uint32_t budget) {
    const uint32_t start = profNow();
    if (!s_lightSlot) {                                  // preparar já é um frame
        const bool started = startLight(pcx, pcz);
        profAdd(PROF_LIGHT, start);
        return started;
    }
    while (s_lightSlot && profNow() - start < budget) lightJobStep();
    profAdd(PROF_LIGHT, start);
    return true;
}

bool rebuildOneBand(int pcx, int pcz, int playerY) {
    // Termina a faixa começada antes de escolher outra.
    if (s_meshSlot && (s_meshSlot->state != SLOT_READY || !s_meshSlot->meshed ||
                       !bandWanted(s_meshBand, playerY)))
        s_meshSlot = nullptr;
    if (!s_meshSlot) {
        Slot* best = nullptr;
        int bestDist = 0x7fffffff;
        for (int i = 0; i < SLOT_COUNT; i++) {
            Slot& s = s_slots[i];
            if (s.state != SLOT_READY || !s.meshed) continue;

            if (!s.light && !s.noLight) continue;       // ainda sem a primeira luz
            bool any = false;
            for (int b = 0; b < MESH_BAND_COUNT; b++) any = any || (s.dirty[b] && bandWanted(b, playerY));
            if (!any) continue;

            int dx = s.cx - pcx, dz = s.cz - pcz;
            int dist = dx * dx + dz * dz;
            if (dist < bestDist) { bestDist = dist; best = &s; }
        }
        if (!best) return false;

        int band = -1, bandDist = 0x7fffffff;
        for (int b = 0; b < MESH_BAND_COUNT; b++) {
            if (!best->dirty[b] || !bandWanted(b, playerY)) continue;
            int d = absInt(b * MESH_BAND_HEIGHT + MESH_BAND_HEIGHT / 2 - playerY);
            if (d < bandDist) { bandDist = d; band = b; }
        }

        s_meshSlot = best;
        s_meshBand = band;
        s_meshQuadrant = 0;
        best->dirty[band] = false;          // mudanças durante a montagem pedem outra
    }
    Slot* best = s_meshSlot;
    Slot* n;

    ChunkNeighbors nb;
    n = findReady(best->cx - 1, best->cz); nb.negX = n ? n->blocks : nullptr;
    n = findReady(best->cx + 1, best->cz); nb.posX = n ? n->blocks : nullptr;
    n = findReady(best->cx, best->cz - 1); nb.negZ = n ? n->blocks : nullptr;
    n = findReady(best->cx, best->cz + 1); nb.posZ = n ? n->blocks : nullptr;
    for (int d = 0; d < 4; d++) {
        n = findReady(best->cx + ((d & 1) ? 1 : -1), best->cz + ((d & 2) ? 1 : -1));
        nb.diag[d] = n ? n->blocks : nullptr;
    }

    static const int dirs[4][2] = { {-1, 0}, {1, 0}, {0, -1}, {0, 1} };
    nb.own = (!CAVE_CULLING || s_underground) ? nullptr : &best->openMask;
    nb.light = best->light;
    for (int d = 0; d < 4; d++) {
        n = findReady(best->cx + SIDES[d][0], best->cz + SIDES[d][1]);
        nb.sideLight[d] = n ? n->light : nullptr;
    }
    for (int d = 0; d < 4; d++) {
        n = findReady(best->cx + dirs[d][0], best->cz + dirs[d][1]);
        nb.side[d] = n ? &n->openMask : nullptr;
    }

    meshRebuildBand(best->mesh, best->blocks, nb,
                    best->cx * CHUNK_SIZE, best->cz * CHUNK_SIZE, s_meshBand, s_meshQuadrant);
    if (++s_meshQuadrant >= MESH_QUADRANTS) s_meshSlot = nullptr;
    return true;
}

// ---------------------------------------------------------------------------
// Geração
// ---------------------------------------------------------------------------

bool s_jobActive = false;
Slot* s_jobSlot = nullptr;
bool s_serverChunks = false;
bool s_jobServerWaiting = false;

// Buffer de blocos para um slot que ainda não tem. Acabando os livres, toma o de um
// slot vazio ou de um chunk fora da janela do jogador em (pcx, pcz).
BlockData takeBuffer(int pcx, int pcz) {
    if (s_buffersUsed < BUFFER_COUNT) return s_buffers[s_buffersUsed++];
    for (int i = 0; i < SLOT_COUNT; i++) {
        Slot& s = s_slots[i];
        if (!s.blocks || (s.state == SLOT_READY && inWindow(s.cx - pcx, s.cz - pcz))) continue;
        releaseMesh(s);
        s.state = SLOT_EMPTY;
        BlockData blocks = s.blocks;
        s.blocks = nullptr;
        return blocks;
    }
    return nullptr;
}

void startJob(int cx, int cz, int pcx, int pcz) {
    Slot& s = s_slots[slotIndex(cx, cz)];
    releaseMesh(s);                      // o slot pode estar guardando um chunk que saiu da janela
    s.state = SLOT_EMPTY;
    if (!s.blocks) s.blocks = takeBuffer(pcx, pcz);
    if (!s.blocks) return;
    s.cx = cx;
    s.cz = cz;
    s.state = SLOT_GENERATING;
    s_jobServerWaiting = s_serverChunks;
    if (s_serverChunks) {
        if (!multiplayerRequestChunk(cx, cz)) {   // sem conexão: o slot fica vazio
            s.state = SLOT_EMPTY;
            s_jobServerWaiting = false;
            return;
        }
    } else {
        chunkGenBegin(cx, cz, s.blocks);
    }
    s_jobSlot = &s;
    s_jobActive = true;
}

void abortJob() {
    if (s_jobSlot) s_jobSlot->state = SLOT_EMPTY;
    s_jobSlot = nullptr;
    s_jobActive = false;
    s_jobServerWaiting = false;
}

void finishJob() {
    Slot& s = *s_jobSlot;
    applyEdits(s);
    meshComputeOpen(s.blocks, s.openMask);
    s.state = SLOT_READY;
    s.meshed = false;
    s_jobSlot = nullptr;
    s_jobActive = false;
    s_jobServerWaiting = false;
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

void worldInit(uint64_t seed, bool serverChunks) {
    s_waterQueue.head = s_waterQueue.count = 0;
    s_lavaQueue.head = s_lavaQueue.count = 0;
    for (int i = 0; i < SLOT_COUNT; i++) {
        releaseMesh(s_slots[i]);
        s_slots[i].state = SLOT_EMPTY;
        s_slots[i].meshed = false;
    }
    s_editCount = 0;
    s_editNext = 0;
    memset(s_bucketHead, 0xFF, sizeof(s_bucketHead));
    s_jobActive = false;
    s_jobSlot = nullptr;
    s_jobServerWaiting = false;
    s_underground = false;
    s_serverChunks = serverChunks;
    chunkGenInit(seed);   // já chama noiseInit(), initSinLut() e biomeInit(seed)
}

bool worldConnectionLost() {
    return s_serverChunks && !multiplayerTransportOpen();
}

void worldSetSkyDarkness(int darkness) {
    if (darkness == g_skyDarkness) return;
    g_skyDarkness = darkness;
    // As cores estão nas listas: remonta tudo, uma faixa por vez.
    for (int i = 0; i < SLOT_COUNT; i++)
        if (s_slots[i].state == SLOT_READY && s_slots[i].meshed) markAllDirty(s_slots[i]);
}

int worldLight(int x, int y, int z) {
    if (y >= CHUNK_HEIGHT) return 15 - g_skyDarkness;
    const Slot* s = findReady(x >> 4, z >> 4);
    if (!s || !s->light || y < 0) return -1;
    return lightGet(s->light, x & 15, y, z & 15);
}

bool worldPreload(int cx, int cz, int playerY, void (*progress)(int done, int total)) {
    if (s_jobActive) abortJob();          // não sobrepõe uma geração em andamento
    int total = 0, done = 0;
    for (int dz = -R; dz <= R; dz++)
        for (int dx = -R; dx <= R; dx++) {
            if (!inWindow(dx, dz)) continue;
            total++;
            if (findReady(cx + dx, cz + dz)) done++;
        }

    int tcx = 0, tcz = 0;
    while (pickMissing(cx, cz, tcx, tcz)) {
        if (progress) progress(done, total);
        startJob(tcx, tcz, cx, cz);
        while (s_jobActive) {
            if (s_jobServerWaiting) {
                multiplayerUpdate(0.0f, 0.0f, 0.0f);
                if (multiplayerTakeChunk(tcx, tcz, &s_jobSlot->blocks[0][0][0])) {
                    finishJob();
                } else if (!multiplayerTransportOpen()) {
                    abortJob();
                } else {
                    swiWaitForVBlank();
                }
            } else if (chunkGenStep()) {
                finishJob();
            }
        }
        if (!findReady(tcx, tcz)) return false;
        done++;
    }
    if (progress) progress(done, total);

    updateMembership(cx, cz);
    while (lightWork(cx, cz, 0xffffffffu)) {}          // no início pode bloquear
    while (rebuildOneBand(cx, cz, playerY)) {}
    return true;
}

void worldUpdate(float playerX, float playerY, float playerZ) {
    int pcx = playerChunk(playerX);
    int pcz = playerChunk(playerZ);

    updateMembership(pcx, pcz);
    trimBands((int)playerY);
    updateUnderground((int)floorf(playerX), (int)(playerY + 1.62f), (int)floorf(playerZ));

    if (s_jobActive && s_jobServerWaiting) {
        if (multiplayerTakeChunk(s_jobSlot->cx, s_jobSlot->cz, &s_jobSlot->blocks[0][0][0])) {
            finishJob();
        } else if (!multiplayerTransportOpen()) {
            abortJob();
        }
    }

    // Um pedido já enviado ao servidor não é cancelado: os dados ainda vão chegar.
    if (s_jobActive && !s_jobServerWaiting && !inWindow(s_jobSlot->cx - pcx, s_jobSlot->cz - pcz)) abortJob();

    // Malha primeiro, mas sem paralisar a geração quando luz+malha gastaram pouco do frame.
    const uint32_t msTicks = (uint32_t)(BUS_CLOCK / 1000);
    const uint32_t updateStart = profNow();
    lightWork(pcx, pcz, msTicks * WORLD_LIGHT_MS);
    const uint32_t meshStart = profNow();
    bool built = false;
    while (rebuildOneBand(pcx, pcz, (int)playerY)) {
        built = true;
        if (profNow() - meshStart >= msTicks * WORLD_MESH_MS) break;
    }
    profAdd(PROF_MESH, meshStart);

    const uint32_t spent = profNow() - updateStart;
    if (built && spent >= msTicks * 6) return;

    int tcx = 0, tcz = 0;
    if (!s_jobActive) {
        if (!pickMissing(pcx, pcz, tcx, tcz)) return;
        startJob(tcx, tcz, pcx, pcz);
    }
    // No multiplayer não há o que gerar aqui: é só esperar o servidor.
    if (!s_jobActive || s_jobServerWaiting) return;

    int jdist = cheb(s_jobSlot->cx - pcx, s_jobSlot->cz - pcz);
    uint32_t budget = msTicks * ((jdist <= 1) ? WORLD_GEN_MS_URGENT : WORLD_GEN_MS_NORMAL);
    if (built) {
        const uint32_t room = (msTicks * 6 > spent) ? (msTicks * 6 - spent) : 0;
        if (room < budget) budget = room;
        if (budget == 0) return;
    }
    const uint32_t genStart = profNow();
    do {
        const int stage = chunkGenStage();
        const uint32_t stepStart = profNow();
        const bool finished = chunkGenStep();
        profGenStep(stage, stepStart);
        if (finished) {
            finishJob();
            break;
        }
    } while (profNow() - genStart < budget);
    profAdd(PROF_GEN, genStart);
}

IN_ITCM uint8_t worldGetBlock(int x, int y, int z) {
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

    return !blockIsPassable(s->blocks[localOf(x)][y][localOf(z)]);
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

    const uint8_t previous = s->blocks[lx][y][lz];
    s->blocks[lx][y][lz] = block;
    recordEdit(x, y, z, block);

    if (!s_serverChunks) {
        static const int8_t near[7][3] = { {0,0,0}, {-1,0,0}, {1,0,0}, {0,-1,0}, {0,1,0}, {0,0,-1}, {0,0,1} };
        if (lx > 0 && lx < CHUNK_SIZE - 1 && lz > 0 && lz < CHUNK_SIZE - 1 &&
            y > 0 && y < CHUNK_HEIGHT - 1) {
            for (int i = 0; i < 7; i++) {
                const uint8_t b = s->blocks[lx + near[i][0]][y + near[i][1]][lz + near[i][2]];
                if (blockIsWater(b)) scheduleLiquid(s_waterQueue, x + near[i][0], y + near[i][1], z + near[i][2]);
                else if (blockIsLava(b)) scheduleLiquid(s_lavaQueue, x + near[i][0], y + near[i][1], z + near[i][2]);
            }
        } else {
            for (int i = 0; i < 7; i++) {
                const int ax = x + near[i][0], ay = y + near[i][1], az = z + near[i][2];
                const uint8_t b = worldGetBlock(ax, ay, az);
                if (blockIsWater(b)) scheduleLiquid(s_waterQueue, ax, ay, az);
                else if (blockIsLava(b)) scheduleLiquid(s_lavaQueue, ax, ay, az);
            }
        }
    }

    if (s->meshed) markBandsAround(*s, y);
    if (s->meshed && (blockOpacity(previous) != blockOpacity(block) ||
                      blockEmission(previous) != blockEmission(block)))
        s->lightDirty = true;

    if (blockOccludes(previous) != blockOccludes(block)) {
        // Abrir ou fechar um buraco muda o que se vê de fora: remonta as faixas afetadas.
        static OpenMask old;
        old = s->openMask;
        meshComputeOpen(s->blocks, s->openMask);
        if (s->meshed)
            for (int ay = 0; ay < CHUNK_HEIGHT; ay++)
                for (int ax = 0; ax < CHUNK_SIZE; ax++)
                    if (old.open[ax][ay] != s->openMask.open[ax][ay]) s->dirty[ay / MESH_BAND_HEIGHT] = true;
    }

    if (block == AIR && y + 1 < CHUNK_HEIGHT) {
        // Quebrou o apoio: plantas, neve, tochas etc. caem junto; porta sai inteira.
        const uint8_t above = s->blocks[lx][y + 1][lz];
        const bool doorBottom = previous == WOOD_DOOR || previous == IRON_DOOR;
        if (blockIsPlant(above) || blockIsAttachment(above) || above == SNOW_LAYER ||
            (doorBottom && above == previous + 1))
            worldSetBlock(x, y + 1, z, AIR);
        if ((previous == WOOD_DOOR_TOP || previous == IRON_DOOR_TOP) && y > 0 &&
            s->blocks[lx][y - 1][lz] == previous - 1)
            worldSetBlock(x, y - 1, z, AIR);
    }

    // Bloco na borda: a face do bloco vizinho (no outro chunk) também muda.
    Slot* n;
    if ((lx == 0 || lx == CHUNK_SIZE - 1) && (lz == 0 || lz == CHUNK_SIZE - 1) &&    // canto: diagonal
        (n = findReady(cx + (lx ? 1 : -1), cz + (lz ? 1 : -1))) && n->meshed) markBandsAround(*n, y);
    if (lx == 0                  && (n = findReady(cx - 1, cz)) && n->meshed) markBandsAround(*n, y);
    if (lx == CHUNK_SIZE - 1     && (n = findReady(cx + 1, cz)) && n->meshed) markBandsAround(*n, y);
    if (lz == 0                  && (n = findReady(cx, cz - 1)) && n->meshed) markBandsAround(*n, y);
    if (lz == CHUNK_SIZE - 1     && (n = findReady(cx, cz + 1)) && n->meshed) markBandsAround(*n, y);
    return true;
}

static int waterGet(int x, int y, int z) {
    if (y < 0 || y >= CHUNK_HEIGHT || !worldIsLoaded(x, z)) return -1;
    return worldGetBlock(x, y, z);
}
static void waterSet(int x, int y, int z, int block) { worldSetBlock(x, y, z, (uint8_t)block); }

static void runLiquidQueue(LiquidQueue& q, uint32_t now, uint32_t start) {
    while (q.count && profNow() - start < (BUS_CLOCK / 1000) * WORLD_LIQUID_MS) {
        const LiquidCell c = q.cells[q.head];
        if ((int32_t)(now - c.due) < 0) break;
        q.head = (q.head + 1) & (LIQUID_QUEUE - 1);
        q.count--;
        waterTick(c.x, c.y, c.z, waterGet, waterSet);
    }
}

void worldTickWater(uint32_t vblanks) {
    s_liquidNow = vblanks;
    if (s_serverChunks) return;
    const uint32_t start = profNow();
    runLiquidQueue(s_waterQueue, vblanks, start);
    runLiquidQueue(s_lavaQueue, vblanks, start);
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

void worldRender(float playerX, float playerY, float playerZ, float camRotX, float camRotY) {
    const float radX = camRotX * (3.14159265f / 180.0f);
    const float radY = camRotY * (3.14159265f / 180.0f);
    const float sx = sinf(radX), cx = cosf(radX), sy = sinf(radY), cy = cosf(radY);
    const float fx = sy * cx, fy = -sx, fz = -cy * cx;

    ViewCone view;
    view.fx = (int)(fx * 4096); view.fy = (int)(fy * 4096); view.fz = (int)(fz * 4096);
    view.rx = (int)(cy * 4096); view.rz = (int)(sy * 4096);
    view.ux = (int)(sy * sx * 4096); view.uy = (int)(cx * 4096); view.uz = (int)(-cy * sx * 4096);
    // A câmera fica 1 bloco atrás dos olhos (gluLookAt no main).
    view.eyeX = (int)((playerX - fx) * 16);
    view.eyeY = (int)((playerY + 1.62f - fy) * 16);
    view.eyeZ = (int)((playerZ - fz) * 16);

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

    // Chunk a chunk, do mais perto ao mais longe, com os blocos e depois as plantas e
    // líquidos de cada um: o que falta de polígono é sempre o mais distante.
    for (int i = 0; i < count; i++) {
        Slot* s = order[i];
        const int ox = s->cx * CHUNK_SIZE, oz = s->cz * CHUNK_SIZE;
        if (!meshDraw(s->mesh, ox, oz, minBand, maxBand, view)) break;
        if (!meshDrawCrossed(s->mesh, ox, oz, minBand, maxBand, view)) break;
    }

    // Restaura o estado dos blocos convencionais (e do que for desenhado depois).
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
}