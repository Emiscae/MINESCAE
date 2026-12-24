#include "DisplayListBuilder.h"

DisplayListBuilder::DisplayListBuilder(u32* output, u32 capacity)
    : out(output), wordIndex(0), capacity(capacity), overflow(false),
      cmdCount(0), paramCount(0), vertexCount(0) {
}

void DisplayListBuilder::writeWord(u32 word) {
    if (out) {
        if (wordIndex < capacity) out[1 + wordIndex] = word;
        else overflow = true;
    }
    wordIndex++;
}

void DisplayListBuilder::pushCommand(u8 command) {
    cmdQueue[cmdCount++] = command;
}

void DisplayListBuilder::pushParam(u32 param) {
    paramQueue[paramCount++] = param;
}

void DisplayListBuilder::flushGroup() {
    if (cmdCount == 0) return;

    u8 c0 = cmdQueue[0];
    u8 c1 = cmdCount > 1 ? cmdQueue[1] : FIFO_NOP;
    u8 c2 = cmdCount > 2 ? cmdQueue[2] : FIFO_NOP;
    u8 c3 = cmdCount > 3 ? cmdQueue[3] : FIFO_NOP;
    writeWord(FIFO_COMMAND_PACK(c0, c1, c2, c3));

    for (int i = 0; i < paramCount; i++) writeWord(paramQueue[i]);

    cmdCount = 0;
    paramCount = 0;
}

void DisplayListBuilder::maybeFlush() {
    // V16 and BEGIN/NORMAL/TEX commands have varying parameter counts.
    // Flush immediately so command and parameter words never become misaligned.
    flushGroup();
}

void DisplayListBuilder::polyFormat(u32 attr) {
    pushCommand(FIFO_POLY_FORMAT);
    pushParam(attr);
    maybeFlush();
}

void DisplayListBuilder::begin(int primitive) {
    pushCommand(FIFO_BEGIN);
    pushParam((u32)primitive);
    maybeFlush();
}

void DisplayListBuilder::normal(u32 packedNormal) {
    pushCommand(FIFO_NORMAL);
    pushParam(packedNormal);
    maybeFlush();
}

void DisplayListBuilder::color(u16 rgb15) {
    pushCommand(FIFO_COLOR);
    pushParam(rgb15);
    maybeFlush();
}

void DisplayListBuilder::texCoordPacked(u32 packedUV) {
    pushCommand(FIFO_TEX_COORD);
    pushParam(packedUV);
    maybeFlush();
}

void DisplayListBuilder::end() {
    /*pushCommand(FIFO_END);
    maybeFlush();*/
}

void DisplayListBuilder::vertex16(v16 x, v16 y, v16 z) {
    vertexCount++;
    pushCommand(FIFO_VERTEX16);
    pushParam(VERTEX_PACK(x, y));
    pushParam(VERTEX_PACK(z, 0));
    maybeFlush();
}

u32 DisplayListBuilder::finish() {
    flushGroup();
    if (out && !overflow) out[0] = wordIndex;
    return wordIndex;
}
