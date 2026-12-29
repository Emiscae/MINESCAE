#pragma once
#include <stdint.h>

// Colisão no modelo da Beta 1.7.3: cada bloco tem a sua própria caixa.
struct Aabb { float x0, y0, z0, x1, y1, z1; };

#define PLAYER_HALF_WIDTH 0.3f
#define PLAYER_HEIGHT     1.8f
#define STEP_HEIGHT       0.5f   // sobe lajes, camas etc. sem pular

// Caixa de colisão do bloco na célula (x, y, z). false = dá para atravessar.
bool blockCollisionBox(uint8_t block, int x, int y, int z, Aabb* out);

// true se o corpo do jogador, com os pés em (x, y, z), está dentro de alguma caixa.
bool collides(float x, float y, float z);

// Move o jogador até onde der (Y, depois X, depois Z), subindo degraus se estiver no chão.
// Retorna true se terminou o movimento apoiado no chão; *hitY indica batida no chão ou teto.
bool movePlayer(float* x, float* y, float* z, float dx, float dy, float dz,
                bool wasGrounded, bool* hitY,
                float half = PLAYER_HALF_WIDTH, float height = PLAYER_HEIGHT);
