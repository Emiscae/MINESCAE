#pragma once

// Movimento do jogador como na Beta 1.7.3, em ticks de 1/20 s.
// As velocidades são em blocos por tick.
struct Mover {
    float x, y, z;       // pés
    float vx, vy, vz;
    float stepOffset;    // atraso da câmera depois de subir um degrau
    bool onGround;
};

// forward / strafe em -1, 0 ou 1 (strafe positivo = direita); yaw = camRotY em radianos.
void movementTick(Mover& m, int forward, int strafe, bool jump, float yaw,
                  bool sneak = false);
