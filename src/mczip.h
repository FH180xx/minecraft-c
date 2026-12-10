/*
 * mczip.h - read-only access to a Java client .jar (a plain ZIP archive).
 *
 * The game ships no Mojang art. At startup the player drops their own client
 * jar into a folder next to the executable and this module opens it, reads
 * version.json and pulls the block textures / models out of it.
 *
 * Only what a client jar needs is implemented: the central directory, stored
 * and deflated entries, 32-bit sizes (no ZIP64) and raw DEFLATE through the
 * existing inflate.c. Nothing is written; extraction is the caller's job.
 */
#ifndef MC_MCZIP_H
#define MC_MCZIP_H

#include <stdbool.h>
#include <stddef.h>

typedef struct McZip McZip;

/* Opens the archive. Returns NULL when the file is missing or not a ZIP. */
McZip *mczip_open(const char *utf8_path);
void mczip_close(McZip *z);

int mczip_count(const McZip *z);
const char *mczip_name(const McZip *z, int index);
unsigned long mczip_size(const McZip *z, int index);

/* Case-sensitive lookup by full entry name ("assets/minecraft/..."). -1 when
 * the jar does not contain it. */
int mczip_find(const McZip *z, const char *name);

/* Decompresses one entry into a malloc'd buffer (NUL-terminated for text).
 * Returns false on a corrupt archive or out of memory. */
bool mczip_read(const McZip *z, int index, unsigned char **out, size_t *out_len);

/* Convenience: read a text entry and NUL-terminate it. */
char *mczip_read_text(const McZip *z, int index);

#endif /* MC_MCZIP_H */
