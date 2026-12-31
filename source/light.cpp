#include <string.h>
#include "light.h"
#include "hot.h"

namespace {

uint8_t s_opacity[256];
uint8_t s_emission[256];
bool s_tablesReady = false;

void initLightTables() {
    if (s_tablesReady) return;
    for (int i = 0; i < 256; i++) {
        const uint8_t b = (uint8_t)i;
        // Emissão
        if (blockIsLava(b) || b == GLOWSTONE || b == JACK_O_LANTERN) s_emission[i] = 15;
        else if (b == TORCH) s_emission[i] = 14;
        else if (b == FURNACE_LIT) s_emission[i] = 13;
        else if (b == REDSTONE_TORCH) s_emission[i] = 7;
        else s_emission[i] = 0;

        // Opacidade
        if (b == AIR || b == GLASS || b == CACTUS || blockIsPlant(b) ||
            b == COBWEB || blockIsPartial(b) || blockIsLava(b))
            s_opacity[i] = 0;
        else if (blockIsWater(b)) s_opacity[i] = 3;
        else if (blockIsLeaves(b)) s_opacity[i] = 1;
        else s_opacity[i] = 15;
    }
    s_tablesReady = true;
}

// Fila circular de células (índice de 16 bits = x, y, z).
const int QUEUE = 32768;
uint16_t s_queue[QUEUE];
int s_head, s_tail;
__attribute__((aligned(4))) uint8_t s_work[CHUNK_SIZE * CHUNK_HEIGHT * CHUNK_SIZE];

inline void push(int i) {
    const int next = (s_tail + 1) & (QUEUE - 1);
    if (next != s_head) { s_queue[s_tail] = (uint16_t)i; s_tail = next; }
}

enum Stage { TOP, COLUMNS, BORDERS, SPREAD, DONE };
const uint8_t* s_cells;
bool s_sky = true;
Stage s_stage = DONE;
int s_index, s_top;
int s_scanX, s_scanY, s_scanZ;
uint8_t s_border[4][CHUNK_HEIGHT][CHUNK_SIZE];     // cópia das bordas vizinhas
bool s_hasSide[4];

inline void spreadNeighbor(int n, int lvl1, int level) {
    if (s_work[n] >= lvl1) return;
    const int opacity = s_opacity[s_cells[n]];
    if (opacity >= 15) return;
    const int next = (opacity > 1) ? (level - opacity) : lvl1;
    if (next > s_work[n]) { s_work[n] = (uint8_t)next; push(n); }
}

// Espalha a luz de uma célula para os 6 vizinhos com deslocamentos diretos.
inline void spread(int i) {
    const int level = s_work[i];
    if (level < 2) return;
    const int lvl1 = level - 1;
    const int x = i >> 11, y = (i >> 4) & 127, z = i & 15;
    if (x > 0)                spreadNeighbor(i - 2048, lvl1, level);
    if (x < 15)               spreadNeighbor(i + 2048, lvl1, level);
    if (y > 0)                spreadNeighbor(i - 16,   lvl1, level);
    if (y < CHUNK_HEIGHT - 1) spreadNeighbor(i + 16,   lvl1, level);
    if (z > 0)                spreadNeighbor(i - 1,    lvl1, level);
    if (z < 15)               spreadNeighbor(i + 1,    lvl1, level);
}

} // namespace

int g_skyDarkness = 0;

int blockEmission(uint8_t b) {
    if (!s_tablesReady) initLightTables();
    return s_emission[b];
}

int blockOpacity(uint8_t b) {
    if (!s_tablesReady) initLightTables();
    return s_opacity[b];
}

void lightBegin(const uint8_t blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE],
                const uint8_t* const sides[4], bool sky) {
    if (!s_tablesReady) initLightTables();
    s_sky = sky;
    s_cells = &blocks[0][0][0];                       // mesma ordem de lightIndex
    s_head = s_tail = 0;
    s_top = 0;
    s_index = 0;
    s_scanX = s_scanY = s_scanZ = 0;
    s_stage = TOP;

    // Desempacota 2 nibbles por byte nas bordas X (d=0,1) e direto no byte nas bordas Z (d=2,3).
    for (int d = 0; d < 4; d++) {
        s_hasSide[d] = sides[d] != nullptr;
        if (!sides[d]) continue;
        const uint8_t* nb = sides[d];
        if (d < 2) {
            const int xBase = (d == 0 ? 15 : 0) << 10;
            for (int y = 0; y < CHUNK_HEIGHT; y++) {
                const uint8_t* src = nb + xBase + (y << 3);
                uint8_t* dst = s_border[d][y];
                for (int k = 0; k < 8; k++) {
                    const uint8_t p = src[k];
                    dst[k * 2]     = p & 15;
                    dst[k * 2 + 1] = p >> 4;
                }
            }
        } else {
            const int zShift = (d == 2) ? 4 : 0;   // d==2: z=15 (alto); d==3: z=0 (baixo)
            const int zByte  = (d == 2) ? 7 : 0;
            for (int k = 0; k < CHUNK_SIZE; k++) {
                const uint8_t* src = nb + (k << 10) + zByte;
                for (int y = 0; y < CHUNK_HEIGHT; y++)
                    s_border[d][y][k] = (src[y << 3] >> zShift) & 15;
            }
        }
    }

    if (sky) return;
    for (int d = 0; d < 4; d++) {
        if (!s_hasSide[d]) continue;
        const uint8_t* p = &s_border[d][0][0];
        for (int i = 0; i < CHUNK_HEIGHT * CHUNK_SIZE; i++)
            if (p[i] > 1) return;                        // vem luz do vizinho
    }
    for (int i = 0; i < CHUNK_SIZE * CHUNK_HEIGHT * CHUNK_SIZE; i++)
        if (s_emission[s_cells[i]]) return;
    memset(s_work, 0, sizeof(s_work));
    s_stage = DONE;
}

IN_ITCM bool lightStep() {
    switch (s_stage) {
    case TOP: {       // bloco mais alto, uma fatia x por passo
        const int xBase = s_index << 11;
        for (int z = 0; z < CHUNK_SIZE; z++)
            for (int y = CHUNK_HEIGHT - 1; y > s_top; y--)
                if (s_cells[xBase | (y << 4) | z] != AIR) { s_top = y; break; }
        if (++s_index < CHUNK_SIZE) return false;
        // A luz dos blocos sobe até 15 acima do terreno; a do céu já é 15 lá.
        const int margin = s_sky ? 2 : 16;
        s_top = s_top < CHUNK_HEIGHT - margin ? s_top + margin : CHUNK_HEIGHT - 1;
        s_index = 0;
        s_stage = COLUMNS;
        return false;
    }
    case COLUMNS: {   // luz do céu, 8 colunas por passo
        for (int n = 0; n < 8 && s_index < CHUNK_SIZE * CHUNK_SIZE; n++, s_index++) {
            const int x = s_index >> 4, z = s_index & 15;
            int idx = (x << 11) | ((CHUNK_HEIGHT - 1) << 4) | z;
            for (int y = CHUNK_HEIGHT - 1; y > s_top; y--, idx -= 16) s_work[idx] = s_sky ? 15 : 0;
            int sky = 15;
            for (int y = s_top; y >= 0; y--, idx -= 16) {
                const uint8_t b = s_cells[idx];
                const int opacity = s_opacity[b];
                sky = (opacity >= 15 || sky <= opacity) ? 0 : sky - opacity;
                const int emit = s_emission[b];
                s_work[idx] = (uint8_t)(s_sky ? sky : emit);
            }
        }
        if (s_index < CHUNK_SIZE * CHUNK_SIZE) return false;
        s_index = 0;
        s_stage = BORDERS;
        return false;
    }
    case BORDERS: {   // luz vinda dos vizinhos, um lado por passo
        const int d = s_index;
        if (s_hasSide[d]) {
            for (int y = 0; y <= s_top; y++) {
                const uint8_t* brd = s_border[d][y];
                for (int k = 0; k < CHUNK_SIZE; k++) {
                    const int x = (d == 0) ? 0 : (d == 1) ? 15 : k;
                    const int z = (d == 2) ? 0 : (d == 3) ? 15 : k;
                    const int i = (x << 11) | (y << 4) | z;
                    const int opacity = s_opacity[s_cells[i]];
                    if (opacity >= 15) continue;
                    const int level = brd[k] - ((opacity > 1) ? opacity : 1);
                    if (level > s_work[i]) s_work[i] = (uint8_t)level;
                }
            }
        }
        if (++s_index < 4) return false;
        s_scanX = s_scanY = s_scanZ = 0;
        s_stage = SPREAD;
        return false;
    }
    case SPREAD: {    // varredura em ordem de memória (x, y, z) pulando 4 células < 2 por vez
        int spreads = 0;
        while (spreads < 64) {
            if (s_head != s_tail) {
                const int i = s_queue[s_head];
                s_head = (s_head + 1) & (QUEUE - 1);
                spread(i);
                spreads++;
            } else if (s_scanX < CHUNK_SIZE) {
                int skipped = 0;
                while (s_scanX < CHUNK_SIZE && skipped < 256) {
                    const int rowBase = (s_scanX << 11) | (s_scanY << 4);
                    const uint32_t w = *(const uint32_t*)&s_work[rowBase + s_scanZ];
                    if ((w & 0xfefefefeU) != 0) {
                        for (int k = 0; k < 4; k++) {
                            const int idx = rowBase + s_scanZ + k;
                            if (s_work[idx] >= 2) { spread(idx); spreads++; }
                        }
                        s_scanZ += 4;
                        if (s_scanZ >= CHUNK_SIZE) {
                            s_scanZ = 0;
                            if (++s_scanY > s_top) { s_scanY = 0; s_scanX++; }
                        }
                        if (spreads >= 64) break;
                    } else {
                        skipped++;
                        s_scanZ += 4;
                        if (s_scanZ >= CHUNK_SIZE) {
                            s_scanZ = 0;
                            if (++s_scanY > s_top) { s_scanY = 0; s_scanX++; }
                        }
                    }
                }
                if (skipped >= 256 && spreads == 0) return false;
            } else {
                s_stage = DONE;
                return true;
            }
        }
        return false;
    }
    default:
        return true;
    }
}

const uint8_t* lightResult() { return s_work; }

void lightCompute(const uint8_t blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE],
                  const uint8_t* const sides[4], uint8_t* out) {
    for (int channel = 0; channel < 2; channel++) {
        const uint8_t* side[4];
        for (int d = 0; d < 4; d++) side[d] = sides[d] ? sides[d] + channel * LIGHT_BYTES : nullptr;
        lightBegin(blocks, side, channel == 0);
        while (!lightStep()) {}
        uint8_t* dst = out + channel * LIGHT_BYTES;
        for (int i = 0; i < LIGHT_BYTES; i++) dst[i] = (uint8_t)(s_work[2 * i] | (s_work[2 * i + 1] << 4));
    }
}
