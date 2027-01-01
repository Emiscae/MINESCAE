#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "hud.h"
#include "blocks.h"
#include "items.h"
#include "survival.h"
#include "crafting.h"
#include "hearts_bin.h"
#include "render.h"

namespace {

const int SLOTS = 9;
const int COLS = 9, ROWS = 6, PER_PAGE = COLS * ROWS, CELL = 20;
const int GRID_X = 38, GRID_Y = 28;
const int BAR_X = 37, BAR_Y = 166;
const int MAX_ICONS = 120;

const int ICON = 18;                // ícones de blocos; itens ficam em 16
u16 s_icons[MAX_ICONS][ICON * ICON];
const int MAX_ITEMS = 144;
u16 s_itemIcons[MAX_ITEMS][16 * 16];
int s_items = 0;
const uint8_t* s_blocks;
const char* const* s_names;
int s_count = 0;
int s_hotbar[SLOTS];
int s_slot = 0, s_page = 0;
Survival* s_survival = nullptr;
int s_picked = -1;                   // espaço marcado para trocar de lugar
u16* s_gfx;
u16 s_dirt[16 * 16];                 // terra escurecida, para o fundo
bool s_sneaking = false;
const u8* s_hud;                  // hotbar, seletor e fonte (formato de hud.bin)

inline u16 hudColor(int r, int g, int b) { return (u16)(RGB15(r, g, b) | BIT(15)); }

// Cores fixas dos ícones que no mundo recebem a cor do bioma (0..31).
bool iconTint(uint8_t block, int* r, int* g, int* b) {
    switch (block) {
        case LEAVES:        *r = 9;  *g = 22; *b = 3;  return true;
        case BIRCH_LEAVES:  *r = 16; *g = 21; *b = 10; return true;
        case SPRUCE_LEAVES: *r = 12; *g = 19; *b = 12; return true;
        case TALL_GRASS:
        case FERN:          *r = 15; *g = 23; *b = 13; return true;
        case REDSTONE_WIRE: *r = 20; *g = 0;  *b = 0;  return true;
        default:            return false;
    }
}

void fill(int x, int y, int w, int h, u16 color) {
    for (int row = y; row < y + h; row++)
        for (int col = x; col < x + w; col++) s_gfx[row * 256 + col] = color;
}

// Fundo de terra (em dobro do tamanho), alinhado à tela.
void backdrop(int x, int y, int w, int h) {
    for (int row = y; row < y + h; row++)
        for (int col = x; col < x + w; col++)
            s_gfx[row * 256 + col] = s_dirt[((row >> 1) & 15) * 16 + ((col >> 1) & 15)];
}

// Desenha uma imagem pulando os pixels transparentes (bit 15 zerado).
void blit(int x, int y, const u16* image, int w, int h) {
    for (int row = 0; row < h; row++)
        for (int col = 0; col < w; col++) {
            const u16 c = image[row * w + col];
            if (c & BIT(15)) s_gfx[(y + row) * 256 + x + col] = c;
        }
}

const u8* fontData() { return s_hud + (182 * 22 + 24 * 24) * 2; }

// Largura de cada letra: até a última coluna com pixel, mais 1 de espaço.
int glyphWidth(unsigned char ch) {
    if (ch == ' ') return 4;
    int used = 0;
    for (int row = 0; row < 8; row++)
        used |= fontData()[((ch >> 4) * 8 + row) * 16 + (ch & 15)];
    int width = 0;
    while (used) { used >>= 1; width++; }
    return width + 1;
}

int textWidth(const char* text) {
    int w = 0;
    for (; *text; text++) w += glyphWidth((unsigned char)*text);
    return w;
}

void drawText(int x, int y, const char* text, u16 color) {
    for (; *text; text++) {
        const unsigned char ch = (unsigned char)*text;
        for (int row = 0; row < 8; row++) {
            const int bits = fontData()[((ch >> 4) * 8 + row) * 16 + (ch & 15)];
            for (int col = 0; col < 8; col++)
                if (bits & (1 << col)) {
                    s_gfx[(y + row + 1) * 256 + x + col + 1] = hudColor(7, 7, 7);    // sombra
                    s_gfx[(y + row) * 256 + x + col] = color;
                }
        }
        x += glyphWidth(ch);
    }
}

// Caixa em relevo no estilo do inventário da Beta.
void panel(int x, int y, int w, int h) {
    fill(x, y, w, h, hudColor(24, 24, 24));
    fill(x, y, w, 2, hudColor(31, 31, 31));
    fill(x, y, 2, h, hudColor(31, 31, 31));
    fill(x, y + h - 2, w, 2, hudColor(10, 10, 10));
    fill(x + w - 2, y, 2, h, hudColor(10, 10, 10));
}

void button(int x, int y, int w, int h, const char* label) {
    panel(x, y, w, h);
    drawText(x + (w - textWidth(label)) / 2, y + (h - 8) / 2, label, hudColor(31, 31, 31));
}

void drawSneak() {
    button(2, 120, 34, 28, "Sneak");
    fill(6, 144, 26, 2, s_sneaking ? hudColor(8, 31, 8) : hudColor(10, 10, 10));   // luz de ligado
}

// As entradas são os blocos e, a partir de uma página nova, os itens.
int itemStart() { return (s_count + PER_PAGE - 1) / PER_PAGE * PER_PAGE; }
bool isItem(int entry) { return entry >= itemStart() && entry < itemStart() + s_items; }
bool isEntry(int entry) { return (entry >= 0 && entry < s_count) || isItem(entry); }
// Desenha a entrada com o canto do espaço de 18x18 em (x, y).
void drawEntry(int entry, int x, int y) {
    if (isItem(entry)) blit(x + 1, y + 1, s_itemIcons[entry - itemStart()], 16, 16);
    else blit(x, y, s_icons[entry], ICON, ICON);
}
const char* entryName(int entry) { return isItem(entry) ? ITEMS[entry - itemStart()].name : s_names[entry]; }

int pageCount() { return (itemStart() + s_items + PER_PAGE - 1) / PER_PAGE; }

// Entrada do inventário (ícone e nome) de um id de sobrevivência.
int entryOf(int id) {
    if (id >= ID_ITEM) return itemStart() + id - ID_ITEM;
    for (int i = 0; i < s_count; i++)
        if (s_blocks[i] == id) return i;
    return -1;
}

int hotbarEntry(int i) {
    if (!s_survival) return s_hotbar[i];
    const Stack& stack = s_survival->inv[i];
    return stack.count ? entryOf(stack.id) : -1;
}

void drawCount(int x, int y, int count) {          // canto inferior direito
    if (count < 2) return;
    char text[4];
    snprintf(text, sizeof(text), "%d", count);
    drawText(x + 18 - textWidth(text), y + 10, text, hudColor(31, 31, 31));
}

// Sobrevivência: grade de crafting em cima, mochila no meio.
const int BAG_Y = 95;
const int CRAFT_X = 78, CRAFT_Y = 29;
const int OUT_X = 166, OUT_Y = 49;

// Um espaço de 20x20 com o conteúdo e a quantidade.
void drawSlot(int x, int y, const Stack& stack, bool picked) {
    fill(x, y, CELL, CELL, hudColor(24, 24, 24));
    fill(x + 1, y + 1, 18, 18, picked ? hudColor(31, 31, 8) : hudColor(17, 17, 17));
    if (!stack.count) return;
    const int entry = entryOf(stack.id);
    if (entry >= 0) drawEntry(entry, x + 1, y + 1);
    drawCount(x + 1, y + 1, stack.count);
}

// Célula da grade sob (x, y), ou -1. A grade 2x2 usa as células 0, 1, 3 e 4.
int craftCell(int x, int y) {
    if (s_survival->station == STATION_FURNACE) {        // entrada em cima, combustível embaixo
        if (x < CRAFT_X + CELL || x >= CRAFT_X + 2 * CELL) return -1;
        if (y >= CRAFT_Y && y < CRAFT_Y + CELL) return 0;
        return y >= CRAFT_Y + 2 * CELL && y < CRAFT_Y + 3 * CELL ? 1 : -1;
    }
    const int side = s_survival->station == STATION_TABLE ? 3 : 2;
    if (x < CRAFT_X || y < CRAFT_Y) return -1;
    const int col = (x - CRAFT_X) / CELL, row = (y - CRAFT_Y) / CELL;
    return col < side && row < side ? row * 3 + col : -1;
}

void drawBag() {
    backdrop(0, 24, 256, BAR_Y - 25);
    const Station station = s_survival->station;
    drawText(8, 34, station == STATION_FURNACE ? "Furnace" : "Crafting", hudColor(31, 31, 31));

    if (station == STATION_FURNACE) {
        drawSlot(CRAFT_X + CELL, CRAFT_Y, s_survival->grid[0], false);
        drawSlot(CRAFT_X + CELL, CRAFT_Y + 2 * CELL, s_survival->grid[1], false);
        drawText(CRAFT_X + CELL + 6, CRAFT_Y + CELL + 6, "^", hudColor(31, 20, 4));
    } else {
        const int side = station == STATION_TABLE ? 3 : 2;
        for (int row = 0; row < side; row++)
            for (int col = 0; col < side; col++)
                drawSlot(CRAFT_X + col * CELL, CRAFT_Y + row * CELL, s_survival->grid[row * 3 + col], false);
    }
    drawText(148, OUT_Y + 6, "->", hudColor(31, 31, 31));
    drawSlot(OUT_X, OUT_Y, craftResult(*s_survival), false);
    if (station != STATION_INVENTORY) button(206, 49, 44, 20, "Close");

    for (int i = 0; i < 27; i++)
        drawSlot(GRID_X + (i % COLS) * CELL, BAG_Y + (i / COLS) * CELL, s_survival->inv[9 + i], s_picked == 9 + i);
}

// Corações e, debaixo d'água, bolhas. Sprites 9x9: vazio, cheio, meio, bolha.
void drawStatus() {
    const u16* sprites = (const u16*)hearts_bin;
    backdrop(0, 155, 256, 10);
    for (int i = 0; i < 10; i++) {
        const int x = BAR_X + i * 8;
        blit(x, 155, sprites, 9, 9);
        if (s_survival->health >= i * 2 + 2) blit(x, 155, sprites + 81, 9, 9);
        else if (s_survival->health == i * 2 + 1) blit(x, 155, sprites + 162, 9, 9);
    }
    if (s_survival->air < MAX_AIR)
        for (int i = 0; i < (s_survival->air + 29) / 30; i++)
            blit(BAR_X + 182 - 9 - i * 8, 155, sprites + 243, 9, 9);
}

void drawDeath() {                       // a mensagem fica na tela de cima
    fill(0, 0, 256, 192, hudColor(12, 0, 0));
    button(48, 80, 160, 32, "Respawn");
}

void drawName() {
    backdrop(0, 0, 140, 24);
    const int entry = s_count ? hotbarEntry(s_slot) : -1;
    if (entry >= 0) drawText(8, 8, entryName(entry), hudColor(31, 31, 31));
}

void drawGrid() {
    panel(GRID_X - 4, GRID_Y - 4, COLS * CELL + 8, ROWS * CELL + 8);
    for (int i = 0; i < PER_PAGE; i++) {
        const int x = GRID_X + (i % COLS) * CELL, y = GRID_Y + (i / COLS) * CELL;
        fill(x + 1, y + 1, 18, 18, hudColor(17, 17, 17));
        const int index = s_page * PER_PAGE + i;
        if (isEntry(index)) drawEntry(index, x + 1, y + 1);
    }
    backdrop(GRID_X, 154, COLS * CELL, 10);
    char page[] = "Page 1/1";
    page[5] = (char)('1' + s_page);
    page[7] = (char)('0' + pageCount());
    drawText(128 - textWidth(page) / 2, 154, page, hudColor(20, 20, 20));
}

void drawHotbar() {
    const u16* images = (const u16*)s_hud;
    backdrop(0, BAR_Y - 1, 256, 25);
    blit(BAR_X, BAR_Y, images, 182, 22);
    // O seletor vai antes: os ícones ocupam o espaço todo.
    blit(BAR_X - 1 + s_slot * CELL, BAR_Y - 1, images + 182 * 22, 24, 24);
    for (int i = 0; i < SLOTS && i < s_count; i++) {
        const int entry = hotbarEntry(i), x = BAR_X + 2 + i * CELL;
        if (s_picked == i) fill(x, BAR_Y + 2, 18, 18, hudColor(31, 31, 8));
        if (entry >= 0) drawEntry(entry, x, BAR_Y + 2);
        if (s_survival && s_survival->inv[i].count) drawCount(x, BAR_Y + 2, s_survival->inv[i].count);
    }
}

} // namespace

// Altura, em dezesseis avos, do ícone em perspectiva; 0 = ícone plano.
static int cubeHeight(uint8_t block) {
    switch (block) {
        case STONE_SLAB: return 8;
        case SNOW_LAYER: return 2;
        case TRAPDOOR:   return 3;
        case FARMLAND:   return 15;
        default:         break;
    }
    if (blockIsPassable(block) || blockIsPartial(block)) return 0;    // plantas, tochas, portas...
    return 16;
}

// Um pixel do tile, já com a cor fixa e o sombreado (brilho em dezesseis avos).
static u16 iconTexel(const uint16_t* atlas, uint8_t block, int face, int tx, int ty, int light) {
    int tileX, tileY, r = 31, g = 31, b = 31;
    blockIconTile(block, face, &tileX, &tileY);
    if (block == GRASS) {
        if (face == 5) { r = 15; g = 23; b = 13; }        // só o topo recebe a cor
    } else {
        iconTint(block, &r, &g, &b);
    }
    const u16 c = atlas[(tileY * 16 + ty) * 256 + tileX * 16 + tx];
    return (u16)((c & BIT(15)) | RGB15((c & 31) * r / 31 * light / 16, ((c >> 5) & 31) * g / 31 * light / 16,
                                        ((c >> 10) & 31) * b / 31 * light / 16));
}

static inline int clamp15(float v) { return v < 0 ? 0 : v > 15 ? 15 : (int)v; }

// Cubo visto de cima e de canto, como no inventário do Minecraft: topo em losango
// e dois lados inclinados. Para cada pixel do ícone, acha a face e o ponto da textura.
static void isometricIcon(const uint16_t* atlas, uint8_t block, int height, u16* icon) {
    const float side = height * 0.5f;          // altura dos lados em pixels (cubo = 8)
    const float top = 8.0f - side;             // blocos baixos ficam mais embaixo
    for (int py = 0; py < ICON; py++)
        for (int px = 0; px < ICON; px++) {
            const float x = (px + 0.5f) * 16 / ICON, y = (py + 0.5f) * 16 / ICON;
            u16 color = 0;

            // Topo: losango com o canto esquerdo em (0, top + 4).
            const float u = x / 16.0f - (y - top - 4.0f) / 8.0f;
            const float v = x / 16.0f + (y - top - 4.0f) / 8.0f;
            if (u >= 0 && u < 1 && v >= 0 && v < 1) {
                color = iconTexel(atlas, block, 5, clamp15(u * 16), clamp15(v * 16), 16);
            } else {
                const bool left = x < 8.0f;
                const float a = left ? x / 8.0f : (x - 8.0f) / 8.0f;           // ao longo da face
                const float edge = top + (left ? 4.0f + 4.0f * a : 8.0f - 4.0f * a);
                const float down = (y - edge) / side;                          // de cima para baixo
                if (down >= 0 && down < 1) {
                    const float ty = 16 - height + down * height;              // parte de baixo do tile
                    color = iconTexel(atlas, block, left ? 1 : 2, clamp15(a * 16), clamp15(ty), left ? 13 : 10);
                }
            }
            icon[py * ICON + px] = color;
        }
}

void hudLoadIcons(const uint16_t* atlas, const uint8_t* blocks, const char* const* names, int count) {
    s_blocks = blocks;
    s_names = names;
    for (int i = 0; i < 16 * 16; i++) {                   // tile (2, 0) = terra
        const u16 c = atlas[(i / 16) * 256 + 2 * 16 + i % 16];
        s_dirt[i] = hudColor((c & 31) * 2 / 5, ((c >> 5) & 31) * 2 / 5, ((c >> 10) & 31) * 2 / 5);
    }
    s_count = count < MAX_ICONS ? count : MAX_ICONS;
    for (int i = 0; i < SLOTS; i++) s_hotbar[i] = i < s_count ? i : 0;

    for (int i = 0; i < s_count; i++) {
        const int height = cubeHeight(blocks[i]);
        if (height) {
            isometricIcon(atlas, blocks[i], height, s_icons[i]);
            continue;
        }
        memset(s_icons[i], 0, sizeof(s_icons[i]));          // plano: 16x16 no meio
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++)
                s_icons[i][(y + 1) * ICON + x + 1] = iconTexel(atlas, blocks[i], 1, x, y, 16);
    }
}

void hudSetImages(const uint8_t* hud) { s_hud = hud; }

void hudShow() {
    videoSetModeSub(MODE_5_2D);
    const int bg = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    s_gfx = (u16*)bgGetGfxPtr(bg);
    if (s_survival && s_survival->health <= 0) { drawDeath(); return; }
    backdrop(0, 0, 256, 192);
    drawName();
    button(142, 3, 52, 18, "View");
    button(198, 3, 54, 18, "Debug");
    if (s_survival) {
        drawBag();
        drawStatus();
        drawHotbar();
        return;
    }
    button(4, GRID_Y + 40, 26, 40, "<");
    button(226, GRID_Y + 40, 26, 40, ">");
    drawGrid();
    //drawSneak();
    drawHotbar();
}

void hudSetSneaking(bool sneaking) { s_sneaking = sneaking; }

static HudAction touchSurvival(int x, int y) {
    if (s_survival->health <= 0)
        return x >= 48 && x < 208 && y >= 80 && y < 112 ? HUD_RESPAWN : HUD_NONE;
    // Grade, resultado e botão de fechar.
    const int cell = craftCell(x, y);
    const bool output = x >= OUT_X && x < OUT_X + CELL && y >= OUT_Y && y < OUT_Y + CELL;
    const bool close = s_survival->station != STATION_INVENTORY && x >= 206 && x < 250 && y >= 49 && y < 69;
    if (cell >= 0 || output || close) {
        if (close) {
            craftClose(*s_survival);
            s_picked = -1;
        } else if (output) {
            craftTakeResult(*s_survival);
        } else if (s_picked >= 0 && s_survival->inv[s_picked].count) {
            craftPut(*s_survival, cell, s_picked);      // um por toque
            if (!s_survival->inv[s_picked].count) s_picked = -1;
        } else {
            craftTake(*s_survival, cell);
        }
        drawName();
        drawBag();
        drawHotbar();
        return HUD_NONE;
    }

    // Toque na hotbar escolhe o espaço; na mochila marca, e o segundo toque troca.
    int slot = -1;
    const int col = (x - GRID_X) / CELL;
    if (y >= BAR_Y - 1 && x >= BAR_X + 1 && (x - BAR_X - 1) / CELL < SLOTS) slot = (x - BAR_X - 1) / CELL;
    else if (x >= GRID_X && col < COLS && y >= BAG_Y && y < BAG_Y + 3 * CELL)
        slot = 9 + ((y - BAG_Y) / CELL) * COLS + col;
    if (slot < 0) return HUD_NONE;

    if (s_picked == slot) {
        s_picked = -1;
    } else if (s_picked >= 0) {
        survivalSwap(*s_survival, s_picked, slot);
        if (slot < SLOTS) s_slot = slot;
        s_picked = -1;
    } else if (slot >= SLOTS) {
        if (s_survival->inv[slot].count) s_picked = slot;
    } else if (slot == s_slot && s_survival->inv[slot].count) {
        s_picked = slot;                 // tocar de novo no selecionado: marcar
    } else {
        s_slot = slot;
    }
    drawName();
    drawBag();
    drawHotbar();
    return HUD_NONE;
}

HudAction hudTouch(int x, int y) {
    if (s_survival && s_survival->health <= 0) return touchSurvival(x, y);
    if (y < 24) return x >= 198 ? HUD_DEBUG : x >= 142 && x < 194 ? HUD_VIEW : HUD_NONE;
    if (s_survival) return touchSurvival(x, y);

    if (y >= BAR_Y - 2) {                                          // hotbar
        const int i = (x - BAR_X - 1) / CELL;
        if (x >= BAR_X + 1 && i < SLOTS) { s_slot = i; drawName(); drawHotbar(); }
    //} else if (x < 36 && y >= 118 && y < 150) {     // botão desativado
    //    return HUD_SNEAK;
    } else if (x < 34 || x >= 222) {                               // setas de página
        s_page = (s_page + (x < 34 ? pageCount() - 1 : 1)) % pageCount();
        drawGrid();
    } else if (x >= GRID_X && y >= GRID_Y) {                       // grade
        const int col = (x - GRID_X) / CELL, row = (y - GRID_Y) / CELL;
        const int index = s_page * PER_PAGE + row * COLS + col;
        if (col < COLS && row < ROWS && isEntry(index)) {
            s_hotbar[s_slot] = index;
            drawName();
            drawHotbar();
        }
    }
    return HUD_NONE;
}

void hudLoadItems(const uint16_t* sheet) {
    s_items = ITEM_COUNT < MAX_ITEMS ? ITEM_COUNT : MAX_ITEMS;
    for (int i = 0; i < s_items; i++)
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++)
                s_itemIcons[i][y * 16 + x] = sheet[(ITEMS[i].row * 16 + y) * 256 + ITEMS[i].col * 16 + x];
}

int hudItem() {
    const int entry = hotbarEntry(s_slot);
    return isItem(entry) ? entry - itemStart() : -1;
}

void hudReplaceItem(int item) {
    if (item < 0 || item >= s_items) return;
    if (s_survival) s_survival->inv[s_slot] = {(int16_t)(ID_ITEM + item), 1};
    else s_hotbar[s_slot] = itemStart() + item;
}

const uint16_t* hudItemIcon(int item) { return s_itemIcons[item]; }

int hudSlot() { return s_slot; }

void hudOpenStation(int station) {
    if (!s_survival) return;
    craftClose(*s_survival);
    s_survival->station = (Station)station;
    s_picked = -1;
}

bool hudIsSurvival() { return s_survival != nullptr; }

void hudSetSurvival(Survival* state) {
    s_survival = state;
    s_picked = -1;
}

const uint8_t* hudFont() { return fontData(); }

void hudShowRespawning() {
    fill(0, 0, 256, 192, hudColor(12, 0, 0));
    drawText(128 - textWidth("Respawning...") / 2, 92, "Respawning...", hudColor(31, 31, 31));
}

void hudRefresh() {
    if (s_survival && s_survival->health <= 0) { drawDeath(); return; }
    drawName();
    if (s_survival) {
        drawBag();
        drawStatus();
    }
    drawHotbar();
}

// Bloco que o espaço selecionado coloca (AIR se for um item que não coloca nada).
uint8_t hudBlock() {
    const int item = hudItem();
    if (item < 0) return hotbarEntry(s_slot) < 0 ? (uint8_t)AIR : s_blocks[hotbarEntry(s_slot)];
    return (ITEMS[item].use == USE_PLACE || ITEMS[item].use == USE_POUR) ? ITEMS[item].block : (uint8_t)AIR;
}
