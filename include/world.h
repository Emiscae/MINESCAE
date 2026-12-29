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

// Tempo máximo de geração por frame, em milissegundos. Um frame tem ~16 ms.
#ifndef WORLD_GEN_MS_NORMAL
#define WORLD_GEN_MS_NORMAL 4
#endif
// Tempo máximo de iluminação por frame, em milissegundos.
#ifndef WORLD_LIGHT_MS
#define WORLD_LIGHT_MS 4
#endif

// Malha e líquidos: não começam um novo pedaço depois deste tempo no frame.
#ifndef WORLD_MESH_MS
#define WORLD_MESH_MS 6
#endif
#ifndef WORLD_LIQUID_MS
#define WORLD_LIQUID_MS 3
#endif

#ifndef WORLD_GEN_MS_URGENT
#define WORLD_GEN_MS_URGENT 7
#endif

static_assert(WORLD_MESH_RADIUS < WORLD_LOAD_RADIUS, "WORLD_MESH_RADIUS deve ser menor que WORLD_LOAD_RADIUS");

// Com serverChunks = true (multiplayer) as chunks vêm SOMENTE do servidor: se a
// conexão cair, nada é gerado no DS.
void worldInit(uint64_t seed, bool serverChunks = false);

// true no multiplayer depois que a conexão caiu.
bool worldConnectionLost();

// Gera, ilumina e monta tudo em volta do chunk (cx, cz) antes de retornar.
// false = conexão perdida. progress (opcional) recebe quantos chunks já estão prontos.
// Noite: 0 (dia) a 11. Ao mudar, as malhas são refeitas aos poucos.
void worldSetSkyDarkness(int darkness);
// Luz (0..15) numa célula, ou -1 se aquele chunk não tem luz calculada.
int worldLight(int x, int y, int z);

bool worldPreload(int cx, int cz, int playerY, void (*progress)(int done, int total) = nullptr);

// Chamar uma vez por frame, depois de mover o jogador. Faz um pouco de trabalho
// (gerar chunk ou montar uma faixa de malha) e libera chunks que saíram da janela.
void worldUpdate(float playerX, float playerY, float playerZ);

// Desenha os chunks visíveis. A textura já precisa estar bindada.
void worldRender(float playerX, float playerY, float playerZ, float camRotX, float camRotY);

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

// Fluxo da água no offline (no multiplayer quem simula é o servidor).
// Chamar uma vez por frame com o contador de vblanks.
void worldTickWater(uint32_t vblanks);

// Informações para debug na tela.
int worldPendingChunkCount(float playerX, float playerZ);   // chunks da janela que ainda faltam gerar
bool worldGenerating();
