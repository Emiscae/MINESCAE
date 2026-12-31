#include <string.h>

#include "crafting.h"
#include "blocks.h"
#include "items.h"

namespace {

// Ingredientes e resultados: bloco pelo número, item pelo nome.
struct Ref { int block; const char* item; };
#define B(x) {x, nullptr}
#define I(x) {-1, x}
#define NONE {-1, nullptr}

struct Recipe {
    Ref out;
    uint8_t count;
    const char* rows[3];          // letras; ' ' = vazio
    Ref a, b, c;                  // o que são 'a', 'b' e 'c'
};

int idOf(const Ref& r) {
    if (r.block >= 0) return r.block;
    if (!r.item) return -1;
    for (int i = 0; i < ITEM_COUNT; i++)
        if (strcmp(ITEMS[i].name, r.item) == 0) return ID_ITEM + i;
    return -1;
}

#define WOOL 24
#define IRON_BLOCK 22
#define GOLD_BLOCK 23

#define TOOLS(prefix, m)                                                                   \
    {I(prefix " Pickaxe"), 1, {"aaa", " b ", " b "}, m, I("Stick"), NONE},                 \
    {I(prefix " Axe"), 1, {"aa", "ab", " b"}, m, I("Stick"), NONE},                        \
    {I(prefix " Shovel"), 1, {"a", "b", "b"}, m, I("Stick"), NONE},                        \
    {I(prefix " Sword"), 1, {"a", "a", "b"}, m, I("Stick"), NONE},                         \
    {I(prefix " Hoe"), 1, {"aa", " b", " b"}, m, I("Stick"), NONE}

// Um bloco de 3x3 do material e a volta.
#define STORAGE(block, m)                                  \
    {B(block), 1, {"aaa", "aaa", "aaa"}, m, NONE, NONE},   \
    {m, 9, {"a"}, B(block), NONE, NONE}

const Recipe RECIPES[] = {
    {B(OAK_PLANKS), 4, {"a"}, B(LOG), NONE, NONE},
    {B(OAK_PLANKS), 4, {"a"}, B(BIRCH_LOG), NONE, NONE},
    {B(OAK_PLANKS), 4, {"a"}, B(SPRUCE_LOG), NONE, NONE},
    {I("Stick"), 4, {"a", "a"}, B(OAK_PLANKS), NONE, NONE},
    {B(CRAFTING_TABLE), 1, {"aa", "aa"}, B(OAK_PLANKS), NONE, NONE},
    {B(TORCH), 4, {"a", "b"}, I("Coal"), I("Stick"), NONE},
    TOOLS("Wooden", B(OAK_PLANKS)),
    TOOLS("Stone", B(COBBLESTONE)),
    TOOLS("Iron", I("Iron Ingot")),
    TOOLS("Diamond", I("Diamond")),
    TOOLS("Golden", I("Gold Ingot")),
    {B(FURNACE), 1, {"aaa", "a a", "aaa"}, B(COBBLESTONE), NONE, NONE},
    {B(CHEST), 1, {"aaa", "a a", "aaa"}, B(OAK_PLANKS), NONE, NONE},
    {B(LADDER), 2, {"a a", "aaa", "a a"}, I("Stick"), NONE, NONE},
    {I("Wooden Door"), 1, {"aa", "aa", "aa"}, B(OAK_PLANKS), NONE, NONE},
    {I("Iron Door"), 1, {"aa", "aa", "aa"}, I("Iron Ingot"), NONE, NONE},
    {B(TRAPDOOR), 2, {"aaa", "aaa"}, B(OAK_PLANKS), NONE, NONE},
    {B(STONE_SLAB), 3, {"aaa"}, B(STONE), NONE, NONE},
    {B(SANDSTONE), 1, {"aa", "aa"}, B(SAND), NONE, NONE},
    {I("Bowl"), 4, {"a a", " a "}, B(OAK_PLANKS), NONE, NONE},
    {I("Mushroom Stew"), 1, {"a", "b", "c"}, B(RED_MUSHROOM), B(BROWN_MUSHROOM), I("Bowl")},
    {I("Mushroom Stew"), 1, {"a", "b", "c"}, B(BROWN_MUSHROOM), B(RED_MUSHROOM), I("Bowl")},
    {I("Bread"), 1, {"aaa"}, I("Wheat"), NONE, NONE},
    {I("Sugar"), 1, {"a"}, I("Sugar Canes"), NONE, NONE},
    {I("Paper"), 3, {"aaa"}, I("Sugar Canes"), NONE, NONE},
    {I("Book"), 1, {"a", "a", "a"}, I("Paper"), NONE, NONE},
    {B(BOOKSHELF), 1, {"aaa", "bbb", "aaa"}, B(OAK_PLANKS), I("Book"), NONE},
    {I("Bucket"), 1, {"a a", " a "}, I("Iron Ingot"), NONE, NONE},
    {I("Shears"), 1, {" a", "a "}, I("Iron Ingot"), NONE, NONE},
    {I("Flint and Steel"), 1, {"a ", " b"}, I("Iron Ingot"), I("Flint"), NONE},
    {I("Bow"), 1, {" ab", "a b", " ab"}, I("Stick"), I("String"), NONE},
    {I("Arrow"), 4, {"a", "b", "c"}, I("Flint"), I("Stick"), I("Feather")},
    {B(WOOL), 1, {"aa", "aa"}, I("String"), NONE, NONE},
    {I("Bed"), 1, {"aaa", "bbb"}, B(WOOL), B(OAK_PLANKS), NONE},
    {B(SNOW), 1, {"aa", "aa"}, I("Snowball"), NONE, NONE},
    {B(CLAY), 1, {"aa", "aa"}, I("Clay Ball"), NONE, NONE},
    {B(BRICKS), 1, {"aa", "aa"}, I("Brick"), NONE, NONE},
    {B(GLOWSTONE), 1, {"aa", "aa"}, I("Glowstone Dust"), NONE, NONE},
    {B(TNT), 1, {"aba", "bab", "aba"}, I("Gunpowder"), B(SAND), NONE},
    {B(JACK_O_LANTERN), 1, {"a", "b"}, B(PUMPKIN), B(TORCH), NONE},
    {B(REDSTONE_TORCH), 1, {"a", "b"}, I("Redstone"), I("Stick"), NONE},
    {B(LEVER), 1, {"a", "b"}, I("Stick"), B(COBBLESTONE), NONE},
    {B(RAIL), 16, {"a a", "aba", "a a"}, I("Iron Ingot"), I("Stick"), NONE},
    STORAGE(IRON_BLOCK, I("Iron Ingot")),
    STORAGE(GOLD_BLOCK, I("Gold Ingot")),
    STORAGE(DIAMOND_BLOCK, I("Diamond")),
    STORAGE(LAPIS_BLOCK, I("Lapis Lazuli")),
};

struct Smelt { Ref in, out; };
const Smelt SMELTS[] = {
    {B(COBBLESTONE), B(STONE)}, {B(SAND), B(GLASS)}, {B(IRON_ORE), I("Iron Ingot")},
    {B(GOLD_ORE), I("Gold Ingot")}, {B(LOG), I("Coal")}, {B(BIRCH_LOG), I("Coal")},
    {B(SPRUCE_LOG), I("Coal")}, {B(CACTUS), I("Cactus Green")}, {I("Clay Ball"), I("Brick")},
    {I("Raw Porkchop"), I("Cooked Porkchop")}, {I("Raw Fish"), I("Cooked Fish")},
};

// Quantos itens um combustível assa, em metades (0 = não queima).
int fuelHalves(int id) {
    if (id == idOf(I("Coal"))) return 16;
    if (id == LOG || id == BIRCH_LOG || id == SPRUCE_LOG || id == OAK_PLANKS || id == CRAFTING_TABLE ||
        id == CHEST || id == BOOKSHELF) return 3;
    if (id == idOf(I("Stick"))) return 1;
    return 0;
}

bool matches(const Recipe& r, const int grid[9], bool mirror) {
    // Canto superior esquerdo do que está na grade.
    int left = 3, top = 3, right = -1, bottom = -1;
    for (int i = 0; i < 9; i++) {
        if (grid[i] < 0) continue;
        if (i % 3 < left) left = i % 3;
        if (i % 3 > right) right = i % 3;
        if (i / 3 < top) top = i / 3;
        if (i / 3 > bottom) bottom = i / 3;
    }
    int width = (int)strlen(r.rows[0]), height = 0;
    while (height < 3 && r.rows[height]) height++;
    if (right - left + 1 != width || bottom - top + 1 != height) return false;

    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            const char key = r.rows[y][mirror ? width - 1 - x : x];
            const int want = key == 'a' ? idOf(r.a) : key == 'b' ? idOf(r.b) : key == 'c' ? idOf(r.c) : -1;
            if (grid[(top + y) * 3 + left + x] != want) return false;
        }
    return true;
}

Stack none() { return {-1, 0}; }

// Junta a célula ao inventário; o que não couber fica nela.
void giveBack(Survival& s, Stack& cell) {
    while (cell.count && survivalAdd(s, cell.id, 1)) cell.count--;
    s.changed = true;
}

} // namespace

Stack craftResult(const Survival& s) {
    if (s.station == STATION_FURNACE) {
        const Stack &input = s.grid[0], &fuel = s.grid[1];
        if (!input.count || (s.fuel < 2 && s.fuel + fuel.count * (fuel.count ? fuelHalves(fuel.id) : 0) < 2))
            return none();
        for (const Smelt& m : SMELTS)
            if (idOf(m.in) == input.id) return {(int16_t)idOf(m.out), 1};
        return none();
    }
    int grid[9];
    for (int i = 0; i < 9; i++) grid[i] = s.grid[i].count ? s.grid[i].id : -1;
    for (const Recipe& r : RECIPES)
        if (matches(r, grid, false) || matches(r, grid, true)) return {(int16_t)idOf(r.out), r.count};
    return none();
}

void craftPut(Survival& s, int cell, int slot) {
    Stack &from = s.inv[slot], &to = s.grid[cell];
    if (!from.count) return;
    if (to.count && to.id != from.id) {
        giveBack(s, to);
        if (to.count) return;
    }
    if (to.count >= 64) return;
    to.id = from.id;
    to.count++;
    from.count--;
    s.changed = true;
}

void craftTake(Survival& s, int cell) { giveBack(s, s.grid[cell]); }

bool craftTakeResult(Survival& s) {
    const Stack result = craftResult(s);
    if (!result.count) return false;
    const Survival before = s;                 // sem espaço para tudo: não fabrica
    if (s.station == STATION_FURNACE) {
        while (s.fuel < 2 && s.grid[1].count) {
            s.fuel += fuelHalves(s.grid[1].id);
            s.grid[1].count--;
        }
        s.fuel -= 2;
        s.grid[0].count--;
    } else {
        for (Stack& cell : s.grid)
            if (cell.count) cell.count--;
    }
    if (!survivalAdd(s, result.id, result.count)) {
        s = before;
        return false;
    }
    s.changed = true;
    return true;
}

void craftClose(Survival& s) {
    for (Stack& cell : s.grid) giveBack(s, cell);
    s.station = STATION_INVENTORY;
}
