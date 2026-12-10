/*
 * pngsave.h - PNG writer with stored (uncompressed) deflate blocks.
 * No zlib, no libpng: the screenshot path is the only user, so file size does
 * not matter and zero dependencies does.
 */
#ifndef MC_PNGSAVE_H
#define MC_PNGSAVE_H

#include <stdbool.h>
#include <stdint.h>

/* rgba: width*height*4 bytes, top-down. */
bool png_save_rgba(const char *path_utf8, int width, int height, const unsigned char *rgba);

#endif
