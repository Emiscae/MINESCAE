#include <math.h>
#include <string.h>

#include "survival.h"
#include "blocks.h"
#include "items.h"
#include "entity.h"

namespace {

int maxStack(int id) {
    if (id < ID_ITEM) return 64;
    const Item& item = ITEMS[id - ID_ITEM];
    // Ferramentas, armaduras, baldes, portas, cama e sopa não empilham.
    static const char* const SINGLE[] = {"Sword", "Shovel", "Pickaxe", "Axe", "Hoe", "Helmet", "Cap", "Chestplate",
                                         "Tunic", "Leggings", "Pants", "Boots", "Bucket", "Door", "Bed", "Stew",
                                         "Cake", "Bow", "Rod", "Disc", "Minecart", "Boat"};
    for (const char* word : SINGLE)
        if (strstr(item.name, word)) return 1;
    return 64;
}

int itemNamed(const char* name) {
    for (int i = 0; i < ITEM_COUNT; i++)
        if (strcmp(ITEMS[i].name, name) == 0) return ID_ITEM + i;
    return -1;
}

Stack stack(int id, int count) { return {(int16_t)id, (uint8_t)(id < 0 ? 0 : count)}; }

} // namespace

void survivalReset(Survival& s) {
    memset(&s, 0, sizeof(s));
    s.health = MAX_HEALTH;
    s.air = MAX_AIR;
    s.changed = true;
}

void survivalDamage(Survival& s, int amount) {
    if (amount <= 0 || s.invulnerable > 0 || s.health <= 0) return;
    s.health = s.health > amount ? s.health - amount : 0;
    s.invulnerable = 10;
    s.changed = true;
}

void survivalTick(Survival& s, const SurvivalEnv& e) {
    if (s.health <= 0) return;
    if (s.invulnerable > 0) s.invulnerable--;

    // Queda: um ponto por bloco além dos três primeiros.
    if (e.softLanding) s.fall = 0;
    else if (e.fallen > 0) s.fall += e.fallen;
    if (e.onGround) {
        if (s.fall > 3.0f) {
            s.invulnerable = 0;
            survivalDamage(s, (int)ceilf(s.fall - 3.01f));
        }
        s.fall = 0;
    }

    const int bubbles = (s.air + 29) / 30;
    if (e.headInWater) {
        if (--s.air <= -20) {                       // sem ar: 2 de dano por segundo
            s.air = 0;
            survivalDamage(s, 2);
        }
    } else {
        s.air = MAX_AIR;
    }
    if (bubbles != (s.air + 29) / 30) s.changed = true;

    if (e.inLava) survivalDamage(s, 4);
    if (e.onCactus) survivalDamage(s, 1);
    if (e.inVoid) survivalDamage(s, 4);
}

bool survivalAdd(Survival& s, int id, int count) {
    if (id < 0 || count <= 0) return true;
    const int limit = maxStack(id);
    for (int pass = 0; pass < 2 && count > 0; pass++)      // primeiro completa pilhas
        for (int i = 0; i < INV_SLOTS && count > 0; i++) {
            Stack& slot = s.inv[i];
            if (pass == 0 ? (slot.count == 0 || slot.id != id) : slot.count != 0) continue;
            const int room = limit - slot.count, n = count < room ? count : room;
            if (n <= 0) continue;
            slot.id = (int16_t)id;
            slot.count = (uint8_t)(slot.count + n);
            count -= n;
            s.changed = true;
        }
    return count == 0;
}

void survivalUse(Survival& s, int slot) {
    if (s.inv[slot].count) s.inv[slot].count--;
    s.changed = true;
}

void survivalSwap(Survival& s, int a, int b) {
    Stack &from = s.inv[a], &to = s.inv[b];
    if (a != b && from.count && to.count && from.id == to.id) {
        const int room = maxStack(to.id) - to.count, n = from.count < room ? from.count : room;
        to.count = (uint8_t)(to.count + n);
        from.count = (uint8_t)(from.count - n);
    } else {
        const Stack t = from;
        from = to;
        to = t;
    }
    s.changed = true;
}

bool survivalEat(Survival& s, int slot) {
    static const struct { const char* name; int heal; } FOOD[] = {
        {"Apple", 4}, {"Golden Apple", 42}, {"Bread", 5}, {"Mushroom Stew", 10}, {"Raw Porkchop", 3},
        {"Cooked Porkchop", 8}, {"Raw Fish", 2}, {"Cooked Fish", 5}, {"Cookie", 1}};
    const Stack& held = s.inv[slot];
    if (!held.count || held.id < ID_ITEM || s.health >= MAX_HEALTH) return false;
    for (const auto& food : FOOD) {
        if (strcmp(ITEMS[held.id - ID_ITEM].name, food.name) != 0) continue;
        s.health = s.health + food.heal > MAX_HEALTH ? MAX_HEALTH : s.health + food.heal;
        const bool stew = food.heal == 10;
        survivalUse(s, slot);
        if (stew) s.inv[slot] = stack(itemNamed("Bowl"), 1);
        return true;
    }
    return false;
}

struct Material { float hardness; char tool; };

static Material materialOf(uint8_t block) {
    float hardness = 1.0f;
    char tool = 0;
    switch (block) {
        case BEDROCK: hardness = -1; break;
        case STONE: hardness = 1.5f; tool = 'P'; break;
        case COBBLESTONE: case MOSSY_COBBLE: case BRICKS: case DOUBLE_SLAB: case STONE_SLAB:
            hardness = 2; tool = 'P'; break;
        case SANDSTONE: hardness = 0.8f; tool = 'P'; break;
        case COAL_ORE: case IRON_ORE: case GOLD_ORE: case DIAMOND_ORE: case REDSTONE_ORE: case LAPIS_ORE:
        case LAPIS_BLOCK: hardness = 3; tool = 'P'; break;
        case DIAMOND_BLOCK: case IRON_DOOR: case IRON_DOOR_TOP: case SPAWNER: hardness = 5; tool = 'P'; break;
        case OBSIDIAN: hardness = 10; tool = 'P'; break;
        case FURNACE: case FURNACE_LIT: case DISPENSER: hardness = 3.5f; tool = 'P'; break;
        case ICE: hardness = 0.5f; tool = 'P'; break;
        case NETHERRACK: hardness = 0.4f; tool = 'P'; break;
        case LOG: case BIRCH_LOG: case SPRUCE_LOG: case OAK_PLANKS: case CHEST: case CRAFTING_TABLE:
            hardness = 2; tool = 'A'; break;
        case BOOKSHELF: hardness = 1.5f; tool = 'A'; break;
        case WOOD_DOOR: case WOOD_DOOR_TOP: case TRAPDOOR: hardness = 3; tool = 'A'; break;
        case PUMPKIN: case JACK_O_LANTERN: hardness = 1; tool = 'A'; break;
        case GRASS: case GRAVEL: case CLAY: case FARMLAND: hardness = 0.6f; tool = 'S'; break;
        case DIRT: case SAND: case SOUL_SAND: hardness = 0.5f; tool = 'S'; break;
        case SNOW: hardness = 0.2f; tool = 'S'; break;
        case SNOW_LAYER: hardness = 0.1f; tool = 'S'; break;
        case COBWEB: hardness = 4; tool = 'W'; break;
        case LEAVES: case BIRCH_LEAVES: case SPRUCE_LEAVES: hardness = 0.2f; break;
        case GLASS: case GLOWSTONE: case BED: hardness = 0.3f; break;
        case CACTUS: case LADDER: hardness = 0.4f; break;
        case CAKE: case SPONGE: hardness = 0.5f; break;
        case RAIL: case POWERED_RAIL: case DETECTOR_RAIL: hardness = 0.7f; break;
        case TNT: case TORCH: case REDSTONE_TORCH: case REDSTONE_WIRE: case REPEATER: hardness = 0; break;
        default:
            if (blockIsPlant(block)) hardness = 0;
            if (block >= 24 && block <= 39) hardness = 0.8f;                 // lã
            if (block == 22 || block == 23) { hardness = 5; tool = 'P'; }    // blocos de ferro e ouro
            break;
    }

    return {hardness, tool};
}

// 1 madeira/ouro, 2 pedra, 3 ferro, 4 diamante.
static int tierOf(const char* name) {
    return strstr(name, "Stone") ? 2 : strstr(name, "Iron") ? 3 : strstr(name, "Diamond") ? 4 : 1;
}

bool canHarvest(uint8_t block, int item) {
    const char tool = materialOf(block).tool;
    if (block == COBWEB) return item >= 0 && strstr(ITEMS[item].name, "Sword");
    if (block == SNOW || block == SNOW_LAYER) return item >= 0 && strstr(ITEMS[item].name, "Shovel");
    if (tool != 'P' || block == ICE) return true;
    if (item < 0 || !strstr(ITEMS[item].name, "Pickaxe")) return false;
    int need = 1;
    if (block == IRON_ORE || block == LAPIS_ORE || block == LAPIS_BLOCK || block == 22) need = 2;
    if (block == GOLD_ORE || block == DIAMOND_ORE || block == REDSTONE_ORE || block == DIAMOND_BLOCK ||
        block == 23) need = 3;
    if (block == OBSIDIAN) need = 4;
    return tierOf(ITEMS[item].name) >= need;
}

int breakTicks(uint8_t block, int item, bool slow) {
    const Material material = materialOf(block);
    const float hardness = material.hardness;
    const char tool = material.tool;
    if (hardness < 0) return -1;
    if (hardness == 0) return 1;

    float speed = 1.0f;
    if (item >= 0 && tool) {
        const char* name = ITEMS[item].name;
        const bool right = (tool == 'P' && strstr(name, "Pickaxe")) || (tool == 'A' && strstr(name, " Axe")) ||
                           (tool == 'S' && strstr(name, "Shovel")) || (tool == 'W' && strstr(name, "Sword"));
        if (right)
            speed = strstr(name, "Wooden") ? 2 : strstr(name, "Stone") ? 4 : strstr(name, "Iron") ? 6
                    : strstr(name, "Diamond") ? 8 : 12;
    }
    // O que não dá para colher demora muito mais.
    const bool harvest = canHarvest(block, item);
    if (slow) speed /= 5.0f;                               // na água ou no ar
    const int ticks = (int)ceilf(hardness * (harvest ? 30.0f : 100.0f) / speed);
    return ticks < 1 ? 1 : ticks;
}

Stack blockDrop(uint8_t block, uint32_t roll) {
    switch (block) {
        case STONE: return stack(COBBLESTONE, 1);
        case GRASS: case FARMLAND: return stack(DIRT, 1);
        case COAL_ORE: return stack(itemNamed("Coal"), 1);
        case DIAMOND_ORE: return stack(itemNamed("Diamond"), 1);
        case REDSTONE_ORE: return stack(itemNamed("Redstone"), 4 + roll % 2);
        case LAPIS_ORE: return stack(itemNamed("Lapis Lazuli"), 4 + roll % 5);
        case CLAY: return stack(itemNamed("Clay Ball"), 4);
        case GLOWSTONE: return stack(itemNamed("Glowstone Dust"), 2 + roll % 3);
        case GRAVEL: return roll % 10 == 0 ? stack(itemNamed("Flint"), 1) : stack(GRAVEL, 1);
        case COBWEB: return stack(itemNamed("String"), 1);
        case TALL_GRASS: case FERN: return stack(itemNamed("Seeds"), roll % 8 == 0 ? 1 : 0);
        case LEAVES: return stack(OAK_SAPLING, roll % 20 == 0 ? 1 : 0);
        case SPRUCE_LEAVES: return stack(SPRUCE_SAPLING, roll % 20 == 0 ? 1 : 0);
        case BIRCH_LEAVES: return stack(BIRCH_SAPLING, roll % 20 == 0 ? 1 : 0);
        case SUGAR_CANE: return stack(itemNamed("Sugar Canes"), 1);
        case WHEAT: return stack(itemNamed("Wheat"), 1);
        case WOOD_DOOR: case WOOD_DOOR_TOP: return stack(itemNamed("Wooden Door"), 1);
        case IRON_DOOR: case IRON_DOOR_TOP: return stack(itemNamed("Iron Door"), 1);
        case BED: return stack(itemNamed("Bed"), 1);
        case REPEATER: return stack(itemNamed("Redstone Repeater"), 1);
        case REDSTONE_WIRE: return stack(itemNamed("Redstone"), 1);
        case DOUBLE_SLAB: return stack(STONE_SLAB, 2);
        case FURNACE_LIT: return stack(FURNACE, 1);
        case GLASS: case ICE: case BOOKSHELF: case SPAWNER: case CAKE: case SNOW_LAYER: case DEAD_BUSH:
            return stack(-1, 0);
        default: return stack(block, 1);
    }
}

Stack mobDrop(int type, uint32_t roll) {
    const int n = roll % 3;
    switch (type) {
        case ENTITY_PIG: return stack(itemNamed("Raw Porkchop"), n);
        case ENTITY_COW: return stack(itemNamed("Leather"), n);
        case ENTITY_SHEEP: return stack(24, 1);              // lã branca
        case ENTITY_CHICKEN: case ENTITY_ZOMBIE: return stack(itemNamed("Feather"), n);
        default: return stack(-1, 0);
    }
}
