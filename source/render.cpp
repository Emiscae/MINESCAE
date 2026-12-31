#include <nds.h>
#include <stdlib.h>
#include <new>
#include <string.h>

#include "render.h"
#include "light.h"
#include "DisplayListBuilder.h"
#include "biome.h"
#include "hot.h"

// vértices do cubo
v16 CubeVectors[] = {
    floattov16(0.0), floattov16(0.0), floattov16(1.0),
    floattov16(1.0),  floattov16(0.0), floattov16(1.0),
    floattov16(1.0),  floattov16(0.0), floattov16(0.0),
    floattov16(0.0), floattov16(0.0), floattov16(0.0),

    floattov16(0.0), floattov16(1.0),  floattov16(1.0),
    floattov16(1.0),  floattov16(1.0),  floattov16(1.0),
    floattov16(1.0),  floattov16(1.0),  floattov16(0.0),
    floattov16(0.0), floattov16(1.0),  floattov16(0.0)
};

v16 CactusVectors[] = {
    // Parte inferior
    floattov16(0.0625), floattov16(0.0), floattov16(1.0),
    floattov16(1.0),    floattov16(0.0), floattov16(1.0),
    floattov16(1.0),    floattov16(0.0), floattov16(0.0),
    floattov16(0.0625), floattov16(0.0), floattov16(0.0),

    // Parte superior
    floattov16(0.0625), floattov16(1.0), floattov16(1.0),
    floattov16(1.0),    floattov16(1.0), floattov16(1.0),
    floattov16(1.0),    floattov16(1.0), floattov16(0.0),
    floattov16(0.0625), floattov16(1.0), floattov16(0.0)
};

// faces
u8 CubeFaces[] = {
    3,2,1,0,
    0,1,5,4,
    1,2,6,5,
    2,3,7,6,
    3,0,4,7,
    5,6,7,4
};

u32 uv[4];
int s_tileX = 0, s_tileY = 0;

// Recuo das UVs para dentro do tile, em 1/16 de texel. Sem ele, os pixels da borda
// da face podem amostrar o tile vizinho do atlas. Se ainda aparecer, use 2 ou 4.
const int UV_INSET = 1;

// Coordenada (0 a 16 texels) dentro do tile, em t16, sem encostar na divisa.
inline t16 tileCoord(int tile, int texel) {
    int t = texel * 16;
    if (t < UV_INSET) t = UV_INSET;
    if (t > 16 * 16 - UV_INSET) t = 16 * 16 - UV_INSET;
    return (t16)(tile * 16 * 16 + t);
}

void setTextureTile(uint8_t tileX, uint8_t tileY, uint8_t i)
{
    s_tileX = tileX;
    s_tileY = tileY;

    const t16 u0 = tileCoord(tileX, 0), u1 = tileCoord(tileX, 16);
    const t16 v0 = tileCoord(tileY, 0), v1 = tileCoord(tileY, 16);

    switch(i){
        case 0:
        case 5:
            uv[0] = TEXTURE_PACK(u1, v0);
            uv[1] = TEXTURE_PACK(u1, v1);
            uv[2] = TEXTURE_PACK(u0, v1);
            uv[3] = TEXTURE_PACK(u0, v0);
            break;
        default:
            uv[0] = TEXTURE_PACK(u0, v1);
            uv[1] = TEXTURE_PACK(u1, v1);
            uv[2] = TEXTURE_PACK(u1, v0);
            uv[3] = TEXTURE_PACK(u0, v0);
            break;
    }
}


// 1 = franja da grama na cor do bioma (mais polígonos).
#ifndef GRASS_SIDE_TINT
#define GRASS_SIDE_TINT 0
#endif

namespace {

void setTextureForBlock(uint8_t block, int face) {
    if (blockIsWater(block)) { setTextureTile(15, 13, face); return; }
    if (blockIsLava(block)) { setTextureTile(13, 14, face); return; }
    switch (block) {
        case 1: setTextureTile(1, 0, face); break;
        case 3: setTextureTile(2, 0, face); break;
        case 4: setTextureTile(1, 1, face); break;
        case 5: setTextureTile(3, 1, face); break;
        case 6: setTextureTile(8, 4, face); break;
        case 8: setTextureTile(2, 4, face); break;
        case 9: setTextureTile(15, 13, face); break;
        case 10: setTextureTile(5, 2, face); break;
        case 11: setTextureTile(8, 1, face); break;
        case 12: setTextureTile(2, 1, face); break;
        case 13: setTextureTile(0, 1, face); break;
        case 14: setTextureTile(11, 0, face); break;
        case 15: setTextureTile(3, 4, face); break;
        case 16: setTextureTile(1, 3, face); break;
        case 19: setTextureTile(0, 3, face); break;
        case 20: setTextureTile(4, 0, face); break;
        case 22: setTextureTile(6, 1, face); break;
        case 23: setTextureTile(7, 1, face); break;
        case 24: setTextureTile(0, 4, face); break;
        case 25: setTextureTile(1, 7, face); break;
        case 26: setTextureTile(2, 7, face); break;
        case 27: setTextureTile(1, 8, face); break;
        case 28: setTextureTile(2, 8, face); break;
        case 29: setTextureTile(1, 9, face); break;
        case 30: setTextureTile(2, 9, face); break;
        case 31: setTextureTile(1, 10, face); break;
        case 32: setTextureTile(2, 10, face); break;
        case 33: setTextureTile(1, 11, face); break;
        case 34: setTextureTile(2, 11, face); break;
        case 35: setTextureTile(1, 12, face); break;
        case 36: setTextureTile(2, 12, face); break;
        case 37: setTextureTile(1, 13, face); break;
        case 38: setTextureTile(2, 13, face); break;
        case 39: setTextureTile(1, 14, face); break;
        case LAVA: setTextureTile(13, 14, face); break;
        case COAL_ORE: setTextureTile(2, 2, face); break;
        case IRON_ORE: setTextureTile(1, 2, face); break;
        case GOLD_ORE: setTextureTile(0, 2, face); break;
        case DIAMOND_ORE: setTextureTile(2, 3, face); break;
        case REDSTONE_ORE: setTextureTile(3, 3, face); break;
        case LAPIS_ORE: setTextureTile(0, 10, face); break;
        case BIRCH_LEAVES: setTextureTile(14, 10, face); break;
        case SPRUCE_LEAVES: setTextureTile(4, 8, face); break;
        case TALL_GRASS: setTextureTile(7, 2, face); break;
        case FERN: setTextureTile(8, 3, face); break;
        case DEAD_BUSH: setTextureTile(7, 3, face); break;
        case DANDELION: setTextureTile(13, 0, face); break;
        case ROSE: setTextureTile(12, 0, face); break;
        case BROWN_MUSHROOM: setTextureTile(13, 1, face); break;
        case RED_MUSHROOM: setTextureTile(12, 1, face); break;
        case SUGAR_CANE: setTextureTile(9, 4, face); break;
        case SNOW_LAYER: setTextureTile(2, 4, face); break;
        case BRICKS: setTextureTile(7, 0, face); break;
        case MOSSY_COBBLE: setTextureTile(4, 2, face); break;
        case SPAWNER: setTextureTile(1, 4, face); break;
        case NETHERRACK: setTextureTile(7, 6, face); break;
        case SOUL_SAND: setTextureTile(8, 6, face); break;
        case GLOWSTONE: setTextureTile(9, 6, face); break;
        case LAPIS_BLOCK: setTextureTile(0, 9, face); break;
        case TORCH: setTextureTile(0, 5, face); break;
        case REDSTONE_TORCH: setTextureTile(3, 6, face); break;
        case LEVER: setTextureTile(0, 6, face); break;
        case LADDER: setTextureTile(3, 5, face); break;
        case WOOD_DOOR: setTextureTile(1, 6, face); break;
        case WOOD_DOOR_TOP: setTextureTile(1, 5, face); break;
        case IRON_DOOR: setTextureTile(2, 6, face); break;
        case IRON_DOOR_TOP: setTextureTile(2, 5, face); break;
        case TRAPDOOR: setTextureTile(4, 5, face); break;
        case RAIL: setTextureTile(0, 8, face); break;
        case POWERED_RAIL: setTextureTile(3, 10, face); break;
        case DETECTOR_RAIL: setTextureTile(3, 12, face); break;
        case REPEATER: setTextureTile(3, 8, face); break;
        case REDSTONE_WIRE: setTextureTile(4, 10, face); break;
        case OAK_SAPLING: setTextureTile(15, 0, face); break;
        case SPRUCE_SAPLING: setTextureTile(15, 3, face); break;
        case BIRCH_SAPLING: setTextureTile(15, 4, face); break;
        case WHEAT: setTextureTile(15, 5, face); break;
        case 18: setTextureTile(14, 10, face); break;
        case 2:
            if (face == 5) setTextureTile(12, 10, face);
            else if (face == 0) setTextureTile(2, 0, face);
            else setTextureTile(15, 10, face);
            break;
        case 7:
            if (face == 5) setTextureTile(9, 0, face);
            else if (face == 0) setTextureTile(10, 0, face);
            else setTextureTile(8, 0, face);
            break;
        case 17:
            if (face == 5) setTextureTile(5, 1, face);
            else if (face == 0) setTextureTile(5, 1, face);
            else setTextureTile(4, 1, face);
            break;
        case 21:
            if (face == 5) setTextureTile(5, 4, face);
            else if (face == 0) setTextureTile(7, 4, face);
            else setTextureTile(6, 4, face);
            break;
        case SANDSTONE:
            if (face == 5) setTextureTile(0, 11, face);
            else if (face == 0) setTextureTile(0, 13, face);
            else setTextureTile(0, 12, face);
            break;
        case BIRCH_LOG:
            if (face == 5) setTextureTile(5, 1, face);
            else if (face == 0) setTextureTile(5, 1, face);
            else setTextureTile(5, 7, face);
            break;
        case SPRUCE_LOG:
            if (face == 5) setTextureTile(5, 1, face);
            else if (face == 0) setTextureTile(5, 1, face);
            else setTextureTile(4, 7, face);
            break;
        case PUMPKIN:
            if (face == 5) setTextureTile(6, 6, face);
            else if (face == 0) setTextureTile(6, 6, face);
            else if (face == 1) setTextureTile(7, 7, face);
            else setTextureTile(6, 7, face);
            break;
        case JACK_O_LANTERN:
            if (face == 5) setTextureTile(6, 6, face);
            else if (face == 0) setTextureTile(6, 6, face);
            else if (face == 1) setTextureTile(8, 7, face);
            else setTextureTile(6, 7, face);
            break;
        case BOOKSHELF:
            if (face == 5) setTextureTile(4, 0, face);
            else if (face == 0) setTextureTile(4, 0, face);
            else setTextureTile(3, 2, face);
            break;
        case CRAFTING_TABLE:
            if (face == 5) setTextureTile(11, 2, face);
            else if (face == 0) setTextureTile(4, 0, face);
            else if (face == 1) setTextureTile(12, 3, face);
            else setTextureTile(11, 3, face);
            break;
        case FURNACE:
            if (face == 5) setTextureTile(14, 3, face);
            else if (face == 0) setTextureTile(14, 3, face);
            else if (face == 1) setTextureTile(12, 2, face);
            else setTextureTile(13, 2, face);
            break;
        case FURNACE_LIT:
            if (face == 5) setTextureTile(14, 3, face);
            else if (face == 0) setTextureTile(14, 3, face);
            else if (face == 1) setTextureTile(13, 3, face);
            else setTextureTile(13, 2, face);
            break;
        case DISPENSER:
            if (face == 5) setTextureTile(14, 3, face);
            else if (face == 0) setTextureTile(14, 3, face);
            else if (face == 1) setTextureTile(14, 2, face);
            else setTextureTile(13, 2, face);
            break;
        case CHEST:
            if (face == 5) setTextureTile(9, 1, face);
            else if (face == 0) setTextureTile(9, 1, face);
            else if (face == 1) setTextureTile(11, 1, face);
            else setTextureTile(10, 1, face);
            break;
        case NOTE_BLOCK:
            if (face == 5) setTextureTile(10, 4, face);
            else if (face == 0) setTextureTile(10, 4, face);
            else setTextureTile(10, 4, face);
            break;
        case JUKEBOX:
            if (face == 5) setTextureTile(11, 4, face);
            else if (face == 0) setTextureTile(10, 4, face);
            else setTextureTile(10, 4, face);
            break;
        case DOUBLE_SLAB:
            if (face == 5) setTextureTile(6, 0, face);
            else if (face == 0) setTextureTile(6, 0, face);
            else setTextureTile(5, 0, face);
            break;
        case STONE_SLAB:
            if (face == 5) setTextureTile(6, 0, face);
            else if (face == 0) setTextureTile(6, 0, face);
            else setTextureTile(5, 0, face);
            break;
        case PISTON:
            if (face == 5) setTextureTile(11, 6, face);
            else if (face == 0) setTextureTile(13, 6, face);
            else setTextureTile(12, 6, face);
            break;
        case STICKY_PISTON:
            if (face == 5) setTextureTile(10, 6, face);
            else if (face == 0) setTextureTile(13, 6, face);
            else setTextureTile(12, 6, face);
            break;
        case FARMLAND:
            if (face == 5) setTextureTile(7, 5, face);
            else if (face == 0) setTextureTile(2, 0, face);
            else setTextureTile(2, 0, face);
            break;
        case CAKE:
            if (face == 5) setTextureTile(9, 7, face);
            else if (face == 0) setTextureTile(12, 7, face);
            else setTextureTile(10, 7, face);
            break;
        case BED:
            if (face == 5) setTextureTile(7, 8, face);
            else if (face == 0) setTextureTile(4, 0, face);
            else setTextureTile(7, 9, face);
            break;
        default: setTextureTile(0, 0, face); break;
    }
}

// Caixa ocupada pelo bloco, em dezesseis avos: {x0, y0, z0, x1, y1, z1}.
struct Box { uint8_t x0, y0, z0, x1, y1, z1; };

Box blockBox(uint8_t block) {
    switch (block) {
        case SNOW_LAYER:     return {0, 0, 0, 16, 2, 16};
        case STONE_SLAB:     return {0, 0, 0, 16, 8, 16};
        case FARMLAND:       return {0, 0, 0, 16, 15, 16};
        case CAKE:           return {1, 0, 1, 15, 8, 15};
        case BED:            return {0, 0, 0, 16, 9, 16};
        case TORCH:
        case REDSTONE_TORCH:
        case LEVER:          return {7, 0, 7, 9, 10, 9};
        case LADDER:         return {0, 0, 0, 16, 16, 1};
        case WOOD_DOOR:
        case WOOD_DOOR_TOP:
        case IRON_DOOR:
        case IRON_DOOR_TOP:  return {0, 0, 0, 16, 16, 3};
        case TRAPDOOR:       return {0, 0, 0, 16, 3, 16};
        case RAIL:
        case POWERED_RAIL:
        case DETECTOR_RAIL:
        case REDSTONE_WIRE:  return {0, 0, 0, 16, 1, 16};
        case REPEATER:       return {0, 0, 0, 16, 2, 16};
        default:             return {0, 0, 0, 16, 16, 16};
    }
}

// Peças quase sem espessura: só a face principal é desenhada (menos polígonos).
int onlyFace(uint8_t block) {
    if (block == LADDER) return 1;
    if ((block >= RAIL && block <= DETECTOR_RAIL) || block == REDSTONE_WIRE) return 5;
    return -1;
}

// Coordenada de textura de um canto, derivada da posição dele dentro do bloco.
// Para o cubo inteiro dá o mesmo resultado de setTextureTile; em caixas menores, recorta.
u32 boxUv(int face, int px, int py, int pz) {
    int u, v;
    switch (face) {
        case 0: u = 16 - pz; v = px; break;
        case 5: u = px; v = 16 - pz; break;
        case 1: u = px; v = 16 - py; break;
        case 2: u = 16 - pz; v = 16 - py; break;
        case 3: u = 16 - px; v = 16 - py; break;
        default: u = pz; v = 16 - py; break;
    }
    return TEXTURE_PACK(tileCoord(s_tileX, u), tileCoord(s_tileY, v));
}

// Faces na borda do chunk olham para o chunk vizinho. Se ele ainda não foi gerado,
// a face fica escondida (o mundo remonta a faixa quando o vizinho chegar).
bool faceVisible(ConstBlockData Chunk, const ChunkNeighbors& n, int x, int y, int z, int face) {
    const uint8_t block = Chunk[x][y][z];
    if (blockIsPartial(block)) {
        const int only = onlyFace(block);
        if (only >= 0) return face == only;
        const Box box = blockBox(block);
        // Faces recuadas para dentro do bloco nunca são escondidas pelo vizinho.
        if ((face == 5 && box.y1 < 16) || (face == 1 && box.z1 < 16) || (face == 2 && box.x1 < 16) ||
            (face == 3 && box.z0 > 0) || (face == 4 && box.x0 > 0)) return true;
        if (block == SNOW_LAYER && face >= 1 && face <= 4) {
            const int nx = x + (face == 2) - (face == 4), nz = z + (face == 1) - (face == 3);
            if (nx >= 0 && nx < CHUNK_SIZE && nz >= 0 && nz < CHUNK_SIZE && Chunk[nx][y][nz] == SNOW_LAYER)
                return false;
        }
    }
    if (face == 0) return y == 0 || !blockOccludes(Chunk[x][y - 1][z]);
    if (face == 1) {
        if (z == CHUNK_SIZE - 1) return n.posZ && !blockOccludes(n.posZ[x][y][0]);
        return !blockOccludes(Chunk[x][y][z + 1]);
    }
    if (face == 2) {
        if (x == CHUNK_SIZE - 1) return n.posX && !blockOccludes(n.posX[0][y][z]);
        return !blockOccludes(Chunk[x + 1][y][z]);
    }
    if (face == 3) {
        if (z == 0) return n.negZ && !blockOccludes(n.negZ[x][y][CHUNK_SIZE - 1]);
        return !blockOccludes(Chunk[x][y][z - 1]);
    }
    if (face == 4) {
        if (x == 0) return n.negX && !blockOccludes(n.negX[CHUNK_SIZE - 1][y][z]);
        return !blockOccludes(Chunk[x - 1][y][z]);
    }
    return y == CHUNK_HEIGHT - 1 || (!blockOccludes(Chunk[x][y + 1][z]) && Chunk[x][y + 1][z] != SNOW_LAYER);
}

// A célula de ar (x, y, z), possivelmente num vizinho, é visível de fora?
bool cellOpen(const ChunkNeighbors& n, int x, int y, int z) {
    if (y < 0 || y >= CHUNK_HEIGHT) return true;
    const OpenMask* m = n.own;
    if (x < 0) { m = n.side[0]; x = CHUNK_SIZE - 1; }
    else if (x >= CHUNK_SIZE) { m = n.side[1]; x = 0; }
    else if (z < 0) { m = n.side[2]; z = CHUNK_SIZE - 1; }
    else if (z >= CHUNK_SIZE) { m = n.side[3]; z = 0; }
    return !m || ((m->open[x][y] >> z) & 1);
}

// Nível de luz de uma célula, inclusive nos vizinhos laterais.
int lightAt(const ChunkNeighbors& n, int x, int y, int z) {
    if (!n.light || y < 0 || y >= CHUNK_HEIGHT) return 15;
    const uint8_t* light = n.light;
    if (x < 0) light = n.sideLight[0];
    else if (x > 15) light = n.sideLight[1];
    else if (z < 0) light = n.sideLight[2];
    else if (z > 15) light = n.sideLight[3];
    if (!light) { light = n.light; x = x < 0 ? 0 : x > 15 ? 15 : x; z = z < 0 ? 0 : z > 15 ? 15 : z; }
    return lightGet(light, x & 15, y, z & 15);
}

// Cor do vértice escurecida pela luz (curva do Beta) e pela direção da face:
// topo 100%, frente/trás 80%, lados 60%, fundo 50%. Escala de 0 a 256.
u16 shade(u16 color, int level, int face) {
    static const uint16_t curve[16] = {24, 29, 34, 40, 47, 54, 63, 73, 85, 99, 115, 134, 157, 184, 217, 256};
    static const uint16_t side[6] = {128, 205, 154, 205, 154, 256};
    const int k = (curve[level] * side[face]) >> 8;
    const int cr = ((color & 31) * k) >> 8, cg = (((color >> 5) & 31) * k) >> 8, cb = (((color >> 10) & 31) * k) >> 8;
    return RGB15(cr, cg, cb);
}

#if GREEDY_MESHING
u32 s_tileFormat[256], s_atlasFormat;
// Faces à espera de união, [face][x][y][z] no pedaço 8x8x8: 0 = nada,
// senão bit 31 | tile << 16 | cor já iluminada.
u32 s_faceKey[6][8][8][8];

// Une faces com a mesma chave em retângulos e envia um quad por retângulo,
// agrupando por textura.
void emitMergedFaces(DisplayListBuilder& b) {
    static const uint8_t normalAxis[6] = {1, 2, 0, 2, 0, 1};
    u32 bound = s_atlasFormat;

    for (int face = 0; face < 6; face++) {
        const int n = normalAxis[face], a = (n + 1) % 3, c = (n + 2) % 3;
        const int stride[3] = {64, 8, 1};
        u32* keys = &s_faceKey[face][0][0][0];

        // De que eixo do mundo vêm o u e o v da textura nesta face.
        static const uint8_t cornerU[2][4] = {{1, 1, 0, 0}, {0, 1, 1, 0}};
        static const uint8_t cornerV[2][4] = {{0, 1, 1, 0}, {1, 1, 0, 0}};
        const int layout = (face == 0 || face == 5) ? 0 : 1;
        int axisU = 0, axisV = 0;
        for (int axis = 0; axis < 3; axis++) {
            if (axis == n) continue;
            bool isU = true;
            for (int k = 0; k < 4 && isU; k++) {
                const bool high = CubeVectors[CubeFaces[face * 4 + k] * 3 + axis] != 0;
                const bool first = CubeVectors[CubeFaces[face * 4] * 3 + axis] != 0;
                isU = (high == first) == (cornerU[layout][k] == cornerU[layout][0]);
            }
            if (isU) axisU = axis; else axisV = axis;
        }

        for (int layer = 0; layer < 8; layer++)
            for (int i = 0; i < 8; i++)
                for (int j = 0; j < 8; j++) {
                    const int base = layer * stride[n] + i * stride[a] + j * stride[c];
                    const u32 key = keys[base];
                    if (!key) continue;

                    int width = 1, height = 1;
                    while (j + width < 8 && keys[base + width * stride[c]] == key) width++;
                    for (; i + height < 8; height++) {
                        int k = 0;
                        while (k < width && keys[base + height * stride[a] + k * stride[c]] == key) k++;
                        if (k < width) break;
                    }
                    for (int h = 0; h < height; h++)
                        for (int w = 0; w < width; w++) keys[base + h * stride[a] + w * stride[c]] = 0;

                    int cell[3], size[3];
                    cell[n] = layer; cell[a] = i;      cell[c] = j;
                    size[n] = 1;     size[a] = height; size[c] = width;

                    const u32 format = s_tileFormat[(key >> 16) & 255];
                    // Recomeça a lista de vértices a cada troca de textura, para o hardware
                    // não aplicar a textura nova no quad errado.
                    if (format != bound) { b.texFormat(format); b.begin(GL_QUADS); bound = format; }
                    b.color((u16)(key & 0x7FFF));
                    for (int k = 0; k < 4; k++) {
                        const v16* unit = &CubeVectors[CubeFaces[face * 4 + k] * 3];
                        b.texCoordPacked(TEXTURE_PACK(
                            (t16)(cornerU[layout][k] * size[axisU] * 16 * 16),
                            (t16)(cornerV[layout][k] * size[axisV] * 16 * 16)));
                        v16 v[3];
                        for (int axis = 0; axis < 3; axis++)
                            v[axis] = inttov16(cell[axis] - 4 + (unit[axis] ? size[axis] : 0));
                        b.vertex16(v[0], v[1], v[2]);
                    }
                }
    }
    if (bound != s_atlasFormat) { b.texFormat(s_atlasFormat); b.begin(GL_QUADS); }  // o resto usa o atlas
}
#endif

// Retorna true se o pedaço contém blocos da Crossed Mesh.
bool buildBandGeometry(ConstBlockData Chunk, const ChunkNeighbors& neighbors, int originX, int originZ,
                       int band, int quadrant, DisplayListBuilder& b) {
    bool hasCrossed = false;
    b.polyFormat(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
    b.begin(GL_QUADS);

    int yStart = band * MESH_BAND_HEIGHT;
    int yEnd = yStart + MESH_BAND_HEIGHT;
    int xOrigin = (quadrant & 1) ? 8 : 0;
    int zOrigin = (quadrant & 2) ? 8 : 0;
    int xEnd = xOrigin + 8;
    int zEnd = zOrigin + 8;

    for (int y = yStart; y < yEnd; y++) {
        for (int z = zOrigin; z < zEnd; z++) {
            for (int x = xOrigin; x < xEnd; x++) {
                uint8_t block = Chunk[x][y][z];


                if (block == BLOCK_AIR) continue;
                if (blockIsCrossed(block) || blockIsLiquid(block)) { hasCrossed = true; continue; }

                v16 bx = inttov16(x - xOrigin - 4);
                v16 by = inttov16(y - yStart - 4);
                v16 bz = inttov16(z - zOrigin - 4);

                for (int face = 0; face < 6; face++) {
                    if (!faceVisible(Chunk, neighbors, x, y, z, face)) continue;
                    if (neighbors.own) {          // na superfície, paredes de caverna não são desenhadas
                        const bool solid = blockOccludes(block);
                        const int ax = x + (solid ? (face == 2) - (face == 4) : 0);
                        const int ay = y + (solid ? (face == 5) - (face == 0) : 0);
                        const int az = z + (solid ? (face == 1) - (face == 3) : 0);
                        if (!cellOpen(neighbors, ax, ay, az)) continue;
                    }

                    // Envia um quad desta face. NORMAL dá a cor branca; COLOR aplica o bioma.
                    // A face recebe a luz da célula à frente dela.
                    int level = lightAt(neighbors, x + (face == 2) - (face == 4),
                                        y + (face == 5) - (face == 0), z + (face == 1) - (face == 3));
                    if (blockIsPartial(block)) {
                        const int own = lightAt(neighbors, x, y, z);
                        if (own > level) level = own;
                    }
                    if (blockEmission(block) > level) level = blockEmission(block);

                    auto emitQuad = [&](bool tinted, u16 tint) {
                        const u16 color = shade(tinted ? tint : (u16)RGB15(31, 31, 31), level, face);
#if GREEDY_MESHING
                        // Cubos inteiros ficam para o fim, para serem unidos.
                        if (!blockIsPartial(block) && block != CACTUS && !(GRASS_SIDE_TINT && block == GRASS)) {
                            s_faceKey[face][x - xOrigin][y - yStart][z - zOrigin] =
                                0x80000000u | (u32)((s_tileY * 16 + s_tileX) << 16) | (color & 0x7FFF);
                            return;
                        }
#endif
                        b.color(color);

                        for (int corner = 0; corner < 4; corner++) {
                            int vertexIndex = CubeFaces[face * 4 + corner];

                            v16 vx = CubeVectors[vertexIndex * 3];
                            v16 vy = CubeVectors[vertexIndex * 3 + 1];
                            v16 vz = CubeVectors[vertexIndex * 3 + 2];

                            // Posição do canto em dezesseis avos, limitada à caixa do bloco.
                            const Box box = blockBox(block);
                            const int px = vx ? box.x1 : box.x0;
                            const int py = vy ? box.y1 : box.y0;
                            const int pz = vz ? box.z1 : box.z0;
                            vx = (v16)(px << 8);
                            vy = (v16)(py << 8);
                            vz = (v16)(pz << 8);

                            if (block == CACTUS) {        // lados recuados 1/16
                                const v16 inset = 1 << 8, far = 15 << 8;
                                if (face == 1) vz = far;
                                else if (face == 2) vx = far;
                                else if (face == 3) vz = inset;
                                else if (face == 4) vx = inset;
                            }

                            b.texCoordPacked(blockIsPartial(block) ? boxUv(face, px, py, pz) : uv[corner]);

                            b.vertex16(
                                (v16)(bx + vx),
                                (v16)(by + vy),
                                (v16)(bz + vz)
                            );
                        }
                    };

                    setTextureForBlock(block, face);
                    const bool snowy = block == GRASS && y + 1 < CHUNK_HEIGHT &&
                                       (Chunk[x][y + 1][z] == SNOW_LAYER || Chunk[x][y + 1][z] == SNOW);
                    if (snowy && face >= 1 && face <= 4) setTextureTile(4, 4, face);

                    if (block == GRASS && face == 5) {
                        emitQuad(true, biomeGrassColor(originX + x, originZ + z));
                    } else if (block == LEAVES) {
                        emitQuad(true, biomeFoliageColor(originX + x, originZ + z));
                    } else if (block == BIRCH_LEAVES) {
                        emitQuad(true, RGB15(16, 20, 10));        // #80A755
                    } else if (block == SPRUCE_LEAVES) {
                        emitQuad(true, RGB15(12, 19, 12));        // #619961
                    } else if (block == REDSTONE_WIRE) {
                        emitQuad(true, RGB15(20, 0, 0));
                    } else if (block == GRASS && face >= 1 && face <= 4 && !snowy) {
                        // Franja colorida pelo bioma custa um segundo quad por face.
#if GRASS_SIDE_TINT
                        emitQuad(false, 0);
                        setTextureTile(13, 10, face);
                        emitQuad(true, biomeGrassColor(originX + x, originZ + z));
#else
                        setTextureTile(3, 0, face);
                        emitQuad(false, 0);
#endif
                    } else {
                        emitQuad(false, 0);
                    }
                }
            }
        }
    }

#if GREEDY_MESHING
    emitMergedFaces(b);
#endif
    b.end();
    return hasCrossed;
}

// Cantos (dx, dy, dz) dos dois planos, na ordem: inferior esquerdo, inferior
// direito, superior direito, superior esquerdo (a mesma das UVs laterais).
const u8 CrossedCorners[2][4][3] = {
    { {0,0,0}, {1,0,1}, {1,1,1}, {0,1,0} },
    { {1,0,0}, {0,0,1}, {0,1,1}, {1,1,0} }
};

// Bloco em coordenadas locais, inclusive nos chunks vizinhos. -1 = sem dados.
int cellAt(ConstBlockData Chunk, const ChunkNeighbors& n, int x, int y, int z) {
    if (y < 0 || y >= CHUNK_HEIGHT) return AIR;
    const int sx = x < 0 ? -1 : x > 15 ? 1 : 0, sz = z < 0 ? -1 : z > 15 ? 1 : 0;
    ConstBlockData data = Chunk;
    if (sx && sz) data = n.diag[(sx > 0) + 2 * (sz > 0)];
    else if (sx) data = sx < 0 ? n.negX : n.posX;
    else if (sz) data = sz < 0 ? n.negZ : n.posZ;
    return data ? data[x & 15][y][z & 15] : -1;
}

// Altura (0..16) do canto (cx, cz) da superfície: média das 4 células que o
// dividem, como no Beta. Fontes pesam mais; ar puxa para baixo.
int cornerHeight(ConstBlockData Chunk, const ChunkNeighbors& n, int x, int y, int z, int cx, int cz, bool water) {
    static const uint8_t h[9] = {14, 12, 11, 9, 7, 5, 4, 2, 14};
    int sum = 0, weight = 0;
    for (int dx = cx - 1; dx <= cx; dx++)
        for (int dz = cz - 1; dz <= cz; dz++) {
            const int b = cellAt(Chunk, n, x + dx, y, z + dz);
            if (b < 0) continue;
            const int up = cellAt(Chunk, n, x + dx, y + 1, z + dz);
            if (up >= 0 && (water ? blockIsWater(up) : blockIsLava(up))) return 16;
            if (water ? blockIsWater(b) : blockIsLava(b)) {
                const int level = liquidLevel(b);
                const int w = (level == 0 || level == 8) ? 11 : 1;
                sum += h[level] * w;
                weight += w;
            } else if (blockIsPassable(b)) {
                weight++;
            }
        }
    return weight ? (sum + weight / 2) / weight : 14;
}

// Água (translúcida) ou lava (opaca), com superfície inclinada.
void buildLiquidGeometry(ConstBlockData Chunk, const ChunkNeighbors& n, int band, int quadrant,
                         bool water, DisplayListBuilder& b) {
    const int yStart = band * MESH_BAND_HEIGHT;
    const int xOrigin = (quadrant & 1) ? 8 : 0, zOrigin = (quadrant & 2) ? 8 : 0;
    static const int step[6][3] = { {0,-1,0}, {0,0,1}, {1,0,0}, {0,0,-1}, {-1,0,0}, {0,1,0} };

    bool started = false;
    for (int y = yStart; y < yStart + MESH_BAND_HEIGHT; y++)
    for (int z = zOrigin; z < zOrigin + 8; z++)
    for (int x = xOrigin; x < xOrigin + 8; x++) {
        const uint8_t block = Chunk[x][y][z];
        if (!(water ? blockIsWater(block) : blockIsLava(block))) continue;
        int top[2][2] = { {-1, -1}, {-1, -1} };          // calculado só se houver face

        for (int face = 0; face < 6; face++) {
            const int nx = x + step[face][0], ny = y + step[face][1], nz = z + step[face][2];
            if (ny < 0) continue;
            const int other = cellAt(Chunk, n, nx, ny, nz);
            if (other < 0) continue;
            if (water ? blockIsWater(other) : blockIsLava(other)) continue;
            if (face != 5 && blockOccludes(other)) continue;
            if (n.own && !cellOpen(n, x, y, z) && !cellOpen(n, nx, ny, nz)) continue;

            if (top[0][0] < 0)
                for (int i = 0; i < 2; i++)
                    for (int k = 0; k < 2; k++)
                        top[i][k] = cornerHeight(Chunk, n, x, y, z, i, k, water);
            if (face == 5 && blockOccludes(other) &&
                top[0][0] + top[0][1] + top[1][0] + top[1][1] == 64) continue;

            if (!started) {
                b.polyFormat((water ? POLY_ALPHA(18) | POLY_ID(1) : POLY_ALPHA(31)) | POLY_CULL_NONE | POLY_FOG);
                b.begin(GL_QUADS);
                started = true;
            }
            setTextureTile(water ? 15 : 13, water ? 13 : 14, face);
            // Lava brilha por si; a água usa a luz da célula à frente.
            b.color(water ? shade(RGB15(31, 31, 31), lightAt(n, nx, ny, nz), face) : (u16)RGB15(31, 31, 31));
            for (int corner = 0; corner < 4; corner++) {
                const int v = CubeFaces[face * 4 + corner];
                const int i = CubeVectors[v * 3] ? 1 : 0, k = CubeVectors[v * 3 + 2] ? 1 : 0;
                const int px = i * 16, pz = k * 16;
                const int py = CubeVectors[v * 3 + 1] ? top[i][k] : 0;
                b.texCoordPacked(boxUv(face, px, py, pz));
                b.vertex16((v16)(inttov16(x - xOrigin - 4) + (px << 8)),
                           (v16)(inttov16(y - yStart - 4) + (py << 8)),
                           (v16)(inttov16(z - zOrigin - 4) + (pz << 8)));
            }
        }
    }
    if (started) b.end();
}

void buildCrossedGeometry(ConstBlockData Chunk, const ChunkNeighbors& neighbors, int originX, int originZ, int band, int quadrant, DisplayListBuilder& b) {
    int yStart = band * MESH_BAND_HEIGHT;
    int xOrigin = (quadrant & 1) ? 8 : 0;
    int zOrigin = (quadrant & 2) ? 8 : 0;

    b.polyFormat(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG);
    b.begin(GL_QUADS);

    for (int y = yStart; y < yStart + MESH_BAND_HEIGHT; y++) {
        for (int z = zOrigin; z < zOrigin + 8; z++) {
            for (int x = xOrigin; x < xOrigin + 8; x++) {
                uint8_t block = Chunk[x][y][z];
                if (!blockIsCrossed(block)) continue;
                if (neighbors.own && !cellOpen(neighbors, x, y, z)) continue;

                setTextureForBlock(block, 1);  // face 1 = tile em pé, sem rotação
                const u16 base = (block == TALL_GRASS || block == FERN) ?
                    (u16)biomeGrassColor(originX + x, originZ + z) : (u16)RGB15(31, 31, 31);
                b.color(shade(base, lightAt(neighbors, x, y, z), 5));
                for (int plane = 0; plane < 2; plane++) {
                    for (int corner = 0; corner < 4; corner++) {
                        const u8* c = CrossedCorners[plane][corner];
                        b.texCoordPacked(uv[corner]);
                        b.vertex16(inttov16(x - xOrigin - 4 + c[0]),
                                   inttov16(y - yStart - 4 + c[1]),
                                   inttov16(z - zOrigin - 4 + c[2]));
                    }
                }
            }
        }
    }

    b.end();
    buildLiquidGeometry(Chunk, neighbors, band, quadrant, false, b);
    buildLiquidGeometry(Chunk, neighbors, band, quadrant, true, b);
}

// Grava numa área temporária e copia no tamanho exato. Só se não couber é que a
// geometria é percorrida de novo.
u32 s_scratch[4096];

template <typename Build>
u32* compileList(Build build) {
    const u32 capacity = sizeof(s_scratch) / sizeof(s_scratch[0]) - 1;
    DisplayListBuilder first(s_scratch, capacity);
    build(first);
    const u32 wordCount = first.finish();
    if (first.getVertexCount() == 0) return nullptr;

    u32* list = new (std::nothrow) u32[wordCount + 1];
    if (!list) return nullptr;

    if (!first.overflowed()) {
        memcpy(list, s_scratch, (wordCount + 1) * sizeof(u32));
    } else {
        DisplayListBuilder write(list, wordCount);
        build(write);
        write.finish();
    }
    // A lista não muda mais: tira do cache uma vez só, em vez de a cada quadro.
    DC_FlushRange(list, (wordCount + 1) * sizeof(u32));
    return list;
}

// Como glCallList, sem limpar o cache a cada chamada.
IN_ITCM void callListFlushed(const u32* list) {
    const u32 count = *list++;
    while ((DMA_CR(0) & DMA_BUSY) || (DMA_CR(1) & DMA_BUSY) || (DMA_CR(2) & DMA_BUSY) || (DMA_CR(3) & DMA_BUSY)) {}
    DMA_SRC(0) = (u32)list;
    DMA_DEST(0) = 0x4000400;
    DMA_CR(0) = DMA_FIFO | count;
    while (DMA_CR(0) & DMA_BUSY) {}
}

// A esfera em volta do pedaço 8x8x8 toca o campo de visão?
// FOV vertical 70 graus, proporção 4:3, plano distante em 40 blocos.
inline bool pieceVisible(const ViewCone& v, int x, int y, int z) {
    const int dx = x * 16 - v.eyeX, dy = y * 16 - v.eyeY, dz = z * 16 - v.eyeZ;
    const int radius = 111;                                  // 6,93 blocos em Q4
    const int depth = (dx * v.fx + dy * v.fy + dz * v.fz) >> 12;
    if (depth < -radius || depth > 40 * 16 + radius) return false;
    int side = (dx * v.rx + dz * v.rz) >> 12;
    if (side < 0) side = -side;
    if (side > ((depth * 957) >> 10) + 152) return false;
    int up = (dx * v.ux + dy * v.uy + dz * v.uz) >> 12;
    if (up < 0) up = -up;
    return up <= ((depth * 717) >> 10) + 136;
}

IN_ITCM bool drawLists(u32* const (&lists)[MESH_BAND_COUNT][MESH_QUADRANTS],
               int originX, int originZ, int minBand, int maxBand, const ViewCone& view) {
    for (int band = minBand; band <= maxBand; band++) {
        for (int q = 0; q < MESH_QUADRANTS; q++) {
            u32* list = lists[band][q];
            if (!list) continue;

            const int x = originX + ((q & 1) ? 8 : 0) + 4;
            const int y = band * MESH_BAND_HEIGHT + 4;
            const int z = originZ + ((q & 2) ? 8 : 0) + 4;
            if (!pieceVisible(view, x, y, z)) continue;

            if (GFX_VERTEX_RAM_USAGE >= 5500 || GFX_POLYGON_RAM_USAGE >= 1850) return false;

            glPushMatrix();
            glTranslatef32(inttof32(x), inttof32(y), inttof32(z));
            callListFlushed(list);
            glPopMatrix(1);
        }
    }
    return true;
}

} // namespace

static int s_atlasName = 0;
void renderSetAtlas(int texture) { s_atlasName = texture; }
void renderBindAtlas() { glBindTexture(0, s_atlasName); }

void renderInitTileTextures(const uint16_t* atlas, int atlasTexture) {
#if GREEDY_MESHING
    s_atlasFormat = glGetTexParameter();
    vramSetBankB(VRAM_B_TEXTURE);              // 256 tiles de 512 bytes = o banco inteiro
    static u16 tile[16 * 16];                  // fora da pilha: a cópia usa DMA
    for (int i = 0; i < 256; i++) {
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) tile[y * 16 + x] = atlas[((i / 16) * 16 + y) * 256 + (i % 16) * 16 + x];
        int name;
        glGenTextures(1, &name);
        glBindTexture(0, name);
        glTexImage2D(0, 0, GL_RGBA, TEXTURE_SIZE_16, TEXTURE_SIZE_16, 0,
                     TEXGEN_TEXCOORD | GL_TEXTURE_WRAP_S | GL_TEXTURE_WRAP_T, (u8*)tile);
        s_tileFormat[i] = glGetTexParameter();
    }
    glBindTexture(0, atlasTexture);
#else
    (void)atlas;
    (void)atlasTexture;
#endif
}

void blockIconTile(uint8_t block, int face, int* tileX, int* tileY) {
    setTextureForBlock(block, face);
    if (block == GRASS && face != 5 && !GRASS_SIDE_TINT) setTextureTile(3, 0, face);   // como no mundo
    *tileX = s_tileX;
    *tileY = s_tileY;
}

void meshFreeBand(ChunkMesh& mesh, int band) {
    for (int q = 0; q < MESH_QUADRANTS; q++) {
        delete[] mesh.lists[band][q];
        delete[] mesh.crossed[band][q];
        mesh.lists[band][q] = nullptr;
        mesh.crossed[band][q] = nullptr;
    }
}

void meshFree(ChunkMesh& mesh) {
    for (int band = 0; band < MESH_BAND_COUNT; band++) meshFreeBand(mesh, band);
}

void meshRebuildBand(ChunkMesh& mesh, ConstBlockData Chunk, const ChunkNeighbors& neighbors,
                     int originX, int originZ, int band, int quadrant) {
    {
        bool hasCrossed = false;
        u32* solid = compileList([&](DisplayListBuilder& b) {
            hasCrossed = buildBandGeometry(Chunk, neighbors, originX, originZ, band, quadrant, b);
        });

        u32* crossed = nullptr;
        if (hasCrossed) {
            crossed = compileList([&](DisplayListBuilder& b) {
                buildCrossedGeometry(Chunk, neighbors, originX, originZ, band, quadrant, b);
            });
        }

        delete[] mesh.lists[band][quadrant];
        delete[] mesh.crossed[band][quadrant];
        mesh.lists[band][quadrant] = solid;
        mesh.crossed[band][quadrant] = crossed;
    }
}

bool meshDraw(const ChunkMesh& mesh, int originX, int originZ, int minBand, int maxBand,
              const ViewCone& view) {
    return drawLists(mesh.lists, originX, originZ, minBand, maxBand, view);
}

bool meshDrawCrossed(const ChunkMesh& mesh, int originX, int originZ, int minBand, int maxBand,
                     const ViewCone& view) {
    return drawLists(mesh.crossed, originX, originZ, minBand, maxBand, view);
}

// Parte das colunas a céu aberto e espalha até 8 blocos para dentro de vãos.
void meshComputeOpen(ConstBlockData blocks, OpenMask& mask) {
    static uint16_t queueA[4096], queueB[4096];
    auto passes = [](uint8_t b) { return !blockOccludes(b) || blockIsLeaves(b); };
    int top[CHUNK_SIZE][CHUNK_SIZE];

    memset(&mask, 0, sizeof(mask));
    for (int x = 0; x < CHUNK_SIZE; x++) {
        for (int z = 0; z < CHUNK_SIZE; z++) {
            int y = CHUNK_HEIGHT - 1;
            for (; y >= 0 && passes(blocks[x][y][z]); y--) mask.open[x][y] |= 1 << z;
            top[x][z] = y + 1;                       // primeira célula a céu aberto
        }
    }

    uint16_t *current = queueA, *next = queueB;
    int count = 0;
    // Sementes: células a céu aberto ao lado de uma coluna mais alta.
    for (int x = 0; x < CHUNK_SIZE; x++) {
        for (int z = 0; z < CHUNK_SIZE; z++) {
            int highest = top[x][z];
            if (x > 0 && top[x - 1][z] > highest) highest = top[x - 1][z];
            if (x < 15 && top[x + 1][z] > highest) highest = top[x + 1][z];
            if (z > 0 && top[x][z - 1] > highest) highest = top[x][z - 1];
            if (z < 15 && top[x][z + 1] > highest) highest = top[x][z + 1];
            for (int y = top[x][z]; y <= highest && y < CHUNK_HEIGHT && count < 4096; y++)
                current[count++] = (uint16_t)(x << 11 | y << 4 | z);
        }
    }

    for (int depth = 0; depth < CAVE_VISIBLE_DEPTH && count; depth++) {
        int nextCount = 0;
        auto visit = [&](int x, int y, int z) {
            if (x < 0 || x >= CHUNK_SIZE || y < 0 || y >= CHUNK_HEIGHT || z < 0 || z >= CHUNK_SIZE) return;
            if ((mask.open[x][y] >> z) & 1) return;
            if (!passes(blocks[x][y][z]) || nextCount >= 4096) return;
            mask.open[x][y] |= 1 << z;
            next[nextCount++] = (uint16_t)(x << 11 | y << 4 | z);
        };
        for (int i = 0; i < count; i++) {
            const int x = current[i] >> 11, y = (current[i] >> 4) & 127, z = current[i] & 15;
            visit(x - 1, y, z); visit(x + 1, y, z);
            visit(x, y - 1, z); visit(x, y + 1, z);
            visit(x, y, z - 1); visit(x, y, z + 1);
        }
        uint16_t* swap = current; current = next; next = swap;
        count = nextCount;
    }
}
