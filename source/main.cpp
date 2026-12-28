#include <nds.h>
#include <string.h>
#include <time.h>
#include "menu.h"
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
static void chooseLook() {
    int cursor = 0;
    while (true) {
        char pack[32], skin[32];
        snprintf(pack, sizeof(pack), "Pack: %s", packName());
        snprintf(skin, sizeof(skin), "Skin: %s", skinName());
        cursor = menuChoose("Textures & Skin", pack, skin, "Done", cursor);
        if (cursor == 0) packNext();
        else if (cursor == 1) skinNext();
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

// Bloco que o jogador está mirando, a partir dos olhos.
bool lookedAtBlock(float x, float y, float z, float camRotX, float camRotY, BlockHit* hit) {
    float dirX, dirY, dirZ;
    getLookDirection(camRotX, camRotY, &dirX, &dirY, &dirZ);
    return raycastBlock(x, y + EYE_HEIGHT, z, dirX, dirY, dirZ, hit);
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

// Abre o atlas num buffer temporário, envia para a VRAM e libera a RAM.
static bool loadTexture(int atlasTexture) {
    u16* atlas = (u16*)malloc(256 * 256 * sizeof(u16));
    if (!atlas) return false;
    lzDecompress((const u8*)texture_lz_bin, (u8*)atlas);
    memcpy(s_hudData, hud_bin, hud_bin_size < sizeof(s_hudData) ? hud_bin_size : sizeof(s_hudData));
    memcpy(s_skin, skins_bin, PACK_SKIN_BYTES);
    packLoad(atlas, s_hudData, s_skin);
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
    while (true) {
        const int mode = menuChoose("MINESCAE", "Singleplayer", "Multiplayer", "Textures & Skin");
        if (mode < 0) return 0;
        if (mode == 2) {
            chooseLook();
            continue;
        }
        if (mode == 0) {
            seed = FIXED_SEED ? FIXED_SEED : clockSeed();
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

    // Só agora, com o pacote escolhido.
    consoleClear();
    iprintf("Loading textures...\n");
    loadTexture(textureID);
    // Os outros usam a skin embutida até a deles chegar do servidor.
    playerModelInit(textureID, (const uint8_t*)skins_bin);
    if (server) multiplayerSendSkin(s_skin);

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
                movementTick(mover,
                             ((keys & KEY_UP) ? 1 : 0) - ((keys & KEY_DOWN) ? 1 : 0),
                             ((keys & KEY_RIGHT) ? 1 : 0) - ((keys & KEY_LEFT) ? 1 : 0),
                             (keys & KEY_START) || jumpPressed, camRotY * (M_PI / 180.0f), sneaking);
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

        if ((keysD & KEY_R) && breakBlockLookedAt(x, y, z, camRotX, camRotY)) {
            multiplayerSendBlock(changedBlockX, changedBlockY, changedBlockZ, changedBlockType);
        }
        if ((keysD & KEY_L) && placeBlockLookedAt(x, y, z, camRotX, camRotY, hudBlock(), feetY)) {
            multiplayerSendBlock(changedBlockX, changedBlockY, changedBlockZ, changedBlockType);
            if ((changedBlockType == WOOD_DOOR || changedBlockType == IRON_DOOR) &&
                changedBlockY + 1 < CHUNK_HEIGHT) {
                multiplayerSendBlock(changedBlockX, changedBlockY + 1, changedBlockZ,
                                     changedBlockType + 1);
            }
        }
        // SELECT liga e desliga o agachar (o botão da tela faz o mesmo).
        if (keysD & KEY_SELECT) {
            sneaking = !sneaking;
            hudSetSneaking(sneaking);
            //if (!debugScreen) hudShow();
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
            glFogColor(18, 20, 24, 31);
            glClearColor(18, 20, 24, 31);
            glFogOffset(0x7000);
        }

        // ==========================================
        // 4. MATRIZES E MATERIAIS GL
        // ==========================================
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity(); 

        // Aplica transformações da câmera
        float viewX = x, viewY = y, viewZ = z, viewRotX = camRotX, viewRotY = camRotY;
        cameraView(viewMode, &viewX, &viewY, &viewZ, &viewRotX, &viewRotY);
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
        if (lookedAtBlock(x, y, z, camRotX, camRotY, &looked)) drawBlockOutline(looked);
        if (viewMode) {                  // o próprio boneco
            playerModelDraw(0, x, feetY, z, (180.0f - camRotY) * (M_PI / 180.0f), camRotX, true, sneaking);
            playerModelFinish();
        }
        multiplayerRenderPlayers();
        glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
        worldRender(viewX, viewY, viewZ, viewRotX, viewRotY);
        profAdd(PROF_DRAW, drawStart);

        if (!viewMode) drawCrosshair();
        //drawGUI();

        profFrame();

        // Os contadores só valem depois que o motor de geometria termina a fila.
        while (GFX_STATUS & BIT(27)) {}
        const int polygons = GFX_POLYGON_RAM_USAGE, vertices = GFX_VERTEX_RAM_USAGE;
        glFlush(0);
        swiWaitForVBlank();
        animateLiquids(textureID, s_vblanks);      // logo no início do VBlank
        playerModelUpload();

        // Debug: escrever no console custa tempo, então só 4 vezes por segundo ou menos.
        if (++frames < 15) continue;
        const uint32_t elapsed = s_vblanks - lastVBlank;
        const int fps = elapsed ? (int)(60 * frames / elapsed) : 60;
        lastVBlank = s_vblanks;
        frames = 0;
        if (!debugScreen) continue;

        consoleClear();
        iprintf("FPS: %d\n", fps);
        iprintf("X: %d\nY: %d\nZ: %d\n", (int)floorf(x), (int)y, (int)floorf(z));
        iprintf("Chunk: %d,%d\nPending: %d%s\n", (int)floorf(x) >> 4, (int)floorf(z) >> 4,
                worldPendingChunkCount(x, z), worldGenerating() ? " (gen)" : "");
        iprintf("Ground: %s\n", mover.onGround ? "Yes" : "No");
        iprintf("Biome: %s\n", biomeName((int)floorf(x), (int)floorf(z)));
        iprintf("Network: %s (ID %u)\n", multiplayerTransportOpen() ?
            (multiplayerConnected() ? "online" : "connecting") :
            (worldConnectionLost() ? "LOST" : "offline"),
            multiplayerPlayerId());
        iprintf("Mode: %s  Seed: %lu\n", isDSiMode() ? "DSi" : "DS", (unsigned long)seed);
        printRam();
        iprintf("%s\n", packStatus());
        int others = 0;                     // jogadores que o servidor diz estarem aqui
        for (int id = 1; id <= MULTIPLAYER_MAX_PLAYERS; id++) others += multiplayerPlayers()[id].active;
        iprintf("Players: %d\n", others);
        iprintf("Poly %d/2048 Vert %d/6144\n", polygons, vertices);
        profPrint();
    }

    return 0;
}
