#pragma once
#include <stdint.h>

#define CHUNK_SIZE 16
#define CHUNK_HEIGHT 128

void chunkStart(uint8_t Chunk[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE]);
void chunkRender(uint8_t Chunk[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE], int playerX, int playerY, int playerZ, float camRotY);
