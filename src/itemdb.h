/*
 * itemdb.h - the item icon index generated from the player's jar.
 *
 * gameassets.c writes 物品模型\贴图索引.txt (id|texture) and
 * 物品模型\名称索引.txt (lang key|display name). This module loads both, builds
 * a 16x16 GL_TEXTURE_2D_ARRAY with one layer per referenced texture, and maps a
 * server item id ("minecraft:stone") to a layer and a display name.
 */
#ifndef MC_ITEMDB_H
#define MC_ITEMDB_H

#include <stdbool.h>

#include "texture.h"

void itemdb_init(const char *asset_dir);
void itemdb_shutdown(void);

/* Texture array layer for an item id (namespace optional), or -1. */
int itemdb_layer(const char *item_id);
const char *itemdb_texture_name(const char *item_id);
/* Chinese display name from the jar's lang file, or the bare id. */
const char *itemdb_name(const char *item_id);
unsigned int itemdb_texture(void);
int itemdb_count(void);
bool itemdb_ready(void);

#endif /* MC_ITEMDB_H */
