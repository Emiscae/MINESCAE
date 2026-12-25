#pragma once
#include <stdint.h>

// IDs de blocos (1..39 são os que o projeto já usava; 40+ vieram com o gerador Beta).
enum BlockID : uint8_t {
    AIR = 0, STONE = 1, GRASS = 2, DIRT = 3, BEDROCK = 4, GRAVEL = 5, CLAY = 6, TNT = 7,
    SNOW = 8, WATER = 9, OBSIDIAN = 10, DIAMOND_BLOCK = 11, SAND = 12, COBBLESTONE = 13,
    COBWEB = 14, ICE = 15, GLASS = 16, LOG = 17, LEAVES = 18, SPONGE = 19, OAK_PLANKS = 20,
    CACTUS = 21,
    SANDSTONE = 40, LAVA, COAL_ORE, IRON_ORE, GOLD_ORE, DIAMOND_ORE, REDSTONE_ORE, LAPIS_ORE,
    BIRCH_LOG, BIRCH_LEAVES, SPRUCE_LOG, SPRUCE_LEAVES, TALL_GRASS, DEAD_BUSH, DANDELION,
    ROSE, BROWN_MUSHROOM, RED_MUSHROOM, SUGAR_CANE, PUMPKIN, SNOW_LAYER, FERN,
    // Demais blocos do atlas
    BRICKS, MOSSY_COBBLE, BOOKSHELF, CRAFTING_TABLE, FURNACE, FURNACE_LIT, DISPENSER, CHEST,
    NOTE_BLOCK, JUKEBOX, SPAWNER, NETHERRACK, SOUL_SAND, GLOWSTONE, JACK_O_LANTERN, LAPIS_BLOCK,
    DOUBLE_SLAB, PISTON, STICKY_PISTON,
    STONE_SLAB, FARMLAND, CAKE, BED, TORCH, REDSTONE_TORCH, LEVER, LADDER, WOOD_DOOR, WOOD_DOOR_TOP,
    IRON_DOOR, IRON_DOOR_TOP, TRAPDOOR, RAIL, POWERED_RAIL, DETECTOR_RAIL, REPEATER, REDSTONE_WIRE,
    OAK_SAPLING, SPRUCE_SAPLING, BIRCH_SAPLING, WHEAT,
    BLOCK_ID_END
};

inline bool blockIsPlant(uint8_t b) {
    return (b >= TALL_GRASS && b <= SUGAR_CANE) || b == FERN || (b >= OAK_SAPLING && b <= WHEAT);
}
inline bool blockIsLeaves(uint8_t b) { return b == LEAVES || b == BIRCH_LEAVES || b == SPRUCE_LEAVES; }
// Peças finas que se apoiam no bloco de baixo e são atravessáveis.
inline bool blockIsAttachment(uint8_t b) {
    return b == TORCH || b == REDSTONE_TORCH || b == LEVER || (b >= RAIL && b <= REDSTONE_WIRE);
}
// Blocos que o jogador atravessa.
inline bool blockIsPassable(uint8_t b) {
    return b == AIR || b == COBWEB || b == SNOW_LAYER || b == LADDER || blockIsPlant(b) || blockIsAttachment(b);
}
// Blocos que não ocupam o cubo inteiro (nunca escondem a face do vizinho).
inline bool blockIsPartial(uint8_t b) { return b == SNOW_LAYER || (b >= STONE_SLAB && b <= REDSTONE_WIRE); }
