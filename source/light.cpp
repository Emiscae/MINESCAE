#include <string.h>
#include "light.h"

int blockEmission(uint8_t b) {
    if (blockIsLava(b) || b == GLOWSTONE || b == JACK_O_LANTERN) return 15;
    if (b == TORCH) return 14;
    if (b == FURNACE_LIT) return 13;
    if (b == REDSTONE_TORCH) return 7;
    return 0;
}

int blockOpacity(uint8_t b) {
    if (b == AIR || b == GLASS || b == CACTUS || blockIsPlant(b) || b == COBWEB || blockIsPartial(b)) return 0;
    if (blockIsWater(b)) return 3;
    if (blockIsLeaves(b)) return 1;
    if (blockIsLava(b)) return 0;
    return 15;
}

namespace {

// Fila circular de células (índice de 16 bits = x, y, z).
const int QUEUE = 32768;
uint16_t s_queue[QUEUE];
int s_head, s_tail;
uint8_t s_work[CHUNK_SIZE * CHUNK_HEIGHT * CHUNK_SIZE];

inline void push(int i) {
    const int next = (s_tail + 1) & (QUEUE - 1);
    if (next != s_head) { s_queue[s_tail] = (uint16_t)i; s_tail = next; }
}

enum Stage { TOP, COLUMNS, BORDERS, SPREAD, DONE };
const uint8_t* s_cells;
Stage s_stage = DONE;
int s_index, s_top;
uint8_t s_border[4][CHUNK_HEIGHT][CHUNK_SIZE];     // cópia das bordas vizinhas
bool s_hasSide[4];

// Espalha a luz de uma célula para os 6 vizinhos.
void spread(int i) {
    static const int step[6][3] = { {-1,0,0}, {1,0,0}, {0,-1,0}, {0,1,0}, {0,0,-1}, {0,0,1} };
    const int level = s_work[i];
    if (level < 2) return;
    const int x = i >> 12, y = (i >> 4) & 255, z = i & 15;
    for (int d = 0; d < 6; d++) {
        const int nx = x + step[d][0], ny = y + step[d][1], nz = z + step[d][2];
        if (nx < 0 || nx > 15 || nz < 0 || nz > 15 || ny < 0 || ny >= CHUNK_HEIGHT) continue;
        const int n = lightIndex(nx, ny, nz);
        if (s_work[n] >= level - 1) continue;
        const int opacity = blockOpacity(s_cells[n]);
        const int next = level - (opacity > 1 ? opacity : 1);
        if (opacity < 15 && next > s_work[n]) { s_work[n] = (uint8_t)next; push(n); }
    }
}

} // namespace

void lightBegin(const uint8_t blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE],
                const uint8_t* const sides[4]) {
    s_cells = &blocks[0][0][0];                       // mesma ordem de lightIndex
    s_head = s_tail = 0;
    s_top = 0;
    s_index = 0;
    s_stage = TOP;
    for (int d = 0; d < 4; d++) {
        s_hasSide[d] = sides[d] != nullptr;
        if (!sides[d]) continue;
        for (int y = 0; y < CHUNK_HEIGHT; y++)
            for (int k = 0; k < CHUNK_SIZE; k++) {
                const int ox = d == 0 ? 15 : d == 1 ? 0 : k, oz = d == 2 ? 15 : d == 3 ? 0 : k;
                s_border[d][y][k] = (uint8_t)lightGet(sides[d], ox, y, oz);
            }
    }
}

bool lightStep() {
    switch (s_stage) {
    case TOP: {       // bloco mais alto, uma fatia x por passo
        for (int z = 0; z < CHUNK_SIZE; z++)
            for (int y = CHUNK_HEIGHT - 1; y > s_top; y--)
                if (s_cells[lightIndex(s_index, y, z)] != AIR) { s_top = y; break; }
        if (++s_index < CHUNK_SIZE) return false;
        s_top = s_top < CHUNK_HEIGHT - 2 ? s_top + 2 : CHUNK_HEIGHT - 1;
        s_index = 0;
        s_stage = COLUMNS;
        return false;
    }
    case COLUMNS: {   // luz do céu, 4 colunas por passo
        for (int n = 0; n < 4; n++, s_index++) {
            const int x = s_index >> 4, z = s_index & 15;
            for (int y = CHUNK_HEIGHT - 1; y > s_top; y--) s_work[lightIndex(x, y, z)] = 15;
            int sky = 15;
            for (int y = s_top; y >= 0; y--) {
                const int i = lightIndex(x, y, z);
                const int opacity = blockOpacity(s_cells[i]);
                sky = opacity >= 15 || sky <= opacity ? 0 : sky - opacity;
                const int emit = blockEmission(s_cells[i]);
                s_work[i] = (uint8_t)(emit > sky ? emit : sky);
            }
        }
        if (s_index < CHUNK_SIZE * CHUNK_SIZE) return false;
        s_index = 0;
        s_stage = BORDERS;
        return false;
    }
    case BORDERS: {   // luz vinda dos vizinhos, um lado por passo
        const int d = s_index;
        if (s_hasSide[d])
            for (int y = 0; y <= s_top; y++)
                for (int k = 0; k < CHUNK_SIZE; k++) {
                    const int x = d == 0 ? 0 : d == 1 ? 15 : k, z = d == 2 ? 0 : d == 3 ? 15 : k;
                    const int i = lightIndex(x, y, z);
                    const int opacity = blockOpacity(s_cells[i]);
                    if (opacity >= 15) continue;
                    const int level = s_border[d][y][k] - (opacity > 1 ? opacity : 1);
                    if (level > s_work[i]) s_work[i] = (uint8_t)level;
                }
        if (++s_index < 4) return false;
        s_index = 0;
        s_stage = SPREAD;
        return false;
    }
    case SPREAD: {    // até 128 células por passo; s_index percorre todo o volume
        const int end = (s_top + 1) * CHUNK_SIZE * CHUNK_SIZE;
        for (int n = 0; n < 64; n++) {
            if (s_head != s_tail) {
                const int i = s_queue[s_head];
                s_head = (s_head + 1) & (QUEUE - 1);
                spread(i);
            } else if (s_index < end) {
                const int y = s_index >> 8, x = (s_index >> 4) & 15, z = s_index & 15;
                s_index++;
                spread(lightIndex(x, y, z));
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
    lightBegin(blocks, sides);
    while (!lightStep()) {}
    for (int i = 0; i < LIGHT_BYTES; i++) out[i] = (uint8_t)(s_work[2 * i] | (s_work[2 * i + 1] << 4));
}
