#pragma once
#include <stdint.h>

#include "chunk.h"

// ---------------------------------------------------------------------------
// Configuração do streaming de chunks (valores em chunks, 1 chunk = 16x16 blocos)
// ---------------------------------------------------------------------------

// Chunks até esta distância (Chebyshev) do jogador ficam na RAM (cada um usa 32 KB).
// 2 => janela de 5x5 = 25 slots = ~800 KB.
#ifndef WORLD_LOAD_RADIUS
#define WORLD_LOAD_RADIUS 2
#endif

// Chunks até esta distância recebem malha (display lists) e são desenhados.
// Precisa ser menor que WORLD_LOAD_RADIUS, porque a malha de um chunk consulta os vizinhos.
#ifndef WORLD_MESH_RADIUS
#define WORLD_MESH_RADIUS 1
#endif

// Passos de geração por frame. As fases mais pesadas foram subdivididas para reduzir
// picos de CPU; aumente estes valores gradualmente se os chunks demorarem a acompanhar.
#ifndef WORLD_GEN_STEPS_NORMAL
#define WORLD_GEN_STEPS_NORMAL 4
#endif
#ifndef WORLD_GEN_STEPS_URGENT
#define WORLD_GEN_STEPS_URGENT 8
#endif

static_assert(WORLD_MESH_RADIUS < WORLD_LOAD_RADIUS, "WORLD_MESH_RADIUS deve ser menor que WORLD_LOAD_RADIUS");

void worldInit(uint64_t seed);

// Gera (bloqueante) o chunk (cx, cz) e monta a malha dele. Use uma vez no início, no spawn.
void worldPreload(int cx, int cz);

// Chamar uma vez por frame, depois de mover o jogador. Faz um pouco de trabalho
// (gerar chunk ou montar uma faixa de malha) e libera chunks que saíram da janela.
void worldUpdate(float playerX, float playerY, float playerZ);

// Desenha os chunks visíveis. A textura já precisa estar bindada.
void worldRender(float playerX, float playerY, float playerZ, float camRotY);

// ---------------------------------------------------------------------------
// Acesso a blocos em coordenadas de mundo (x e z podem ser negativos)
// ---------------------------------------------------------------------------

// Id do bloco. Retorna 0 (ar) fora da altura do mundo ou em chunk não carregado.
uint8_t worldGetBlock(int x, int y, int z);

// true se o chunk que contém (x, z) está carregado.
bool worldIsLoaded(int x, int z);

// Sólido para colisão. Fora da altura do mundo e chunks ainda não carregados
// contam como sólidos (o jogador não atravessa o que ainda não existe).
bool worldIsSolid(int x, int y, int z);

// Altera um bloco, remonta a malha afetada (inclusive em chunks vizinhos) e guarda
// a edição para que ela sobreviva ao chunk ser descarregado e gerado de novo.
// Retorna false se y é inválido ou se o chunk não está carregado e allowUnloaded é false.
// Com allowUnloaded = true a edição é só registrada e aplicada quando o chunk for gerado.
bool worldSetBlock(int x, int y, int z, uint8_t block, bool allowUnloaded = false);

// Informações para debug na tela.
int worldPendingChunkCount(float playerX, float playerZ);   // chunks da janela que ainda faltam gerar
bool worldGenerating();
