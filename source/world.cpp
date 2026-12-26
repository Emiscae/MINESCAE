#include <nds.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "world.h"
#include "render.h"
#include "biome.h"
#include "multiplayer.h"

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
            markAllDirty(s);
        } else if (!want && s.meshed) {
            releaseMesh(s);
        }
    }
}

// Remonta UMA faixa, priorizando o chunk mais perto do jogador e a faixa mais
// perto da altura dele. Retorna false se não havia nada para remontar.
// Debaixo da terra, as paredes de caverna passam a fazer parte da malha.
bool s_underground = false;
int s_outsideFrames = 0;

void updateUnderground(int x, int y, int z) {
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

bool rebuildOneBand(int pcx, int pcz, int playerY) {
    Slot* best = nullptr;
    int bestDist = 0x7fffffff;
    for (int i = 0; i < SLOT_COUNT; i++) {
        Slot& s = s_slots[i];
        if (s.state != SLOT_READY || !s.meshed) continue;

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

    ChunkNeighbors nb;
    Slot* n;
    n = findReady(best->cx - 1, best->cz); nb.negX = n ? n->blocks : nullptr;
    n = findReady(best->cx + 1, best->cz); nb.posX = n ? n->blocks : nullptr;
    n = findReady(best->cx, best->cz - 1); nb.negZ = n ? n->blocks : nullptr;
    n = findReady(best->cx, best->cz + 1); nb.posZ = n ? n->blocks : nullptr;

    static const int dirs[4][2] = { {-1, 0}, {1, 0}, {0, -1}, {0, 1} };
    nb.own = s_underground ? nullptr : &best->openMask;
    for (int d = 0; d < 4; d++) {
        n = findReady(best->cx + dirs[d][0], best->cz + dirs[d][1]);
        nb.side[d] = n ? &n->openMask : nullptr;
    }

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
bool s_serverChunks = false;
bool s_jobServerWaiting = false;

void startJob(int cx, int cz) {
    Slot& s = s_slots[slotIndex(cx, cz)];
    releaseMesh(s);                      // o slot pode estar guardando um chunk que saiu da janela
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
    for (int i = 0; i < SLOT_COUNT; i++) {
        meshFree(s_slots[i].mesh);
        s_slots[i].state = SLOT_EMPTY;
        s_slots[i].meshed = false;
    }
    s_editCount = 0;
    s_editNext = 0;
    s_jobActive = false;
    s_jobSlot = nullptr;
    s_jobServerWaiting = false;
    s_underground = false;
    s_serverChunks = serverChunks;
    chunkGenInit(seed);
    biomeInit(seed);
}

bool worldConnectionLost() {
    return s_serverChunks && !multiplayerTransportOpen();
}

bool worldPreload(int cx, int cz) {
    startJob(cx, cz);
    while (s_jobActive) {
        if (s_jobServerWaiting) {
            multiplayerUpdate(0.0f, 0.0f, 0.0f);
            if (multiplayerTakeChunk(cx, cz, &s_jobSlot->blocks[0][0][0])) {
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
    if (!findReady(cx, cz)) return false;
    updateMembership(cx, cz);
    while (rebuildOneBand(cx, cz, CHUNK_HEIGHT / 2)) {}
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

    // Malha primeiro: é o que o jogador vê (e o que ele acabou de editar).
    if (rebuildOneBand(pcx, pcz, (int)playerY)) return;

    int tcx = 0, tcz = 0;
    if (!s_jobActive) {
        if (!pickMissing(pcx, pcz, tcx, tcz)) return;
        startJob(tcx, tcz);
    }
    // No multiplayer não há o que gerar aqui: é só esperar o servidor.
    if (!s_jobActive || s_jobServerWaiting) return;

    int jdist = cheb(s_jobSlot->cx - pcx, s_jobSlot->cz - pcz);
    // Os passos têm custos diferentes, então o limite por frame é de tempo, não de quantidade.
    const uint32_t budget = (uint32_t)(BUS_CLOCK / 1000) *
                            ((jdist <= 1) ? WORLD_GEN_MS_URGENT : WORLD_GEN_MS_NORMAL);
    cpuStartTiming(0);
    do {
        if (chunkGenStep()) {
            finishJob();
            break;
        }
    } while (cpuGetTiming() < budget);
    cpuEndTiming();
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

    return !blockIsPassable(block);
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

    if (s->meshed) markBandsAround(*s, y);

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

} // namespace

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

    for (int i = 0; i < count; i++) {
        Slot* s = order[i];
        if (!meshDraw(s->mesh, s->cx * CHUNK_SIZE, s->cz * CHUNK_SIZE, minBand, maxBand, view)) break;
    }

    // Crossed Mesh depois de todo o terreno: se faltar polígono, somem as teias antes.
    for (int i = 0; i < count; i++) {
        Slot* s = order[i];
        if (!meshDrawCrossed(s->mesh, s->cx * CHUNK_SIZE, s->cz * CHUNK_SIZE, minBand, maxBand, view)) break;
    }

    // Restaura o estado dos blocos convencionais (e do que for desenhado depois).
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
}
