#include <stdint.h>

#include "chunk.h"

extern "C" void mineds_chunk_init(uint64_t seed) {
    chunkGenInit(seed);
}

extern "C" void mineds_generate_chunk(int chunk_x, int chunk_z, uint8_t* output) {
    chunkGenerate(
        chunk_x,
        chunk_z,
        reinterpret_cast<uint8_t (*)[CHUNK_HEIGHT][CHUNK_SIZE]>(output)
    );
}