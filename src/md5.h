/*
 * md5.h - the one crypto primitive this project needs: Java's
 * UUID.nameUUIDFromBytes("OfflinePlayer:<name>") for offline accounts, so the
 * UUID matches what the vanilla launcher / PCL would hand to servers.
 */
#ifndef MC_MD5_H
#define MC_MD5_H

#include <stddef.h>

void md5_bytes(const void *data, size_t len, unsigned char out[16]);

/* Dashed, lowercase, version-3 UUID for an offline player name. */
void uuid_offline(const char *name, char out[37]);

/* Dashed lowercase uuid from 16 raw bytes (many services return hex already). */
void uuid_format(const unsigned char raw[16], char out[37]);

/* Turns "069a79f444e94726a5befca90e38aaf5" into the dashed form (no-op when the
 * input is already dashed). */
void uuid_dashify(const char *in, char *out, size_t cap);

#endif /* MC_MD5_H */
