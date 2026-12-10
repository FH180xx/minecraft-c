/*
 * entitymodel.h - vanilla entity models in Minecraft C's own MCM format.
 *
 * The C runtime ships no Mojang geometry. tools/entitydump/EntityDump.java
 * reads the player's client jar, bakes every vanilla ModelPart tree and writes
 * one .mcm file per model layer into <asset folder>\实体模型\. This module loads
 * those files, uploads their quads, and draws them with a small procedural
 * animation driven by part names (head, arms, legs, wings, tail...).
 *
 * Coordinates: MCM vertices keep Minecraft's model space (1/16 block per unit,
 * +Y down, origin near the feet). The renderer converts to world space once,
 * flips Y, and applies the entity yaw.
 */
#ifndef MC_ENTITYMODEL_H
#define MC_ENTITYMODEL_H

#include <stdbool.h>

#include "gfx3d.h"

typedef struct McEntityModel McEntityModel;

/* One draw's animation state. All angles are radians. */
typedef struct {
    float walk;       /* walk cycle phase, advances with speed */
    float speed;      /* 0 = idle, 1 = full walk */
    float head_yaw;   /* relative to the body */
    float head_pitch;
    float time;       /* seconds, for idle sway / wing flap */
} McEntityAnim;

/* Scans <dir>\实体模型\*.mcm. Safe to call again to reload. */
bool entity_models_load(const char *dir);
void entity_models_unload(void);
int entity_models_count(void);

/* Layer name is the original "minecraft:cow#main". NULL when not loaded. */
McEntityModel *entity_model_find(const char *layer);
int entity_model_parts(const McEntityModel *m);
int entity_model_quads(const McEntityModel *m);
int entity_model_tex_w(const McEntityModel *m);
int entity_model_tex_h(const McEntityModel *m);

/* Creates the GL program. Call on the GL thread before drawing. */
bool entity_render_init(void);
void entity_render_shutdown(void);

/* texture is a path inside the texture pack ("entity/cow/cow.png"); the
 * texture is uploaded and cached on first use. scale is applied around the
 * model's feet (1.0 for most mobs, 6.0 for the giant). */
bool entity_model_draw(McEntityModel *m, Mat4 view_proj, Vec3 feet, float yaw_deg,
                       float scale, const McEntityAnim *anim, const char *texture);

#endif /* MC_ENTITYMODEL_H */
