/*
 * texture.h - block and item textures as GL_TEXTURE_2D_ARRAY.
 *
 * Source: the player's own client jar. gameassets.c opens the jar, extracts the
 * textures the renderer asks for into textures.pack next to the jar, and this
 * module uploads them as one layer per texture. A texture array avoids atlas
 * bleeding entirely and keeps GL_NEAREST crisp.
 *
 * Grass and leaves are grayscale in vanilla and tinted by the biome colour at
 * runtime; the loader detects "all pixels have r==g==b" and applies the tint
 * only then, so packs with the colour already baked in are not double-tinted.
 */
#ifndef MC_TEXTURE_H
#define MC_TEXTURE_H

#include <windows.h>

#include <stdbool.h>
#include <stddef.h>

#include "gl_loader.h"

typedef struct {
    const char *file;   /* file name, without directory */
    const char *tint;   /* "#RRGGBB" or NULL */
    bool nearest;       /* keep GL_NEAREST when true (pixel art) */
} TexLayer;

/* Decodes one PNG into RGBA8. Caller frees. */
bool tex_load_rgba(const char *utf8_path, int *w, int *h, unsigned char **pixels);

/* Decodes a PNG that is already in memory (a jar entry). Caller frees. */
bool tex_decode_rgba_mem(const void *data, size_t len, int *w, int *h, unsigned char **pixels);

/* Loads the texture pack that gameassets.c generated from the player's jar.
 * Layers are looked up by name ("stone.png", "item/stick.png"). */
bool tex_pack_load_file(const char *utf8_path);
void tex_pack_unload(void);
bool tex_pack_get(const char *name, int *w, int *h, unsigned char **px);
int tex_pack_count(void);
const char *tex_pack_name(int i);

/* Builds the array texture. Missing entries become a magenta/black checker so
 * the game still starts when the texture set is not where it expects it. */
GLuint tex_array_build(const TexLayer *layers, int count, int *out_size);

/* Same, but from explicit entry names (the item-icon array). */
GLuint tex_array_build_names(const char *const *names, int count, int *out_size);

/* The block array last built, so screens can restore it after drawing item
 * icons from itemdb's array. */
unsigned int tex_block_array(void);
void tex_set_block_array(unsigned int tex);

/* Directory search list, most specific first (fallback when no pack exists). */
void tex_set_search_paths(const char *const *dirs, int count);
const char *tex_last_dir_used(void);

#endif /* MC_TEXTURE_H */
