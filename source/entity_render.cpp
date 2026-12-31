#include <nds.h>
#include <math.h>

#include "entity.h"
#include "light.h"
#include "world.h"
#include "render.h"
#include "settings.h"

void entitiesRender(float blend, float x, float z, float rotY, int atlasTexture) {
    renderSetAtlas(atlasTexture);
    const float ry = rotY * (3.14159265f / 180.0f);
    const float fx = sinf(ry), fz = -cosf(ry);
    const Entity* list = entities();

    // As visíveis em ordem de distância: se faltar polígono, somem as de longe.
    const Entity* order[MAX_ENTITIES];
    float distances[MAX_ENTITIES];
    int count = 0;
    for (int i = 0; i < MAX_ENTITIES; i++) {
        const Entity& e = list[i];
        if (!e.active) continue;
        const float dx = e.x - x, dz = e.z - z, distance = dx * dx + dz * dz;
        if (distance > (g_fastGraphics ? 16.0f * 16.0f : 24.0f * 24.0f) || (distance > 9.0f && dx * fx + dz * fz < 0)) continue;
        int at = count++;
        for (; at > 0 && distances[at - 1] > distance; at--) {
            order[at] = order[at - 1];
            distances[at] = distances[at - 1];
        }
        order[at] = &e;
        distances[at] = distance;
    }

    for (int i = 0; i < count; i++) {
        const Entity& e = *order[i];
        glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG);
        glPushMatrix();
        glTranslatef32(floattof32(e.px + (e.x - e.px) * blend), floattof32(e.py + (e.y - e.py) * blend),
                       floattof32(e.pz + (e.z - e.pz) * blend));
        glRotatef32i((int)(e.yaw * (32768.0f / 6.2831853f)), 0, inttof32(1), 0);
        if (e.deathTime) {                                 // tomba de lado
            const float fall = e.deathTime >= 12 ? 1.0f : e.deathTime / 12.0f;
            glRotatef32i((int)(fall * 8192.0f), 0, 0, inttof32(1));       // até 90 graus
        }
        const int level = worldLight((int)floorf(e.x), (int)floorf(e.y + 0.5f), (int)floorf(e.z));
        const int v = lightShade(level < 0 ? 15 : level);
        glColor(e.hurtTime || e.deathTime ? RGB15(v, v * 2 / 5, v * 2 / 5) : RGB15(v, v, v));
        ENTITY_KINDS[e.type].draw(e);
        glPopMatrix(1);
    }
    glColor(RGB15(31, 31, 31));
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
    glBindTexture(0, atlasTexture);
}
