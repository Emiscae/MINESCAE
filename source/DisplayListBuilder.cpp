#include "DisplayListBuilder.h"

DisplayListBuilder::DisplayListBuilder(u32* output, u32 capacity)
    : out(output), wordIndex(0), capacity(capacity), overflow(false),
      cmdCount(0), lastColor(0xFFFFFFFFu), vertexCount(0) {
}

void DisplayListBuilder::writeWord(u32 word) {
    if (out) {
        if (wordIndex < capacity) out[1 + wordIndex] = word;
        else overflow = true;
    }
    wordIndex++;
}

// Comandos vão em grupos de 4 por palavra, seguidos dos parâmetros na mesma ordem.
void DisplayListBuilder::push(u8 command, u32 param) {
    cmdQueue[cmdCount] = command;
    paramQueue[cmdCount] = param;
    if (++cmdCount == 4) flushGroup();
}

void DisplayListBuilder::flushGroup() {
    if (cmdCount == 0) return;

    u8 c1 = cmdCount > 1 ? cmdQueue[1] : FIFO_NOP;
    u8 c2 = cmdCount > 2 ? cmdQueue[2] : FIFO_NOP;
    u8 c3 = cmdCount > 3 ? cmdQueue[3] : FIFO_NOP;
    writeWord(FIFO_COMMAND_PACK(cmdQueue[0], c1, c2, c3));
    for (int i = 0; i < cmdCount; i++) writeWord(paramQueue[i]);
    cmdCount = 0;
}

void DisplayListBuilder::polyFormat(u32 attr) { push(FIFO_POLY_FORMAT, attr); }

void DisplayListBuilder::begin(int primitive) { push(FIFO_BEGIN, (u32)primitive); }

void DisplayListBuilder::color(u16 rgb15) {
    if (lastColor == rgb15) return;            // a cor continua valendo para os próximos vértices
    lastColor = rgb15;
    push(FIFO_COLOR, rgb15);
}

void DisplayListBuilder::texFormat(u32 format) {
    push(FIFO_TEX_FORMAT, format);
}

void DisplayListBuilder::texCoordPacked(u32 packedUV) { push(FIFO_TEX_COORD, packedUV); }

void DisplayListBuilder::end() {}

// VERTEX10 (formato 4.6) cabe em uma palavra e representa os dezesseis avos exatamente.
void DisplayListBuilder::vertex16(v16 x, v16 y, v16 z) {
    vertexCount++;
    push(FIFO_VERTEX10, (u32)((x >> 6) & 0x3FF) | ((u32)((y >> 6) & 0x3FF) << 10) |
                        ((u32)((z >> 6) & 0x3FF) << 20));
}

u32 DisplayListBuilder::finish() {
    flushGroup();
    if (out && !overflow) out[0] = wordIndex;
    return wordIndex;
}
