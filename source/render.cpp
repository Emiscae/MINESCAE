#include <nds.h>
#include <stdlib.h>
#include <new>

#include "render.h"
#include "DisplayListBuilder.h"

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

void setTextureTile(uint8_t tileX, uint8_t tileY, uint8_t i)
{
    int u = tileX * 16;
    int v = tileY * 16;

    switch(i){
        case 0:
            uv[0] = TEXTURE_PACK(inttot16(u + 16), inttot16(v));
            uv[1] = TEXTURE_PACK(inttot16(u + 16), inttot16(v + 16));
            uv[2] = TEXTURE_PACK(inttot16(u), inttot16(v + 16));
            uv[3] = TEXTURE_PACK(inttot16(u), inttot16(v));
            break;
        case 5:
            uv[0] = TEXTURE_PACK(inttot16(u + 16), inttot16(v));
            uv[1] = TEXTURE_PACK(inttot16(u + 16), inttot16(v + 16));
            uv[2] = TEXTURE_PACK(inttot16(u), inttot16(v + 16));
            uv[3] = TEXTURE_PACK(inttot16(u), inttot16(v));
            break;
        default:
            uv[0] = TEXTURE_PACK(inttot16(u), inttot16(v + 16));
            uv[1] = TEXTURE_PACK(inttot16(u + 16), inttot16(v + 16));
            uv[2] = TEXTURE_PACK(inttot16(u + 16), inttot16(v));
            uv[3] = TEXTURE_PACK(inttot16(u), inttot16(v));
            break;
        }
}

u32 normals[] = {
    NORMAL_PACK(0, floattov10(-.97), 0),
    NORMAL_PACK(0, 0, floattov10(.97)),
    NORMAL_PACK(floattov10(.97), 0, 0),
    NORMAL_PACK(0, 0, floattov10(-.97)),
    NORMAL_PACK(floattov10(-.97), 0, 0),
    NORMAL_PACK(0, floattov10(.97), 0)
};

void drawQuad(int poly)
{ 
    u32 f1 = CubeFaces[poly * 4];
    u32 f2 = CubeFaces[poly * 4 + 1];
    u32 f3 = CubeFaces[poly * 4 + 2];
    u32 f4 = CubeFaces[poly * 4 + 3];

    glNormal(normals[poly]);

    GFX_TEX_COORD = uv[0];
    glVertex3v16(
        CubeVectors[f1 * 3],
        CubeVectors[f1 * 3 + 1],
        CubeVectors[f1 * 3 + 2]
    );

    GFX_TEX_COORD = uv[1];
    glVertex3v16(
        CubeVectors[f2 * 3],
        CubeVectors[f2 * 3 + 1],
        CubeVectors[f2 * 3 + 2]
    );

    GFX_TEX_COORD = uv[2];
    glVertex3v16(
        CubeVectors[f3 * 3],
        CubeVectors[f3 * 3 + 1],
        CubeVectors[f3 * 3 + 2]
    );

    GFX_TEX_COORD = uv[3];
    glVertex3v16(
        CubeVectors[f4 * 3],
        CubeVectors[f4 * 3 + 1],
        CubeVectors[f4 * 3 + 2]
    );
}

void renderBlock(int x, int y, int z, uint8_t Chunk[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE]){
    const uint8_t block = Chunk[x][y][z];
    if (block == 0) return;

    glPushMatrix();
    glTranslatef32(inttof32(x), inttof32(y), inttof32(z));
    glBegin(GL_QUAD);
    for (int i = 0; i < 6; i++){
            switch(block){
                case 0: // Air
                    break;
                case 1: // Stone
                    setTextureTile(1, 0, i);
                    break;  
                case 2: // Grass
                    if(i == 0) setTextureTile(2, 0, i);
                    else if(i == 5){
                        setTextureTile(0, 0, i);
                    }
                    else{
                        setTextureTile(3, 0, i);
                    }
                    break;
                case 3: // Dirt
                    setTextureTile(2, 0, i);
                    break;
                case 9: // Water
                    setTextureTile(15, 13, i);
                    break;
                case 10: // Obsidian
                    setTextureTile(5, 2, i);
                    break;
                case 11: // Diamond Block
                    setTextureTile(8, 1, i);
                    break;
                case 12: // Sand
                    setTextureTile(2, 1, i);
                    break;
                case 17: // Log
                    if(i == 5 || i == 0){
                        setTextureTile(5, 1, i);
                    }
                    else{
                        setTextureTile(4, 1, i);
                    }
                    break;
                case 18: // Leaves
                    setTextureTile(3, 1, i);
                    break;
                case 7: // TNT
                    if(i == 0) setTextureTile(10, 0, i);
                    else if(i == 5){
                        setTextureTile(9, 0, i);
                    }
                    else{
                        setTextureTile(8, 0, i);
                    }
                    break;
            }
        
            // Down 
            if (i == 0 && (y == 0 || Chunk[x][y - 1][z] == 0)) drawQuad(i);

            // Front
            if (i == 1 && (z == CHUNK_SIZE - 1 || Chunk[x][y][z + 1] == 0)) drawQuad(i);

            // Right
            if (i == 2 && (x == CHUNK_SIZE - 1 || Chunk[x + 1][y][z] == 0)) drawQuad(i);     

            // Back
            if (i == 3 && (z == 0 || Chunk[x][y][z - 1] == 0)) drawQuad(i);       

            // Left
            if (i == 4 && (x == 0 || Chunk[x - 1][y][z] == 0)) drawQuad(i);

            // Up
            if (i == 5 && (y == CHUNK_HEIGHT - 1 || Chunk[x][y + 1][z] == 0)) drawQuad(i); 
            
        }
    glEnd();

    glPopMatrix(1);
}

namespace {

void setTextureForBlock(uint8_t block, int face) {
    switch (block) {
        case 1: setTextureTile(1, 0, face); break;
        case 2:
            if (face == 0) setTextureTile(2, 0, face);
            else if (face == 5) setTextureTile(0, 0, face);
            else setTextureTile(3, 0, face);
            break;
        case 3: setTextureTile(2, 0, face); break;
        case 9: setTextureTile(15, 13, face); break;
        case 10: setTextureTile(5, 2, face); break;
        case 11: setTextureTile(8, 1, face); break;
        case 12: setTextureTile(2, 1, face); break;
        case 17:
            if (face == 5 || face == 0) setTextureTile(5, 1, face);
            else setTextureTile(4, 1, face);
            break;
        case 18: setTextureTile(3, 1, face); break;
        case 7:
            if (face == 0) setTextureTile(10, 0, face);
            else if (face == 5) setTextureTile(9, 0, face);
            else setTextureTile(8, 0, face);
            break;
        default: setTextureTile(0, 0, face); break;
    }
}

// Faces na borda do chunk olham para o chunk vizinho. Se ele ainda não foi gerado,
// a face fica escondida (o mundo remonta a faixa quando o vizinho chegar).
bool faceVisible(ConstBlockData Chunk, const ChunkNeighbors& n, int x, int y, int z, int face) {
    if (face == 0) return y == 0 || Chunk[x][y - 1][z] == 0;
    if (face == 1) {
        if (z == CHUNK_SIZE - 1) return n.posZ && n.posZ[x][y][0] == 0;
        return Chunk[x][y][z + 1] == 0;
    }
    if (face == 2) {
        if (x == CHUNK_SIZE - 1) return n.posX && n.posX[0][y][z] == 0;
        return Chunk[x + 1][y][z] == 0;
    }
    if (face == 3) {
        if (z == 0) return n.negZ && n.negZ[x][y][CHUNK_SIZE - 1] == 0;
        return Chunk[x][y][z - 1] == 0;
    }
    if (face == 4) {
        if (x == 0) return n.negX && n.negX[CHUNK_SIZE - 1][y][z] == 0;
        return Chunk[x - 1][y][z] == 0;
    }
    return y == CHUNK_HEIGHT - 1 || Chunk[x][y + 1][z] == 0;
}

void buildBandGeometry(ConstBlockData Chunk, const ChunkNeighbors& neighbors, int band, int quadrant, DisplayListBuilder& b) {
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
                if (block == 0) continue;

                v16 bx = inttov16(x - xOrigin - 4);
                v16 by = inttov16(y - yStart - 4);
                v16 bz = inttov16(z - zOrigin - 4);

                for (int face = 0; face < 6; face++) {
                    if (!faceVisible(Chunk, neighbors, x, y, z, face)) continue;

                    setTextureForBlock(block, face);
                    b.normal(normals[face]);

                    for (int corner = 0; corner < 4; corner++) {
                        int vertexIndex = CubeFaces[face * 4 + corner];
                        b.texCoordPacked(uv[corner]);
                        b.vertex16(
                            (v16)(bx + CubeVectors[vertexIndex * 3]),
                            (v16)(by + CubeVectors[vertexIndex * 3 + 1]),
                            (v16)(bz + CubeVectors[vertexIndex * 3 + 2])
                        );
                    }
                }
            }
        }
    }

    b.end();
}

} // namespace

void meshFree(ChunkMesh& mesh) {
    for (int band = 0; band < MESH_BAND_COUNT; band++) {
        for (int q = 0; q < MESH_QUADRANTS; q++) {
            delete[] mesh.lists[band][q];
            mesh.lists[band][q] = nullptr;
        }
    }
}

void meshRebuildBand(ChunkMesh& mesh, ConstBlockData Chunk, const ChunkNeighbors& neighbors, int band) {
    for (int quadrant = 0; quadrant < MESH_QUADRANTS; quadrant++) {
        DisplayListBuilder count(nullptr);
        buildBandGeometry(Chunk, neighbors, band, quadrant, count);
        u32 wordCount = count.finish();

        u32* list = nullptr;
        if (wordCount > 0) {
            list = new (std::nothrow) u32[wordCount + 1];
            if (list) {
                DisplayListBuilder write(list, wordCount);
                buildBandGeometry(Chunk, neighbors, band, quadrant, write);
                write.finish();
                if (write.overflowed()) {
                    delete[] list;
                    list = nullptr;
                }
            }
        }

        delete[] mesh.lists[band][quadrant];
        mesh.lists[band][quadrant] = list;
    }
}

bool meshDraw(const ChunkMesh& mesh, int originX, int originZ, int minBand, int maxBand) {
    for (int band = minBand; band <= maxBand; band++) {
        for (int q = 0; q < MESH_QUADRANTS; q++) {
            u32* list = mesh.lists[band][q];
            if (!list || list[0] == 0) continue;

            if (GFX_VERTEX_RAM_USAGE >= 5500 || GFX_POLYGON_RAM_USAGE >= 1850) return false;

            int xOrigin = (q & 1) ? 8 : 0;
            int zOrigin = (q & 2) ? 8 : 0;
            glPushMatrix();
            glTranslatef32(
                inttof32(originX + xOrigin + 4),
                inttof32(band * MESH_BAND_HEIGHT + 4),
                inttof32(originZ + zOrigin + 4)
            );
            glCallList(list);
            glPopMatrix(1);
        }
    }
    return true;
}
