#pragma once
#include <stdint.h>

// Modelo de jogador da Beta (skin 64x32) para o multiplayer.
// Cria uma textura por jogador, todas com a skin padrão (64x32 RGBA5551, que
// precisa continuar na memória).
void playerModelInit(int atlasTexture, const uint8_t* defaultSkin);
// Troca a skin de um jogador (nullptr = padrão). Vale no próximo playerModelUpload().
void playerModelSetSkin(int id, const uint8_t* skin);
void playerModelUpload();                 // chamar no VBlank
// Desenha o jogador com os pés em (x, y, z). id escolhe a textura e guarda a animação.
// yaw (radianos) e pitch (graus) são para onde o jogador olha.
// id 0 = o próprio jogador; local = sem suavização (a posição já é a exata).
void playerModelDraw(int id, float x, float y, float z, float yaw, float pitch, bool local = false,
                     bool sneaking = false, int deathTime = 0);   // > 0 = tombando
void playerModelReset(int id);            // jogador saiu
void playerModelFinish();                 // volta a textura do mundo
