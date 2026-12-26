#pragma once
#include <stdint.h>
#include "chunk.h"
#include "blocks.h"

// Luz de um chunk: um nível de 0 a 15 por bloco (maior entre céu e blocos),
// em meio byte. 32 KB por chunk, alocados só para os chunks com malha.
#define LIGHT_BYTES (CHUNK_SIZE * CHUNK_HEIGHT * CHUNK_SIZE / 2)

inline int lightIndex(int x, int y, int z) { return (x << 12) | (y << 4) | z; }
inline int lightGet(const uint8_t* light, int x, int y, int z) {
    const int i = lightIndex(x, y, z);
    return (light[i >> 1] >> ((i & 1) * 4)) & 15;
}

// Luz emitida pelo bloco.
int blockEmission(uint8_t block);
// Quanto a luz perde ao entrar no bloco. 15 = opaco.
int blockOpacity(uint8_t block);

// Cálculo em passos curtos, para espalhar entre frames. Um cálculo por vez.
// sides = luz dos vizinhos (-x, +x, -z, +z) ou nullptr; as bordas são copiadas.
// blocks precisa continuar válido até o fim; mudanças no meio pedem novo cálculo.
void lightBegin(const uint8_t blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE],
                const uint8_t* const sides[4]);
bool lightStep();                  // true quando terminou
const uint8_t* lightResult();      // 1 byte por célula, na ordem de lightIndex

// Faz tudo de uma vez e grava compactado em out.
void lightCompute(const uint8_t blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE],
                  const uint8_t* const sides[4], uint8_t* out);
