#pragma once
#include <stdint.h>
#include "chunk.h"
#include "blocks.h"

// Luz de um chunk, em dois canais de meio byte por bloco: primeiro a do céu, depois
// a dos blocos (tochas, lava...). Separadas, a noite só diminui a do céu.
// LIGHT_BYTES por canal (16 KB), alocados só para os chunks com malha.
#define LIGHT_BYTES (CHUNK_SIZE * CHUNK_HEIGHT * CHUNK_SIZE / 2)
#define LIGHT_TOTAL (2 * LIGHT_BYTES)

// Quanto a noite tira da luz do céu: 0 (dia) a 11 (noite), como na Beta.
extern int g_skyDarkness;

inline int lightIndex(int x, int y, int z) { return (x << 11) | (y << 4) | z; }
inline int lightChannel(const uint8_t* light, int i) { return (light[i >> 1] >> ((i & 1) * 4)) & 15; }
// Luz que se vê numa célula: a maior entre céu (já escurecido) e blocos.
inline int lightGet(const uint8_t* light, int x, int y, int z) {
    const int i = lightIndex(x, y, z);
    const int sky = lightChannel(light, i) - g_skyDarkness;
    const int block = lightChannel(light + LIGHT_BYTES, i);
    return sky > block ? sky : block;
}
// Brilho (0..31) de um nível de luz, na curva da Beta.
inline int lightShade(int level) {
    static const uint16_t curve[16] = {24, 29, 34, 40, 47, 54, 63, 73, 85, 99, 115, 134, 157, 184, 217, 256};
    return (31 * curve[level]) >> 8;
}

// Luz emitida pelo bloco.
int blockEmission(uint8_t block);
// Quanto a luz perde ao entrar no bloco. 15 = opaco.
int blockOpacity(uint8_t block);

// Cálculo em passos curtos, para espalhar entre frames. Um canal por vez.
// sky = true: luz do céu; false: luz dos blocos. sides = o mesmo canal dos vizinhos (-x, +x, -z, +z) ou nullptr; as bordas são copiadas.
// blocks precisa continuar válido até o fim; mudanças no meio pedem novo cálculo.
void lightBegin(const uint8_t blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE],
                const uint8_t* const sides[4], bool sky);
bool lightStep();                  // true quando terminou
const uint8_t* lightResult();      // 1 byte por célula, na ordem de lightIndex

// Faz os dois canais de uma vez e grava compactado em out (LIGHT_TOTAL bytes).
// sides = luz completa dos vizinhos.
void lightCompute(const uint8_t blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE],
                  const uint8_t* const sides[4], uint8_t* out);
