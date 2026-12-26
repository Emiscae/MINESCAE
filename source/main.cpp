#include <nds.h>
#include <stdlib.h>
#include <math.h>
#include <stdio.h>
#include <limits.h>

#include "texture_bin.h"
#include "render.h"
#include "world.h"
#include "biome.h"
#include "multiplayer.h"
#include "gui.h"
#include "prof.h"

#define EYE_HEIGHT 1.62f
#define GRAVITY   0.020f
#define JUMP_FORCE 0.22f
#define MAX_STEPS  6

///////
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

float moveSpeed = 0.072f;

PrintConsole bottomScreen;

// Fatores de movimento dentro da teia (os mesmos do Minecraft Java).
#define COBWEB_HORIZONTAL_FACTOR 0.25f
#define COBWEB_VERTICAL_FACTOR   0.05f
///////

const uint64_t WORLD_SEED = 1946820;

int changedBlockX = -1;
int changedBlockY = -1;
int changedBlockZ = -1;
uint8_t changedBlockType = 0;

bool collides(float newX, float newY, float newZ) {
    int minX = (int)floor(newX - 0.3f);
    int maxX = (int)floor(newX + 0.3f);
    int minZ = (int)floor(newZ - 0.3f);
    int maxZ = (int)floor(newZ + 0.3f);
    int minY = (int)floor(newY);
    int maxY = (int)floor(newY + 1.8f);

    for (int xi = minX; xi <= maxX; xi++) {
        for (int zi = minZ; zi <= maxZ; zi++) {
            for (int yi = minY; yi <= maxY; yi++) {
                // Fora da altura do mundo ou em chunk ainda não carregado = sólido
                if (worldIsSolid(xi, yi, zi)) return true;
            }
        }
    }
    return false;
}

// true se alguma parte do corpo do jogador está dentro de uma teia.
// A margem evita contar um bloco em que o jogador apenas encosta.
bool touchingCobweb(float x, float y, float z) {
    const float margin = 0.001f;
    const int minX = (int)floor(x - 0.3f + margin);
    const int maxX = (int)floor(x + 0.3f - margin);
    const int minY = (int)floor(y + margin);
    const int maxY = (int)floor(y + 1.8f - margin);
    const int minZ = (int)floor(z - 0.3f + margin);
    const int maxZ = (int)floor(z + 0.3f - margin);

    for (int xi = minX; xi <= maxX; xi++)
        for (int yi = minY; yi <= maxY; yi++)
            for (int zi = minZ; zi <= maxZ; zi++)
                if (worldGetBlock(xi, yi, zi) == BLOCK_COBWEB) return true;
    return false;
}

bool touchingLiquid(float x, float y, float z, bool lava) {
    for (int xi = (int)floor(x - 0.3f); xi <= (int)floor(x + 0.3f); xi++)
        for (int yi = (int)floor(y + 0.4f); yi <= (int)floor(y + 1.4f); yi++)
            for (int zi = (int)floor(z - 0.3f); zi <= (int)floor(z + 0.3f); zi++) {
                const uint8_t b = worldGetBlock(xi, yi, zi);
                if (lava ? blockIsLava(b) : blockIsWater(b)) return true;
            }
    return false;
}

// Há uma borda na frente que dá para subir com um pulo?
bool canClimbOut(float x, float y, float z, float dx, float dz) {
    return collides(x + dx, y, z + dz) && !collides(x + dx, y + 1.05f, z + dz);
}

// Direção da correnteza no bloco (do nível mais alto de água para o mais baixo).
void waterFlow(int x, int y, int z, float* fx, float* fz) {
    *fx = *fz = 0;
    const uint8_t here = worldGetBlock(x, y, z);
    if (!blockIsWater(here)) return;
    const int level = waterLevel(here) & 7;

    static const int dirs[4][2] = { {-1, 0}, {1, 0}, {0, -1}, {0, 1} };
    for (int d = 0; d < 4; d++) {
        const uint8_t b = worldGetBlock(x + dirs[d][0], y, z + dirs[d][1]);
        if (!blockIsWater(b)) continue;
        const int diff = (waterLevel(b) & 7) - level;
        *fx += dirs[d][0] * diff;
        *fz += dirs[d][1] * diff;
    }
    const float len = sqrtf(*fx * *fx + *fz * *fz);
    if (len > 0) { *fx /= len; *fz /= len; }
}

// Calcula o vetor unitário para onde o jogador está olhando
void getLookDirection(float camRotX, float camRotY, float* dirX, float* dirY, float* dirZ) {
    float radX = camRotX * (M_PI / 180.0f);
    float radY = camRotY * (M_PI / 180.0f);

    // No DS, dependendo de como as matrizes foram invertidas:
    *dirX = sinf(radY) * cosf(radX);
    *dirY = -sinf(radX); // Negativo porque olhar para cima diminui o ângulo no passo anterior
    *dirZ = -cosf(radY) * cosf(radX);
}

// Retorna true se encontrou e quebrou um bloco
bool breakBlockLookedAt(float playerX, float playerY, float playerZ, float camRotX, float camRotY) {
    float dirX, dirY, dirZ;
    getLookDirection(camRotX, camRotY, &dirX, &dirY, &dirZ);

    // Ponto de partida do raio: os olhos do jogador
    float rayX = playerX;
    float rayY = playerY + EYE_HEIGHT;
    float rayZ = playerZ;

    float maxDistance = 5.0f; // Alcance do clique (em blocos)
    float step = 0.05f;       // Precisão do raio (passos de 0.05 blocos)
    
    for (float dist = 0; dist < maxDistance; dist += step) {
        rayX += dirX * step;
        rayY += dirY * step;
        rayZ += dirZ * step;

        // Converte a posição atual do raio para coordenadas inteiras do bloco
        int blockX = (int)floor(rayX);
        int blockY = (int)floor(rayY);
        int blockZ = (int)floor(rayZ);

        // Se encontrar qualquer bloco diferente de 0 (Ar). Chunks não carregados contam como ar.
        const uint8_t hit = worldGetBlock(blockX, blockY, blockZ);
        if (hit != 0 && !blockIsLiquid(hit)) {                 // o raio atravessa a água
            worldSetBlock(blockX, blockY, blockZ, 0); // Quebra o bloco!
            changedBlockX = blockX;
            changedBlockY = blockY;
            changedBlockZ = blockZ;
            changedBlockType = 0;
            return true; // Sucesso
        }
    }
    return false; // Nenhum bloco no alcance
}

const uint8_t buildableBlocks[] = {1, 2, 3, 4, 5, 6, 7, 8, WATER, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, SANDSTONE, LAVA, COAL_ORE, IRON_ORE, GOLD_ORE, DIAMOND_ORE, REDSTONE_ORE, LAPIS_ORE, BIRCH_LOG, BIRCH_LEAVES, SPRUCE_LOG, SPRUCE_LEAVES, TALL_GRASS, DEAD_BUSH, DANDELION, ROSE, BROWN_MUSHROOM, RED_MUSHROOM, SUGAR_CANE, PUMPKIN, SNOW_LAYER, FERN, BRICKS, MOSSY_COBBLE, BOOKSHELF, CRAFTING_TABLE, FURNACE, FURNACE_LIT, DISPENSER, CHEST, NOTE_BLOCK, JUKEBOX, SPAWNER, NETHERRACK, SOUL_SAND, GLOWSTONE, JACK_O_LANTERN, LAPIS_BLOCK, DOUBLE_SLAB, PISTON, STICKY_PISTON, STONE_SLAB, FARMLAND, CAKE, BED, TORCH, REDSTONE_TORCH, LEVER, LADDER, WOOD_DOOR, IRON_DOOR, TRAPDOOR, RAIL, POWERED_RAIL, DETECTOR_RAIL, REPEATER, REDSTONE_WIRE, OAK_SAPLING, SPRUCE_SAPLING, BIRCH_SAPLING, WHEAT};
const char* blockNames[] = {"Stone", "Grass", "Dirt", "Bedrock", "Gravel", "Clay", "TNT", "Snow", "Water", "Obsidian", "Block of Diamond", "Sand", "Cobblestone", "Cobweb", "Ice", "Glass", "Log", "Leaves", "Sponge", "Oak Planks", "Cactus", "Block of Iron", "Block of Gold", "White Wool", "Black Wool", "Gray Wool", "Red Wool", "Pink Wool", "Green Wool", "Lime Wool", "Brown Wool", "Yellow Wool", "Blue Wool", "Light Blue Wool", "Purple Wool", "Magenta Wool", "Cyan Wool", "Orange Wool", "Light Gray Wool", "Sandstone", "Lava", "Coal Ore", "Iron Ore", "Gold Ore", "Diamond Ore", "Redstone Ore", "Lapis Ore", "Birch Log", "Birch Leaves", "Spruce Log", "Spruce Leaves", "Tall Grass", "Dead Bush", "Dandelion", "Rose", "Brown Mushroom", "Red Mushroom", "Sugar Cane", "Pumpkin", "Snow Layer", "Fern", "Bricks", "Mossy Cobble", "Bookshelf", "Crafting Table", "Furnace", "Furnace Lit", "Dispenser", "Chest", "Note Block", "Jukebox", "Spawner", "Netherrack", "Soul Sand", "Glowstone", "Jack O Lantern", "Lapis Block", "Double Slab", "Piston", "Sticky Piston", "Stone Slab", "Farmland", "Cake", "Bed", "Torch", "Redstone Torch", "Lever", "Ladder", "Wood Door", "Iron Door", "Trapdoor", "Rail", "Powered Rail", "Detector Rail", "Repeater", "Redstone Wire", "Oak Sapling", "Spruce Sapling", "Birch Sapling", "Wheat"};
static_assert(sizeof(buildableBlocks) / sizeof(buildableBlocks[0]) == sizeof(blockNames) / sizeof(blockNames[0]), "nomes e blocos");
int currentBlockIndex = 0;

bool placeBlockLookedAt(float playerX, float playerY, float playerZ, float camRotX, float camRotY, uint8_t blockType) {
    float dirX, dirY, dirZ;
    getLookDirection(camRotX, camRotY, &dirX, &dirY, &dirZ);

    float rayX = playerX;
    float rayY = playerY + EYE_HEIGHT;
    float rayZ = playerZ;

    float maxDistance = 5.0f;
    float step = 0.05f;

    int lastBlockX = INT_MIN;
    int lastBlockY = INT_MIN;
    int lastBlockZ = INT_MIN;

    for (float dist = 0; dist < maxDistance; dist += step) {
        rayX += dirX * step;
        rayY += dirY * step;
        rayZ += dirZ * step;

        int blockX = (int)floor(rayX);
        int blockY = (int)floor(rayY);
        int blockZ = (int)floor(rayZ);

        const uint8_t hit = worldGetBlock(blockX, blockY, blockZ);
        if (hit != 0 && !blockIsLiquid(hit)) {                 // coloca dentro da água
            if (lastBlockX != INT_MIN) {
                float pMinX = playerX - 0.3f;
                float pMaxX = playerX + 0.3f;
                float pMinZ = playerZ - 0.3f;
                float pMaxZ = playerZ + 0.3f;
                float pMinY = playerY;
                float pMaxY = playerY + 1.8f;

                float bMinX = (float)lastBlockX;
                float bMaxX = (float)(lastBlockX + 1);
                float bMinZ = (float)lastBlockZ;
                float bMaxZ = (float)(lastBlockZ + 1);
                float bMinY = (float)lastBlockY;
                float bMaxY = (float)(lastBlockY + 1);

                bool intersects = (pMinX < bMaxX && pMaxX > bMinX) &&
                                  (pMinY < bMaxY && pMaxY > bMinY) &&
                                  (pMinZ < bMaxZ && pMaxZ > bMinZ);

                // Blocos sem colisão podem ser colocados onde o jogador está.
                const bool door = blockType == WOOD_DOOR || blockType == IRON_DOOR;
                if (door && worldGetBlock(lastBlockX, lastBlockY + 1, lastBlockZ) != AIR) return false;
                if ((blockIsPassable(blockType) || !intersects) && worldSetBlock(lastBlockX, lastBlockY, lastBlockZ, blockType)) {
                    if (door) worldSetBlock(lastBlockX, lastBlockY + 1, lastBlockZ, blockType + 1);
                    changedBlockX = lastBlockX;
                    changedBlockY = lastBlockY;
                    changedBlockZ = lastBlockZ;
                    changedBlockType = blockType;
                    return true;
                }
            }
            return false;
        }
        lastBlockX = (int)floor(rayX);
        lastBlockY = (int)floor(rayY);
        lastBlockZ = (int)floor(rayZ);
    }
    return false;
}

bool hasFloor(float x, float y, float z) {
    const float halfWidth = 0.3f;
    const int minX = (int)floor(x - halfWidth);
    const int maxX = (int)floor(x + halfWidth);
    const int minZ = (int)floor(z - halfWidth);
    const int maxZ = (int)floor(z + halfWidth);
    const int yi = (int)floor(y - 0.1f);

    for (int xi = minX; xi <= maxX; ++xi) {
        for (int zi = minZ; zi <= maxZ; ++zi) {
            if (worldIsSolid(xi, yi, zi)) return true;
        }
    }
    return false;
} 

// Faz o tile do atlas "correr": copia 16x16 texels deslocados de `shift` linhas.
static void scrollTile(u16* vram, int tileX, int tileY, int shift) {
    const u16* source = (const u16*)texture_bin;
    const int origin = tileY * 16 * 256 + tileX * 16;
    for (int row = 0; row < 16; row++)
        for (int col = 0; col < 16; col++)
            vram[origin + row * 256 + col] = source[origin + ((row - shift) & 15) * 256 + col];
}

// Só reescreve 512 bytes quando o quadro muda (água 7,5x/s, lava 2,5x/s).
void animateLiquids(int textureID, uint32_t vblanks) {
    static int lastWater = -1, lastLava = -1;
    const int water = (vblanks / 8) & 15, lava = (vblanks / 24) & 15;
    if (water == lastWater && lava == lastLava) return;
    u16* vram = (u16*)glGetTexturePointer(textureID);
    if (!vram) return;
    vramSetBankA(VRAM_A_LCD);
    if (water != lastWater) scrollTile(vram, 15, 13, water);
    if (lava != lastLava) scrollTile(vram, 13, 14, lava);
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

    bgInitSub(
        3,
        BgType_Bmp16,
        BgSize_B16_256x256,
        0,
        0
    );
}

static volatile uint32_t s_vblanks = 0;
static void countVBlank() { s_vblanks = s_vblanks + 1; }

int main()
{
    float y = 66.0f, z = 5.5f, x = 4.5f;
    float sensitivity = 3.0f;
    float camRotX = 0, camRotY = 0;
    float velocityY = 0.0f;
    bool isGrounded = false;   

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

    glTexImage2D(
        0, 0, GL_RGBA,
        TEXTURE_SIZE_256, TEXTURE_SIZE_256,
        0, TEXGEN_TEXCOORD, (u8*)texture_bin
    );

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(70, 256.0 / 192.0, 0.1, 40);
    gluLookAt(
        0.0, 0.0, 1.0,
        0.0, 0.0, 0.0,
        0.0, 1.0, 0.0
    );

    //consoleDemoInit();

    iprintf("Multiplayer Server\n");
    iprintf("Connect? <A> Yes <B> No");
    while(pmMainLoop()){
        scanKeys();
        u16 keysM = keysDown();

        if (keysM & KEY_A){
            consoleClear();
            iprintf("Connecting to multiplayer server...\n");
            if(!multiplayerInit()){
                consoleClear();
                iprintf("Failed to connect to server.\n");
                iprintf("Press <A> to try again\n or <B> to continue offline.\n");
                bool retryConnection = false;
                bool continueOffline = false;
                while(pmMainLoop()){
                    scanKeys();
                    u16 retryKeys = keysDown();
                    if(retryKeys & KEY_A){
                        retryConnection = true;
                        break;
                    }
                    if(retryKeys & KEY_B){
                        continueOffline = true;
                        break;
                    }
                }
                if(continueOffline){
                    consoleClear();
                    iprintf("Generating spawn chunk...\n");
                    worldInit(WORLD_SEED);
                    worldPreload(0, 0);
                    break;
                }
                if(retryConnection) continue;
            }
            consoleClear();
            iprintf("Waiting for spawn chunk...\n");
            worldInit(WORLD_SEED, true);
            if (!worldPreload(0, 0)) {
                iprintf("Connection lost.\nPress <START> to exit.\n");
                while (pmMainLoop()) {
                    scanKeys();
                    if (keysDown() & KEY_START) break;
                    swiWaitForVBlank();
                }
                return 0;
            }
            break;
        }
        if (keysM & KEY_B){
            consoleClear();
            iprintf("Generating spawn chunk...\n");
            worldInit(WORLD_SEED);
            worldPreload(0, 0);   // o resto do mundo é gerado aos poucos, conforme o jogador anda
            break;
        }
    }

    multiplayerWorldReady();

    // O relevo agora varia: nasce em cima do bloco sólido mais alto da coluna.
    for (int top = CHUNK_HEIGHT - 2; top > 0; top--) {
        if (worldIsSolid((int)floorf(x), top, (int)floorf(z))) { y = top + 1; break; }
    }

    profInit();
    irqSet(IRQ_VBLANK, countVBlank);
    irqEnable(IRQ_VBLANK);
    uint32_t lastVBlank = s_vblanks;
    int frames = 0;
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

        for (int step = 0; step < steps; step++) {
            // Rotação da Câmera
            if (keys & KEY_Y) camRotY -= sensitivity;
            if (keys & KEY_A) camRotY += sensitivity;
            if (keys & KEY_X && camRotX >= -90) camRotX -= sensitivity;
            if (keys & KEY_B && camRotX <= 90)  camRotX += sensitivity;

            float radY = camRotY * (M_PI / 180.0f);
            float forwardX = sinf(radY);
            float forwardZ = -cosf(radY);
            float rightX = cosf(radY);
            float rightZ = sinf(radY);

            // ==========================================
            // 2. FÍSICA E COLISÃO VERTICAL (EIXO Y)
            // ==========================================
            const bool inWater = touchingLiquid(x, y, z, false);
            const bool inLava = touchingLiquid(x, y, z, true);
            const bool inLiquid = inWater || inLava;
            static bool climbing = false;          // saindo do líquido por uma borda
            if (velocityY <= 0) climbing = false;
            if (inLiquid && !climbing) {
                // Na água ou lava: afunda devagar; segurando START, nada para cima.
                const float target = (keys & KEY_START) ? 0.033f : -0.033f;
                velocityY += (target - velocityY) * 0.07f;
                isGrounded = false;
            } else {
                // Aplica Gravidade
                velocityY -= GRAVITY;
                velocityY *= 0.98f; // Resistência do ar

                // Pulo (só funciona se estiver no chão)
                if ((keys & KEY_START) && isGrounded) {
                    velocityY = JUMP_FORCE;
                    isGrounded = false;
                }
            }

            const bool inWeb = touchingCobweb(x, y, z);
            if (inWeb) velocityY *= COBWEB_VERTICAL_FACTOR;

            // Tenta mover no eixo Y
            float newY = y + velocityY;

            if (velocityY <= 0) {
                // Descendo ou parado: verifica se há chão embaixo do novo Y
                if (hasFloor(x, newY, z)) {
                    int yi = (int)floor(newY - 0.1f);
                    y = (float)(yi + 1); // Posiciona exatamente no topo do bloco detector
                    velocityY = 0;
                    isGrounded = true;
                } else {
                    y = newY;
                    isGrounded = false;
                }
            } 
            else if (velocityY > 0) {
                // Subindo: verifica colisão com o teto (topo da cabeça)
                if (collides(x, newY, z)) {
                    velocityY = 0; // Bateu no teto, interrompe a subida
                } else {
                    y = newY;
                }
                isGrounded = false;
            }

            // A teia não deixa acumular velocidade de queda nem de pulo.
            if (inWeb) velocityY = 0;

            // ==========================================
            // 3. MOVIMENTAÇÃO LATERAL (EIXOS X / Z)
            // ==========================================
            float moveX = 0.0f;
            float moveZ = 0.0f;

            if (keys & KEY_UP) {    moveX += forwardX; moveZ += forwardZ; }
            if (keys & KEY_DOWN) {  moveX -= forwardX; moveZ -= forwardZ; }
            if (keys & KEY_LEFT) {  moveX -= rightX;   moveZ -= rightZ;   }
            if (keys & KEY_RIGHT) { moveX += rightX;   moveZ += rightZ;   }

            // Aplica movimento com checagem de colisão deslizante (Separada por eixo)
            if (moveX != 0.0f || moveZ != 0.0f) {
                const float speed = inWeb ? moveSpeed * COBWEB_HORIZONTAL_FACTOR :
                                    inLava ? moveSpeed * 0.3f :
                                    inWater ? moveSpeed * 0.45f : moveSpeed;
                float targetX = x + moveX * speed;
                if (!collides(targetX, y, z)) {
                    x = targetX;
                }
            
                float targetZ = z + moveZ * speed;
                if (!collides(x, y, targetZ)) {
                    z = targetZ;
                }

                // Nadando contra uma borda com START: pulo para sair do líquido.
                if (inLiquid && (keys & KEY_START) &&
                    (canClimbOut(x, y, z, moveX * 0.1f, 0) || canClimbOut(x, y, z, 0, moveZ * 0.1f))) {
                    velocityY = 0.235f;          // sobe cerca de 1,1 bloco com a gravidade normal
                    climbing = true;
                }
            }

            if (inWater) {                       // correnteza
                float flowX, flowZ;
                waterFlow((int)floorf(x), (int)floorf(y + 0.4f), (int)floorf(z), &flowX, &flowZ);
                if (!collides(x + flowX * 0.023f, y, z)) x += flowX * 0.023f;
                if (!collides(x, y, z + flowZ * 0.023f)) z += flowZ * 0.023f;
            }
        }

        if ((keysD & KEY_R) && breakBlockLookedAt(x, y, z, camRotX, camRotY)) {
            multiplayerSendBlock(changedBlockX, changedBlockY, changedBlockZ, changedBlockType);
        }
        if ((keysD & KEY_L) && placeBlockLookedAt(x, y, z, camRotX, camRotY, buildableBlocks[currentBlockIndex])) {
            multiplayerSendBlock(changedBlockX, changedBlockY, changedBlockZ, changedBlockType);
            if ((changedBlockType == WOOD_DOOR || changedBlockType == IRON_DOOR) &&
                changedBlockY + 1 < CHUNK_HEIGHT) {
                multiplayerSendBlock(changedBlockX, changedBlockY + 1, changedBlockZ,
                                     changedBlockType + 1);
            }
        }
        // SELECT troca de bloco; segurando, avança sozinho.
        static int selectFrames = 0;
        selectFrames = (keys & KEY_SELECT) ? selectFrames + steps : 0;
        if ((keysD & KEY_SELECT) || (selectFrames > 30 && selectFrames / 6 != (selectFrames - steps) / 6))
            currentBlockIndex = (currentBlockIndex + 1) % (sizeof(buildableBlocks) / sizeof(buildableBlocks[0]));

        const uint32_t netStart = profNow();
        multiplayerUpdate(x, y, z);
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
        glRotatef32i(degreesToAngle(camRotX), inttof32(1), 0, 0);
        glRotatef32i(degreesToAngle(camRotY), 0, inttof32(1), 0);
        glTranslatef32(floattof32(-x), floattof32(-(y + EYE_HEIGHT)), floattof32(-z));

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
        worldRender(x, y, z, camRotX, camRotY);
        profAdd(PROF_DRAW, drawStart);
        multiplayerRenderPlayers();

        drawCrosshair();
        //drawGUI();

        profFrame();
        if (keysD & KEY_TOUCH) profResetPeaks();     // tocar a tela zera os picos

        glFlush(0);
        swiWaitForVBlank();
        animateLiquids(textureID, s_vblanks);      // logo no início do VBlank

        // Debug: escrever no console custa tempo, então só 4 vezes por segundo ou menos.
        if (++frames < 15) continue;
        const uint32_t elapsed = s_vblanks - lastVBlank;
        const int fps = elapsed ? (int)(60 * frames / elapsed) : 60;
        lastVBlank = s_vblanks;
        frames = 0;

        consoleClear();
        iprintf("FPS: %d  Polys: %d\n", fps, (int)GFX_POLYGON_RAM_USAGE);
        iprintf("X: %d\nY: %d\nZ: %d\n", (int)floorf(x), (int)y, (int)floorf(z));
        iprintf("Chunk: %d,%d\nPending: %d%s\n", (int)floorf(x) >> 4, (int)floorf(z) >> 4,
                worldPendingChunkCount(x, z), worldGenerating() ? " (gen)" : "");
        iprintf("Ground: %s\n", isGrounded ? "Yes" : "No");
        iprintf("Biome: %s\n", biomeName((int)floorf(x), (int)floorf(z)));
        iprintf("Block: %s\n", blockNames[currentBlockIndex]);
        iprintf("Network: %s (ID %u)\n", multiplayerTransportOpen() ?
            (multiplayerConnected() ? "online" : "connecting") :
            (worldConnectionLost() ? "LOST" : "offline"),
            multiplayerPlayerId());
        iprintf("Mode: %s\n", isDSiMode() ? "DSi" : "DS");
        profPrint();
    }

    return 0;
}
