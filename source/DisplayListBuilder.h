#pragma once

#include <nds.h>

class DisplayListBuilder {
public:
    explicit DisplayListBuilder(u32* output, u32 capacity = 0xFFFFFFFFu);

    void polyFormat(u32 attr);
    void begin(int primitive);
    void color(u16 rgb15);
    void texFormat(u32 format);           // troca de textura dentro da lista
    void texCoordPacked(u32 packedUV);
    void vertex16(v16 x, v16 y, v16 z);
    void end();
    u32 finish();

    u32 getVertexCount() const { return vertexCount; }
    bool overflowed() const { return overflow; }

private:
    u32* out;
    u32 wordIndex;
    u32 capacity;
    bool overflow;

    u8 cmdQueue[4];
    u32 paramQueue[4];
    int cmdCount;
    u32 lastColor;
    u32 vertexCount;

    void writeWord(u32 word);
    void push(u8 command, u32 param);     // todos os comandos usados têm 1 parâmetro
    void flushGroup();
};
