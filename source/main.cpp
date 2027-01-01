#include <nds.h>
#include <string.h>
#include <time.h>
#include "menu.h"
#include "death.h"
#include "settings.h"
#include "sky.h"
#include "sky_bin.h"
#include "title.h"
#include "survival.h"
#include "crafting.h"
#include "drops.h"
#include "light.h"
#include "items.h"
#include "items_lz_bin.h"
#include "daytime.h"
#include "zombie.h"
#include "mobs.h"
#include "mob_model.h"
#include "mobs_bin.h"
#include "movement.h"
#include "player_model.h"
#include "hud.h"
#include <malloc.h>
#include <stdlib.h>
#include <math.h>
#include <stdio.h>

#include "texture_lz_bin.h"
#include "hud_bin.h"
#include "skins_bin.h"
#include "pack.h"
#include "render.h"
#include "world.h"
#include "biome.h"
#include "multiplayer.h"
#include "gui.h"
#include "prof.h"
#include "physics.h"
#include "target.h"
#include "outline.h"

#define EYE_HEIGHT 1.62f
#define MAX_STEPS  6

///////
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif


PrintConsole bottomScreen;

// Fatores de movimento dentro da teia (os mesmos do Minecraft Java).
///////

// 0 = seed nova a cada partida offline; outro valor fixa o mundo (bom para testes).
const uint32_t FIXED_SEED = 0;
// Tem que ser a mesma do servidor (WORLD_SEED em server.py): define os biomas no cliente.
const uint32_t SERVER_SEED = 64315;

// Seed a partir da data e hora do relógio do DS.
static uint32_t clockSeed() {
    uint32_t v = (uint32_t)time(nullptr);
    // Embaralha para que segundos vizinhos deem mundos bem diferentes.
    v = (v ^ (v >> 16)) * 0x7feb352dU;
    v = (v ^ (v >> 15)) * 0x846ca68bU;
    return v ^ (v >> 16);
}

// Cada toque em um item passa para o próximo da lista.
static void lzDecompress(const u8* in, u8* out);

// Seed digitada: número vale como está; texto vira número como na Beta; vazio = relógio.
static uint32_t seedFromText(const char* text) {
    if (!text[0]) return clockSeed();
    char* end;
    const long long number = strtoll(text, &end, 10);
    if (!*end) return (uint32_t)number;
    uint32_t hash = 0;
    for (; *text; text++) hash = 31 * hash + (uint8_t)*text;
    return hash;
}

// Tela "criar mundo". false = voltar.
static bool createWorld(bool* survival, uint32_t* seed) {
    static char text[24] = "";
    static bool mode = true;
    int cursor = 0;
    while (true) {
        char modeLabel[32], seedLabel[32];
        snprintf(modeLabel, sizeof(modeLabel), "Mode: %s", mode ? "Survival" : "Creative");
        snprintf(seedLabel, sizeof(seedLabel), "Seed: %.14s", text[0] ? text : "random");
        cursor = menuChoose("Create World (B = back)", modeLabel, seedLabel, "Create", cursor);
        if (cursor < 0) return false;
        if (cursor == 0) mode = !mode;
        else if (cursor == 1) menuKeyboard("Seed (empty = random)", text, sizeof(text));
        else break;
    }
    *survival = mode;
    *seed = seedFromText(text);
    return true;
}

// O tile de terra do pacote escolhido (ou o embutido) para o fundo dos menus.
static void loadMenuBackground() {
    u16* atlas = (u16*)malloc(256 * 256 * sizeof(u16));
    if (!atlas) return;
    lzDecompress((const u8*)texture_lz_bin, (u8*)atlas);
    packLoadTerrain(atlas);
    static u16 tile[256];
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) tile[y * 16 + x] = atlas[y * 256 + 2 * 16 + x];
    menuSetBackground(tile);
    titleShow(tile);
    free(atlas);
}

static void chooseLook() {
    int cursor = 0;
    while (true) {
        char pack[32], skin[32];
        snprintf(pack, sizeof(pack), "Pack: %s", packName());
        snprintf(skin, sizeof(skin), "Skin: %s", skinName());
        const char* const labels[4] = {pack, skin, g_fastGraphics ? "Graphics: Fast" : "Graphics: Fancy", "Done"};
        cursor = menuChooseList("Options", labels, 4, cursor);
        if (cursor == 0) { packNext(); loadMenuBackground(); }
        else if (cursor == 1) skinNext();
        else if (cursor == 2) graphicsToggle();
        else break;
    }
    packSave();
}

// ---- câmera (como o F5) -------------------------------------------------------

#define CAMERA_DISTANCE 4.0f

// Ponto livre para a câmera: nada sólido a menos de 0,2 bloco dele.
static bool cameraFits(float x, float y, float z) {
    for (int i = 0; i < 8; i++) {
        const float px = x + ((i & 1) ? 0.2f : -0.2f);
        const float py = y + ((i & 2) ? 0.2f : -0.2f);
        const float pz = z + ((i & 4) ? 0.2f : -0.2f);
        const int bx = (int)floorf(px), by = (int)floorf(py), bz = (int)floorf(pz);
        Aabb b;
        if (blockCollisionBox(worldGetBlock(bx, by, bz), bx, by, bz, &b) && px > b.x0 && px < b.x1 &&
            py > b.y0 && py < b.y1 && pz > b.z0 && pz < b.z1) return false;
    }
    return true;
}

// mode 0 = primeira pessoa, 1 = atrás, 2 = de frente. Devolve os "pés" e ângulos
// com que desenhar a cena (a projeção já deixa a câmera 1 bloco atrás dos olhos).
static void cameraView(int mode, float* x, float* y, float* z, float* rotX, float* rotY) {
    if (mode == 0) return;
    if (mode == 2) { *rotX = -*rotX; *rotY += 180.0f; }
    const float rx = *rotX * (M_PI / 180.0f), ry = *rotY * (M_PI / 180.0f);
    const float fx = sinf(ry) * cosf(rx), fy = -sinf(rx), fz = -cosf(ry) * cosf(rx);
    const float eyeY = *y + EYE_HEIGHT;

    float distance = 0.0f;               // recua até a parede ou até o máximo
    while (distance < CAMERA_DISTANCE) {
        const float next = distance + 0.25f;
        if (!cameraFits(*x - fx * next, eyeY - fy * next, *z - fz * next)) break;
        distance = next;
    }
    *x += fx * (1.0f - distance);
    *y += fy * (1.0f - distance);
    *z += fz * (1.0f - distance);
}

static void showLoading(int done, int total) {
    iprintf("\x1b[11;6HChunks: %d/%d", done, total);
}

// Nasce em terra firme, o mais perto possível de (x, z), dentro do que já carregou.
static void findSpawn(float* x, float* y, float* z) {
    const int startX = (int)floorf(*x), startZ = (int)floorf(*z);
    for (int r = 0; r <= 30; r++)
        for (int dx = -r; dx <= r; dx++)
            for (int dz = -r; dz <= r; dz++) {
                if (abs(dx) != r && abs(dz) != r) continue;      // só a borda do anel
                const int bx = startX + dx, bz = startZ + dz;
                if (!worldIsLoaded(bx, bz)) continue;
                int top = CHUNK_HEIGHT - 3;
                while (top > 0 && !worldIsSolid(bx, top, bz)) top--;
                if (top < 63 || blockIsLiquid(worldGetBlock(bx, top + 1, bz))) continue;
                *x = bx + 0.5f;
                *y = top + 1;
                *z = bz + 0.5f;
                return;
            }
    // Só água por perto: fica boiando no ponto original.
    int top = CHUNK_HEIGHT - 3;
    while (top > 0 && !worldIsSolid(startX, top, startZ)) top--;
    *y = top + 1 > 64 ? top + 1 : 64;
}

// Gera o mundo e só retorna com tudo em volta do jogador pronto.
static bool loadWorld(uint32_t seed, bool server, float* x, float* y, float* z) {
    consoleClear();
    iprintf("\x1b[9;7HLoading world...");
    worldInit(seed, server);
    if (!worldPreload(0, 0, 64, showLoading)) return false;
    findSpawn(x, y, z);
    // O ponto de nascimento pode ter caído em outro chunk: completa a janela dele.
    return worldPreload((int)floorf(*x) >> 4, (int)floorf(*z) >> 4, (int)*y, showLoading);
}

int changedBlockX = -1;
int changedBlockY = -1;
int changedBlockZ = -1;
uint8_t changedBlockType = 0;

// true se alguma parte do corpo do jogador está dentro de uma teia.
// A margem evita contar um bloco em que o jogador apenas encosta.
// Calcula o vetor unitário para onde o jogador está olhando
void getLookDirection(float camRotX, float camRotY, float* dirX, float* dirY, float* dirZ) {
    float radX = camRotX * (M_PI / 180.0f);
    float radY = camRotY * (M_PI / 180.0f);

    // No DS, dependendo de como as matrizes foram invertidas:
    *dirX = sinf(radY) * cosf(radX);
    *dirY = -sinf(radX); // Negativo porque olhar para cima diminui o ângulo no passo anterior
    *dirZ = -cosf(radY) * cosf(radX);
}

static uint32_t s_lookStamp = 0;      // muda quando o mundo pode ter mudado

// Bloco que o jogador está mirando, a partir dos olhos.
bool lookedAtBlock(float x, float y, float z, float camRotX, float camRotY, BlockHit* hit) {
    // O mesmo raio é pedido várias vezes por quadro (contorno, rachadura, quebra).
    static float last[5];
    static uint32_t lastTime = ~0u;
    static BlockHit cached;
    static bool found;
    if (lastTime == s_lookStamp && last[0] == x && last[1] == y && last[2] == z && last[3] == camRotX &&
        last[4] == camRotY) {
        *hit = cached;
        return found;
    }
    float dirX, dirY, dirZ;
    getLookDirection(camRotX, camRotY, &dirX, &dirY, &dirZ);
    found = raycastBlock(x, y + EYE_HEIGHT, z, dirX, dirY, dirZ, hit);
    if (found) cached = *hit;
    lastTime = s_lookStamp;
    last[0] = x; last[1] = y; last[2] = z; last[3] = camRotX; last[4] = camRotY;
    return found;
}

static Survival s_life;
static uint32_t s_roll = 2463534242u;
static uint32_t roll() {
    s_roll ^= s_roll << 13;
    s_roll ^= s_roll >> 17;
    s_roll ^= s_roll << 5;
    return s_roll;
}

// Soco: acerta o animal mirado se ele estiver na frente do bloco, até 4 blocos.
static bool attackMobLookedAt(float x, float y, float z, float camRotX, float camRotY) {
    BlockHit hit;
    const float reach = lookedAtBlock(x, y, z, camRotX, camRotY, &hit) && hit.distance < 4.0f
                            ? hit.distance : 4.0f;
    float dirX, dirY, dirZ;
    getLookDirection(camRotX, camRotY, &dirX, &dirY, &dirZ);
    const int item = hudItem();                    // espadas e ferramentas batem mais
    const Entity* killed = nullptr;
    const bool hitMob = entitiesAttack(x, y + EYE_HEIGHT, z, dirX, dirY, dirZ, reach,
                                       item < 0 ? 1 : ITEMS[item].damage, &killed);
    if (killed && hudIsSurvival()) {
        const Stack drop = mobDrop(killed->type, roll());
        if (drop.count) dropSpawn(killed->x, killed->y + 0.5f, killed->z, drop.id, drop.count);
    }
    return hitMob;
}

// Retorna true se encontrou e quebrou um bloco
bool breakBlockLookedAt(float playerX, float playerY, float playerZ, float camRotX, float camRotY) {
    BlockHit hit;
    if (!lookedAtBlock(playerX, playerY, playerZ, camRotX, camRotY, &hit)) return false;
    if (!worldSetBlock(hit.x, hit.y, hit.z, AIR)) return false;
    changedBlockX = hit.x;
    changedBlockY = hit.y;
    changedBlockZ = hit.z;
    changedBlockType = AIR;
    return true;
}

const uint8_t buildableBlocks[] = {1, 2, 3, 4, 5, 6, 7, 8, WATER, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, SANDSTONE, LAVA, COAL_ORE, IRON_ORE, GOLD_ORE, DIAMOND_ORE, REDSTONE_ORE, LAPIS_ORE, BIRCH_LOG, BIRCH_LEAVES, SPRUCE_LOG, SPRUCE_LEAVES, TALL_GRASS, DEAD_BUSH, DANDELION, ROSE, BROWN_MUSHROOM, RED_MUSHROOM, SUGAR_CANE, PUMPKIN, SNOW_LAYER, FERN, BRICKS, MOSSY_COBBLE, BOOKSHELF, CRAFTING_TABLE, FURNACE, FURNACE_LIT, DISPENSER, CHEST, NOTE_BLOCK, JUKEBOX, SPAWNER, NETHERRACK, SOUL_SAND, GLOWSTONE, JACK_O_LANTERN, LAPIS_BLOCK, DOUBLE_SLAB, PISTON, STICKY_PISTON, STONE_SLAB, FARMLAND, CAKE, BED, TORCH, REDSTONE_TORCH, LEVER, LADDER, WOOD_DOOR, IRON_DOOR, TRAPDOOR, RAIL, POWERED_RAIL, DETECTOR_RAIL, REPEATER, REDSTONE_WIRE, OAK_SAPLING, SPRUCE_SAPLING, BIRCH_SAPLING, WHEAT};
const char* blockNames[] = {"Stone", "Grass", "Dirt", "Bedrock", "Gravel", "Clay", "TNT", "Snow", "Water", "Obsidian", "Block of Diamond", "Sand", "Cobblestone", "Cobweb", "Ice", "Glass", "Log", "Leaves", "Sponge", "Oak Planks", "Cactus", "Block of Iron", "Block of Gold", "White Wool", "Black Wool", "Gray Wool", "Red Wool", "Pink Wool", "Green Wool", "Lime Wool", "Brown Wool", "Yellow Wool", "Blue Wool", "Light Blue Wool", "Purple Wool", "Magenta Wool", "Cyan Wool", "Orange Wool", "Light Gray Wool", "Sandstone", "Lava", "Coal Ore", "Iron Ore", "Gold Ore", "Diamond Ore", "Redstone Ore", "Lapis Ore", "Birch Log", "Birch Leaves", "Spruce Log", "Spruce Leaves", "Tall Grass", "Dead Bush", "Dandelion", "Rose", "Brown Mushroom", "Red Mushroom", "Sugar Cane", "Pumpkin", "Snow Layer", "Fern", "Bricks", "Mossy Cobble", "Bookshelf", "Crafting Table", "Furnace", "Furnace Lit", "Dispenser", "Chest", "Note Block", "Jukebox", "Spawner", "Netherrack", "Soul Sand", "Glowstone", "Jack O Lantern", "Lapis Block", "Double Slab", "Piston", "Sticky Piston", "Stone Slab", "Farmland", "Cake", "Bed", "Torch", "Redstone Torch", "Lever", "Ladder", "Wood Door", "Iron Door", "Trapdoor", "Rail", "Powered Rail", "Detector Rail", "Repeater", "Redstone Wire", "Oak Sapling", "Spruce Sapling", "Birch Sapling", "Wheat"};
static_assert(sizeof(buildableBlocks) / sizeof(buildableBlocks[0]) == sizeof(blockNames) / sizeof(blockNames[0]), "nomes e blocos");

// feetY = altura real dos pés (a dos olhos abaixa ao agachar).
bool placeBlockLookedAt(float playerX, float playerY, float playerZ, float camRotX, float camRotY, uint8_t blockType,
                        float feetY) {
    BlockHit hit;
    if (!lookedAtBlock(playerX, playerY, playerZ, camRotX, camRotY, &hit)) return false;

    // Na neve o bloco entra no lugar dela; nos outros, do lado da face mirada.
    const bool replace = hit.block == SNOW_LAYER;
    if (!replace && !hit.nx && !hit.ny && !hit.nz) return false;
    const int px = hit.x + (replace ? 0 : hit.nx);
    const int py = hit.y + (replace ? 0 : hit.ny);
    const int pz = hit.z + (replace ? 0 : hit.nz);
    const uint8_t there = worldGetBlock(px, py, pz);
    if (!replace && there != AIR && there != SNOW_LAYER && !blockIsLiquid(there)) return false;

    Aabb box;
    const bool intersects =
        blockCollisionBox(blockType, px, py, pz, &box) &&
        playerX - PLAYER_HALF_WIDTH < box.x1 && playerX + PLAYER_HALF_WIDTH > box.x0 &&
        feetY < box.y1 && feetY + PLAYER_HEIGHT > box.y0 &&
        playerZ - PLAYER_HALF_WIDTH < box.z1 && playerZ + PLAYER_HALF_WIDTH > box.z0;

    // Blocos sem colisão podem ser colocados onde o jogador está.
    const bool door = blockType == WOOD_DOOR || blockType == IRON_DOOR;
    if (door && worldGetBlock(px, py + 1, pz) != AIR) return false;
    Aabb placed;
    if (blockCollisionBox(blockType, px, py, pz, &placed) && entitiesIntersect(placed)) return false;
    if (!intersects && worldSetBlock(px, py, pz, blockType)) {
        if (door) worldSetBlock(px, py + 1, pz, blockType + 1);
        changedBlockX = px;
        changedBlockY = py;
        changedBlockZ = pz;
        changedBlockType = blockType;
        return true;
    }
    return false;
}

// Muda um bloco e anota para mandar ao servidor.
static bool changeBlock(int x, int y, int z, uint8_t block) {
    if (!worldSetBlock(x, y, z, block)) return false;
    changedBlockX = x;
    changedBlockY = y;
    changedBlockZ = z;
    changedBlockType = block;
    return true;
}

// Balde vazio: segue a mira até a primeira água ou lava parada e a recolhe.
static bool collectLiquid(float x, float y, float z, float camRotX, float camRotY) {
    float dx, dy, dz;
    getLookDirection(camRotX, camRotY, &dx, &dy, &dz);
    for (float t = 0.0f; t <= REACH; t += 0.1f) {
        const int bx = (int)floorf(x + dx * t), by = (int)floorf(y + EYE_HEIGHT + dy * t),
                  bz = (int)floorf(z + dz * t);
        const uint8_t block = worldGetBlock(bx, by, bz);
        if (block == WATER || block == LAVA) {
            const int filled = findItem(USE_POUR, block);
            if (!changeBlock(bx, by, bz, AIR)) return false;
            hudReplaceItem(filled);
            return true;
        }
        if (block != AIR && !blockIsPassable(block) && !blockIsLiquid(block)) break;
    }
    return false;
}

// Enxada: grama ou terra com ar em cima vira terra arada.
static bool tillBlock(float x, float y, float z, float camRotX, float camRotY) {
    BlockHit hit;
    if (!lookedAtBlock(x, y, z, camRotX, camRotY, &hit)) return false;
    if ((hit.block != GRASS && hit.block != DIRT) || worldGetBlock(hit.x, hit.y + 1, hit.z) != AIR) return false;
    return changeBlock(hit.x, hit.y, hit.z, FARMLAND);
}

// ---- sobrevivência -----------------------------------------------------------

// Encostando em um cacto? (A colisão dele é 1/16 menor que o bloco.)
static bool touchesCactus(const Mover& m) {
    for (int x = (int)floorf(m.x - 0.4f); x <= (int)floorf(m.x + 0.4f); x++)
        for (int y = (int)floorf(m.y - 0.1f); y <= (int)floorf(m.y + 1.8f); y++)
            for (int z = (int)floorf(m.z - 0.4f); z <= (int)floorf(m.z + 0.4f); z++)
                if (worldGetBlock(x, y, z) == CACTUS && m.x + 0.31f > x + 0.0625f && m.x - 0.31f < x + 0.9375f &&
                    m.z + 0.31f > z + 0.0625f && m.z - 0.31f < z + 0.9375f && m.y < y + 0.95f && m.y + 1.8f > y)
                    return true;
    return false;
}

static void lifeTick(Mover& m, float previousY) {
    const int x = (int)floorf(m.x), z = (int)floorf(m.z);
    const uint8_t feet = worldGetBlock(x, (int)floorf(m.y + 0.1f), z);
    const uint8_t head = worldGetBlock(x, (int)floorf(m.y + 1.62f), z);
    SurvivalEnv env;
    env.fallen = previousY - m.y;
    env.onGround = m.onGround;
    env.inLiquid = blockIsLiquid(feet);
    env.softLanding = blockIsWater(feet) || feet == COBWEB || feet == LADDER;
    env.headInWater = blockIsWater(head);
    env.inLava = blockIsLava(feet) || blockIsLava(head);
    env.onCactus = touchesCactus(m);
    env.inVoid = m.y < -16;
    survivalTick(s_life, env);

    float dx, dz;
    const int hits = entitiesTakeHits(&dx, &dz);
    if (hits && s_life.invulnerable == 0 && s_life.health > 0) {
        survivalDamage(s_life, hits);
        m.vx += dx * 0.4f;                   // empurrão
        m.vz += dz * 0.4f;
        m.vy = 0.36f;
        m.onGround = false;
    }
}

// Segurar R: acumula ticks no bloco mirado até quebrar.
struct Digging { int x, y, z, progress, total, pause; };

static bool digTick(Digging& d, const BlockHit* hit, bool slow) {
    if (d.pause > 0) { d.pause--; return false; }
    if (!hit) { d.progress = 0; return false; }
    if (hit->x != d.x || hit->y != d.y || hit->z != d.z) d = {hit->x, hit->y, hit->z, 0, 0, 0};
    d.total = breakTicks(hit->block, hudItem(), slow);
    if (d.total < 0 || ++d.progress < d.total) return false;

    d.progress = 0;
    d.pause = 5;
    if (!worldSetBlock(d.x, d.y, d.z, AIR)) return false;
    s_lookStamp++;
    const Stack drop = canHarvest(hit->block, hudItem()) ? blockDrop(hit->block, roll()) : Stack{-1, 0};
    // Cai no chão; sem lugar para a entidade, vai direto para o inventário.
    if (drop.count && !dropSpawn(d.x + 0.5f, d.y + 0.25f, d.z + 0.5f, drop.id, drop.count))
        survivalAdd(s_life, drop.id, drop.count);
    return true;
}

// RAM livre: o que o heap ainda pode crescer + blocos já liberados dentro dele.
static void printRam() {
    const struct mallinfo info = mallinfo();
    const int totalKb = isDSiMode() ? 16384 : 4096;
    const int freeKb = (int)((getHeapLimit() - getHeapEnd()) + info.fordblks) / 1024;
    iprintf("RAM: %d/%d KB\n", totalKb - freeKb, totalKb);
    iprintf("Free: %d KB  Heap: %d KB\n", freeKb, (int)info.uordblks / 1024);
}

// Cópia na RAM só dos dois tiles animados (água e lava); o atlas fica só na VRAM.
static u16 s_waterTile[16 * 16], s_lavaTile[16 * 16];

// LZ77 (formato da BIOS do DS): 4 bytes de cabeçalho com o tamanho, depois blocos
// de 8 itens, cada um um byte literal ou uma cópia (tamanho 3..18, distância 1..4096).
static void lzDecompress(const u8* in, u8* out) {
    const u32 size = in[1] | (in[2] << 8) | (in[3] << 16);
    in += 4;
    u32 done = 0;
    while (done < size) {
        u8 flags = *in++;
        for (int i = 0; i < 8 && done < size; i++, flags <<= 1) {
            if (!(flags & 0x80)) { out[done++] = *in++; continue; }
            const int length = (in[0] >> 4) + 3;
            const int distance = (((in[0] & 15) << 8) | in[1]) + 1;
            in += 2;
            for (int n = 0; n < length && done < size; n++, done++) out[done] = out[done - distance];
        }
    }
}

// Conteúdo da hotbar/fonte e das skins: o embutido ou o do cartão SD.
static u8 s_hudData[PACK_HUD_BYTES] __attribute__((aligned(4)));
static u8 s_skin[PACK_SKIN_BYTES] __attribute__((aligned(4)));          // a própria

static u8 s_mobSkins[MOB_SKINS * MOB_SKIN_BYTES] __attribute__((aligned(4)));

// Abre o atlas num buffer temporário, envia para a VRAM e libera a RAM.
static bool loadTexture(int atlasTexture) {
    u16* atlas = (u16*)malloc(256 * 256 * sizeof(u16));
    if (!atlas) return false;
    lzDecompress((const u8*)texture_lz_bin, (u8*)atlas);
    memcpy(s_hudData, hud_bin, hud_bin_size < sizeof(s_hudData) ? hud_bin_size : sizeof(s_hudData));
    memcpy(s_skin, skins_bin, PACK_SKIN_BYTES);
    memcpy(s_mobSkins, mobs_bin, sizeof(s_mobSkins));
    u16* items = (u16*)malloc(256 * 256 * sizeof(u16));
    if (items) lzDecompress((const u8*)items_lz_bin, (u8*)items);
    packLoad(atlas, s_hudData, s_skin, s_mobSkins, items);
    if (items) {
        hudLoadItems(items);
        free(items);
    }
    hudSetImages(s_hudData);
    for (int row = 0; row < 16; row++)
        for (int col = 0; col < 16; col++) {
            s_waterTile[row * 16 + col] = atlas[(13 * 16 + row) * 256 + 15 * 16 + col];
            s_lavaTile[row * 16 + col] = atlas[(14 * 16 + row) * 256 + 13 * 16 + col];
        }
    glTexImage2D(0, 0, GL_RGBA, TEXTURE_SIZE_256, TEXTURE_SIZE_256, 0, TEXGEN_TEXCOORD, (u8*)atlas);
    renderInitTileTextures(atlas, atlasTexture);
    hudLoadIcons(atlas, buildableBlocks, blockNames, sizeof(buildableBlocks) / sizeof(buildableBlocks[0]));
    free(atlas);
    return true;
}

// Faz o tile do atlas "correr": copia 16x16 texels deslocados de `shift` linhas.
static void scrollTile(u16* vram, const u16* source, int tileX, int tileY, int shift) {
    const int origin = tileY * 16 * 256 + tileX * 16;
    for (int row = 0; row < 16; row++)
        for (int col = 0; col < 16; col++)
            vram[origin + row * 256 + col] = source[((row - shift) & 15) * 16 + col];
}

// Só reescreve 512 bytes quando o quadro muda (água 7,5x/s, lava 2,5x/s).
void animateLiquids(int textureID, uint32_t vblanks) {
    static int lastWater = -1, lastLava = -1;
    const int water = (vblanks / 8) & 15, lava = (vblanks / 24) & 15;
    if (water == lastWater && lava == lastLava) return;
    u16* vram = (u16*)glGetTexturePointer(textureID);
    if (!vram) return;
    vramSetBankA(VRAM_A_LCD);
    if (water != lastWater) scrollTile(vram, s_waterTile, 15, 13, water);
    if (lava != lastLava) scrollTile(vram, s_lavaTile, 13, 14, lava);
    vramSetBankA(VRAM_A_TEXTURE);
    lastWater = water;
    lastLava = lava;
}

void initBottomScreen() {
    videoSetModeSub(MODE_0_2D);

    // Reserva VRAM C para os backgrounds da tela inferior
    vramSetBankC(VRAM_C_SUB_BG);

    // Inicializa o console
    consoleInit(
        &bottomScreen,
        0,
        BgType_Text4bpp,
        BgSize_T_256x256,
        31,
        0,
        false,
        true
    );

    consoleSelect(&bottomScreen);

    // Fundo cinza escuro
    BG_PALETTE_SUB[0] = RGB15(16, 16, 16);
}

static volatile uint32_t s_vblanks = 0;
static void countVBlank() { s_vblanks = s_vblanks + 1; }

int main()
{
    float y = 66.0f, z = 5.5f, x = 4.5f;
    float sensitivity = 3.0f;
    float camRotX = 0, camRotY = 0;

    int textureID;

    // Inicialização do hardware do DS (Mantido igual)
    videoSetMode(MODE_0_3D);
    glInit();
    glEnable(GL_TEXTURE_2D);
    glViewport(0, 0, 255, 191);
    glEnable(GL_ANTIALIAS);
    glEnable(GL_BLEND);                 // nuvens translúcidas

    initBottomScreen();
    //initGUI();
    
    // Configuração de Fog (Mantido igual)
    glEnable(GL_FOG);
    glFogColor(18, 20, 24, 31);
    glFogOffset(0x7000);
    glFogShift(3);
    for(int i = 0; i < 32; i++) glFogDensity(i, i * 1);

    glClearColor(18, 20, 24, 31);
    glClearPolyID(63);
    glClearDepth(0x7FFF);
    
    vramSetBankA(VRAM_A_TEXTURE);
    glGenTextures(1, &textureID);
    glBindTexture(0, textureID);

    packScan();
    loadMenuBackground();

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(70, 256.0 / 192.0, 0.1, 40);
    gluLookAt(
        0.0, 0.0, 1.0,
        0.0, 0.0, 0.0,
        0.0, 1.0, 0.0
    );

    glFlush(0);                          // tela de cima limpa enquanto o menu está aberto

    uint32_t seed = 0;
    bool server = false;
    bool survival = false;
    while (true) {
        const int mode = menuChoose("MINESCAE", "Singleplayer", "Multiplayer", "Options");
        if (mode == -1) return 0;
        if (mode == -2) continue;
        if (mode == 2) {
            chooseLook();
            continue;
        }
        if (mode == 0) {
            if (!createWorld(&survival, &seed)) continue;
            break;
        }
        bool connected = false;
        while (true) {
            consoleClear();
            iprintf("Connecting to server...\n");
            connected = multiplayerInit();
            if (connected || menuChoose("Failed to connect", "Try again", "Back") != 0) break;
        }
        if (connected) { seed = SERVER_SEED; server = true; break; }
    }

    titleHide();                         // devolve a VRAM A às texturas

    // Só agora, com o pacote escolhido.
    consoleClear();
    iprintf("Loading textures...\n");
    loadTexture(textureID);
    // Os outros usam a skin embutida até a deles chegar do servidor.
    playerModelInit(textureID, (const uint8_t*)skins_bin);
    if (server) multiplayerSendSkin(s_skin);
    mobModelInit(s_mobSkins);
    dropModelInit();
    static u8 skyData[SKY_BYTES] __attribute__((aligned(4)));
    memcpy(skyData, sky_bin, sky_bin_size < sizeof(skyData) ? sky_bin_size : sizeof(skyData));
    packLoadSky(skyData);
    skyInit(skyData);
    renderSetAtlas(textureID);
    glBindTexture(0, textureID);
    glBindTexture(0, textureID);
    entitiesReset();
    mobsReset(seed);
    zombiesReset(seed);
    daytimeReset();
    g_skyDarkness = 0;

    if (!loadWorld(seed, server, &x, &y, &z)) {
        iprintf("\nConnection lost.\nPress <START> to exit.\n");
        while (pmMainLoop()) {
            scanKeys();
            if (keysDown() & KEY_START) break;
            swiWaitForVBlank();
        }
        return 0;
    }
    consoleClear();

    multiplayerWorldReady();

    profInit();
    irqSet(IRQ_VBLANK, countVBlank);
    irqEnable(IRQ_VBLANK);
    uint32_t lastVBlank = s_vblanks;
    int frames = 0;
    bool debugScreen = false;
    int viewMode = 0;
    bool sneaking = false;
    float feetY = y;
    hudSetSneaking(false);
    playerModelSetSkin(0, s_skin);
    Mover mover = {x, y, z, 0, 0, 0, 0, false};
    Mover previous = mover;
    int tickPhase = 0;
    bool jumpPressed = false;
    survivalReset(s_life);
    hudSetSurvival(survival ? &s_life : nullptr);
    const float spawnX = x, spawnY = y, spawnZ = z;
    Digging dig = {0, 0, 0, 0, 0, 0};
    int deathTicks = 0;              // 0 = vivo
    bool digging = true;             // false enquanto o R acertou um mob
    hudShow();
    uint32_t lastStep = s_vblanks;

    while (pmMainLoop())
    {
        // ==========================================
        // 1. INPUTS & VETORES DE DIREÇÃO
        // ==========================================
        scanKeys();
        u16 keys = keysHeld();
        u16 keysD = keysDown();

        // Passo fixo: a simulação roda uma vez para cada VBlank (1/60 s) que passou,
        // assim a velocidade do jogo não depende do FPS. O limite evita um salto
        // enorme depois de uma travada (abaixo de 10 FPS o jogo volta a desacelerar).
        const uint32_t now = s_vblanks;
        int steps = (int)(now - lastStep);
        lastStep = now;
        if (steps < 1) steps = 1;
        if (steps > MAX_STEPS) steps = MAX_STEPS;

        if (keysD & KEY_START) jumpPressed = true;     // não perde um toque curto entre ticks

        for (int step = 0; step < steps; step++) {
            // Rotação da Câmera
            if (keys & KEY_Y) camRotY -= sensitivity;
            if (keys & KEY_A) camRotY += sensitivity;
            if (keys & KEY_X && camRotX >= -90) camRotX -= sensitivity;
            if (keys & KEY_B && camRotX <= 90)  camRotX += sensitivity;

            // Movimento a 20 ticks por segundo (um a cada 3 passos de 1/60 s).
            if (++tickPhase >= 3) {
                tickPhase = 0;
                previous = mover;
                if (!survival || s_life.health > 0)
                    movementTick(mover,
                                 ((keys & KEY_UP) ? 1 : 0) - ((keys & KEY_DOWN) ? 1 : 0),
                                 ((keys & KEY_RIGHT) ? 1 : 0) - ((keys & KEY_LEFT) ? 1 : 0),
                                 (keys & KEY_START) || jumpPressed, camRotY * (M_PI / 180.0f), sneaking);
                else {
                    movementTick(mover, 0, 0, false, 0.0f);
                    deathTicks++;
                }
                if (!server) {
                    daytimeTick();
                    mobsSpawn(mover.x, mover.z);
                    zombiesSpawn(mover.x, mover.y, mover.z);
                    entitiesTick(mover.x, mover.y, mover.z);
                }
                if (survival && s_life.health > 0) {
                    lifeTick(mover, previous.y);
                    if (s_life.health <= 0) {          // acabou de morrer
                        deathTicks = 1;
                        sneaking = false;
                        hudSetSneaking(false);
                        dig.progress = 0;
                        dropsScatter(s_life, mover.x, mover.y, mover.z);
                    }
                    dropsCollect(s_life, mover.x, mover.y, mover.z);
                    if ((keys & KEY_R) && digging) {
                        BlockHit hit;
                        const bool aimed = lookedAtBlock(mover.x, mover.y - mover.stepOffset, mover.z,
                                                         camRotX, camRotY, &hit);
                        if (digTick(dig, aimed ? &hit : nullptr, !mover.onGround)) {
                            s_life.changed = true;
                        }
                    } else {
                        dig.progress = 0;
                    }
                } else {
                    float dx, dz;
                    entitiesTakeHits(&dx, &dz);      // sem vida para perder
                }
                jumpPressed = false;
            }
        }
        // A tela anda mais rápido que os ticks: mostra um ponto entre o anterior e o atual.
        const float blend = tickPhase / 3.0f;
        x = previous.x + (mover.x - previous.x) * blend;
        z = previous.z + (mover.z - previous.z) * blend;
        feetY = previous.y + (mover.y - previous.y) * blend;
        y = feetY -
            (previous.stepOffset + (mover.stepOffset - previous.stepOffset) * blend);

        const bool alive = !survival || s_life.health > 0;
        if (!(keys & KEY_R)) digging = true;
        if (alive && (keysD & KEY_R)) {
            if (attackMobLookedAt(x, y, z, camRotX, camRotY)) digging = false;
            else if (!survival && breakBlockLookedAt(x, y, z, camRotX, camRotY)) {
                s_lookStamp++;
                multiplayerSendBlock(changedBlockX, changedBlockY, changedBlockZ, changedBlockType);
            }
        }
        // L numa mesa de trabalho ou fornalha abre a tela dela (agachado, coloca bloco).
        bool opened = false;
        BlockHit station;
        if (survival && alive && (keysD & KEY_L) && !sneaking &&
            lookedAtBlock(x, y, z, camRotX, camRotY, &station) &&
            (station.block == CRAFTING_TABLE || station.block == FURNACE || station.block == FURNACE_LIT)) {
            hudOpenStation(station.block == CRAFTING_TABLE ? STATION_TABLE : STATION_FURNACE);
            opened = true;
            debugScreen = false;
            hudShow();
        }
        if (!opened && alive && (keysD & KEY_L) && !(survival && survivalEat(s_life, hudSlot()))) {
            const int item = hudItem();
            const ItemUse use = item < 0 ? USE_PLACE : ITEMS[item].use;
            bool changed = false, swapped = false;
            if (use == USE_BUCKET) {
                changed = swapped = collectLiquid(x, y, z, camRotX, camRotY);
            } else if (use == USE_HOE) {
                changed = tillBlock(x, y, z, camRotX, camRotY);
            } else if (hudBlock() != AIR) {
                changed = placeBlockLookedAt(x, y, z, camRotX, camRotY, hudBlock(), feetY);
                if (changed && use == USE_POUR) {          // o balde esvazia
                    hudReplaceItem(findItem(USE_BUCKET, AIR));
                    swapped = true;
                }
            }
            if (survival && changed && use == USE_PLACE) survivalUse(s_life, hudSlot());
            if (survival && swapped) s_life.changed = true;
            if (changed) s_lookStamp++;
            if (swapped && !debugScreen) hudRefresh();
            if (changed) {
                multiplayerSendBlock(changedBlockX, changedBlockY, changedBlockZ, changedBlockType);
                if ((changedBlockType == WOOD_DOOR || changedBlockType == IRON_DOOR) &&
                    changedBlockY + 1 < CHUNK_HEIGHT) {
                    multiplayerSendBlock(changedBlockX, changedBlockY + 1, changedBlockZ, changedBlockType + 1);
                }
            }
        }
        // SELECT liga e desliga o agachar (o botão da tela faz o mesmo).
        if (keysD & KEY_SELECT) {
            sneaking = !sneaking;
            hudSetSneaking(sneaking);
            //if (!debugScreen) hudShow();
        }

        // Morto: START, ou a caneta no botão (vale enquanto encostada, não só no
        // primeiro quadro, quando a posição ainda pode não ter sido lida).
        bool respawn = false;
        if (survival && s_life.health <= 0) {
            if (keysD & KEY_START) respawn = true;
            if (!debugScreen && (keys & KEY_TOUCH)) {
                touchPosition touch;
                touchRead(&touch);
                if (hudTouch(touch.px, touch.py) == HUD_RESPAWN) respawn = true;
            }
        }

        // Tela de baixo: caneta na hotbar/inventário; no debug, um toque volta.
        if (keysD & KEY_TOUCH) {
            if (debugScreen) {
                debugScreen = false;
                hudShow();
            } else {
                touchPosition touch;
                touchRead(&touch);
                const HudAction action = hudTouch(touch.px, touch.py);
                if (action == HUD_RESPAWN) respawn = true;
                if (action == HUD_VIEW) {
                    viewMode = (viewMode + 1) % 3;
                    playerModelReset(0);
                }
                if (action == HUD_SNEAK) {
                    sneaking = !sneaking;
                    hudSetSneaking(sneaking);
                    hudShow();
                }
                if (action == HUD_DEBUG) {
                    debugScreen = true;
                    initBottomScreen();          // volta ao console (o bitmap usou a VRAM dele)
                    profResetPeaks();
                }
            }
        }

        if (respawn) {
            hudShowRespawning();                 // aviso: recarregar pode demorar
            mover = {spawnX, spawnY, spawnZ, 0, 0, 0, 0, false};
            previous = mover;
            // Só recarrega se o ponto de nascimento saiu do mundo carregado.
            if (!worldIsLoaded((int)floorf(spawnX), (int)floorf(spawnZ)))
                worldPreload((int)floorf(spawnX) >> 4, (int)floorf(spawnZ) >> 4, (int)spawnY);
            entitiesRemoveMobs();
            craftClose(s_life);
            deathTicks = 0;
            playerModelReset(0);
            s_life.health = MAX_HEALTH;          // o inventário fica
            s_life.air = MAX_AIR;
            s_life.fall = 0;
            debugScreen = false;
            hudShow();
            lastStep = s_vblanks;
        }

        // A tela de baixo acompanha vida e inventário.
        if (survival && s_life.changed) {
            s_life.changed = false;
            if (s_life.health <= 0) {
                debugScreen = false;
                hudShow();
            } else if (!debugScreen) {
                hudRefresh();
            }
        }

        const uint32_t netStart = profNow();
        multiplayerUpdate(x, feetY, z, camRotX, camRotY, sneaking);
        profAdd(PROF_NET, netStart);

        // Streaming de chunks: gera/remonta um pouco por frame conforme o jogador anda
        worldUpdate(x, y, z);
        const uint32_t liquidStart = profNow();
        worldTickWater(s_vblanks);
        profAdd(PROF_LIQUID, liquidStart);

        // Olhos dentro de um líquido: neblina e fundo da cor dele.
        const uint8_t eyeBlock = worldGetBlock((int)floorf(x), (int)floorf(y + EYE_HEIGHT), (int)floorf(z));
        if (blockIsLava(eyeBlock)) {
            glFogColor(24, 7, 0, 31);
            glClearColor(24, 7, 0, 31);
            glFogOffset(0x4000);
        } else if (blockIsWater(eyeBlock)) {
            glFogColor(3, 6, 18, 31);
            glClearColor(3, 6, 18, 31);
            glFogOffset(0x6000);
        } else {
            int r, g, b;
            daytimeSkyColor(&r, &g, &b);
            glFogColor(r, g, b, 31);
            glClearColor(r, g, b, 31);
            glFogOffset(0x7000);
        }

        // ==========================================
        // 4. MATRIZES E MATERIAIS GL
        // ==========================================
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity(); 

        // Aplica transformações da câmera
        float viewX = x, viewY = y, viewZ = z, viewRotX = camRotX, viewRotY = camRotY;
        // Morto, a câmera vai para trás e olha um pouco de cima.
        const bool dead = survival && s_life.health <= 0;
        const int shownView = dead ? 1 : viewMode;
        if (dead) viewRotX = 30.0f;
        cameraView(shownView, &viewX, &viewY, &viewZ, &viewRotX, &viewRotY);
        glRotatef32i(degreesToAngle(viewRotX), inttof32(1), 0, 0);
        glRotatef32i(degreesToAngle(viewRotY), 0, inttof32(1), 0);
        glTranslatef32(floattof32(-viewX), floattof32(-(viewY + EYE_HEIGHT)), floattof32(-viewZ));

        glMatrixMode(GL_TEXTURE);
        glLoadIdentity();
        
        glMatrixMode(GL_MODELVIEW);
        glMaterialf(GL_AMBIENT, RGB15(31,31,31));  
        glMaterialf(GL_DIFFUSE, RGB15(31,31,31));  
        glMaterialf(GL_SPECULAR, RGB15(0,0,0));    
        glMaterialf(GL_EMISSION, RGB15(31,31,31)); 
        glMaterialShinyness();

        glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);

        // ==========================================
        // 5. RENDER E SINCRONISMO
        // ==========================================
        glBindTexture(0, textureID);
        const uint32_t drawStart = profNow();
        BlockHit looked;                 // antes do mundo: não some se faltar polígono
        if (!dead && lookedAtBlock(x, y, z, camRotX, camRotY, &looked)) {
            drawBlockOutline(looked);
            if (survival && dig.progress > 0 && dig.total > 0 && looked.x == dig.x && looked.y == dig.y &&
                looked.z == dig.z)
                drawBlockCrack(looked, dig.progress * 10 / dig.total);
        }
        if (dead) deathOverlayDraw();
        // Morto, o corpo tomba (0,6 s), fica um instante no chão e some, como os mobs.
        if (shownView && !(dead && deathTicks >= 20)) {     // o próprio boneco
            playerModelDraw(0, x, feetY, z, (180.0f - camRotY) * (M_PI / 180.0f), camRotX, true, sneaking, dead ? deathTicks : 0);
            playerModelFinish();
        }
        worldSetSkyDarkness(daytimeSkyDarkness());
        if (!blockIsLiquid(eyeBlock)) skyDraw(viewX, viewY + EYE_HEIGHT, viewZ, s_vblanks);
        multiplayerRenderPlayers();
        entitiesRender(tickPhase / 3.0f, viewX, viewZ, viewRotY, textureID);
        glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
        worldRender(viewX, viewY, viewZ, viewRotX, viewRotY);
        profAdd(PROF_DRAW, drawStart);

        if (!shownView) drawCrosshair();
        //drawGUI();

        profFrame();

        // Os contadores só valem depois que o motor de geometria termina a fila.
        while (GFX_STATUS & BIT(27)) {}
        const int polygons = GFX_POLYGON_RAM_USAGE, vertices = GFX_VERTEX_RAM_USAGE;
        glFlush(0);
        swiWaitForVBlank();
        animateLiquids(textureID, s_vblanks);      // logo no início do VBlank
        playerModelUpload();
        s_lookStamp++;

        // Debug: escrever no console custa tempo, então só 4 vezes por segundo ou menos.
        if (++frames < 15) continue;
        const uint32_t elapsed = s_vblanks - lastVBlank;
        const int fps = elapsed ? (int)(60 * frames / elapsed) : 60;
        lastVBlank = s_vblanks;
        frames = 0;
        if (!debugScreen) continue;

        consoleClear();
        iprintf("FPS: %d  ", fps);
        iprintf("X: %d\nY: %d\nZ: %d\n", (int)floorf(x), (int)y, (int)floorf(z));
        iprintf("Chunk: %d,%d  Pending: %d%s\n", (int)floorf(x) >> 4, (int)floorf(z) >> 4,
                worldPendingChunkCount(x, z), worldGenerating() ? " (gen)" : "");
        iprintf("Ground: %s\n", mover.onGround ? "Yes" : "No");
        iprintf("Biome: %s\n", biomeName((int)floorf(x), (int)floorf(z)));
        iprintf("Network: %s (ID %u)\n", multiplayerTransportOpen() ?
            (multiplayerConnected() ? "online" : "connecting") :
            (worldConnectionLost() ? "LOST" : "offline"),
            multiplayerPlayerId());
        iprintf("Mode: %s  Seed: %lu\n", isDSiMode() ? "DSi" : "DS", (unsigned long)seed);
        printRam();
        iprintf("Mobs: %d Zombies: %d Time: %d\n", mobsCount(), zombiesCount(), daytimeNow());
        iprintf("%s\n", packStatus());
        int others = 0;                     // jogadores que o servidor diz estarem aqui
        for (int id = 1; id <= MULTIPLAYER_MAX_PLAYERS; id++) others += multiplayerPlayers()[id].active;
        iprintf("Players: %d\n", others);
        iprintf("Poly %d/2048 Vert %d/6144\n", polygons, vertices);
        profPrint();
    }

    return 0;
}
