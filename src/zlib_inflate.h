/*
 * zlib_inflate.h - a minimal zlib/DEFLATE decompressor.
 *
 * Minecraft compresses every packet after "Set Compression" with zlib, and this
 * toolchain has no zlib, so the inflate half of RFC 1950/1951 lives here:
 * stored, fixed-Huffman and dynamic-Huffman blocks, LZ77 back-references, and
 * the 2-byte zlib header. Deflate (compression) is not needed by a client.
 */
#ifndef MC_ZLIB_INFLATE_H
#define MC_ZLIB_INFLATE_H

#include <stdbool.h>
#include <stddef.h>

/* Inflates a zlib stream. Returns the number of bytes written, or -1. */
long zlib_inflate(const unsigned char *src, size_t src_len, unsigned char *dst, size_t dst_cap);

/* Inflates a raw DEFLATE stream (no zlib header), used by tests. */
long deflate_inflate(const unsigned char *src, size_t src_len, unsigned char *dst,
                     size_t dst_cap);

#endif /* MC_ZLIB_INFLATE_H */
