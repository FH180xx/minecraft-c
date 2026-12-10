/*
 * credentials.h - the saved login, encrypted on disk.
 *
 * The account (name, uuid, tokens, skin site) is packed into a small blob and
 * encrypted with Windows DPAPI (current user scope), then written next to the
 * executable as credentials.bin. That means:
 *
 *   · another Windows user on this machine cannot decrypt it
 *   · the file is useless when copied to a different account/machine
 *   · there is no key of ours to keep secret (DPAPI derives it from the login)
 *
 * It is not protection against malware running as the same user -- no token
 * store is; signing out deletes the file again.
 */
#ifndef MC_CREDENTIALS_H
#define MC_CREDENTIALS_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    int version;
    int source; /* ACCT_* from menu.h */
    char username[64];
    char uuid[64];
    char token[1024];
    char xuid[64];
    char site[128];
    char refresh[2048]; /* reserved for the MSA refresh token */
} Credentials;

/* Fills the path used for a given executable directory. */
void cred_default_path(const char *exe_dir, char *out, size_t cap);

bool cred_save(const char *path, const Credentials *c);
bool cred_load(const char *path, Credentials *c);
void cred_clear(const char *path);
bool cred_exists(const char *path);

/* Exposed for the test: raw DPAPI wrappers. */
bool cred_protect(const void *plain, size_t len, unsigned char **out, size_t *out_len);
bool cred_unprotect(const void *blob, size_t len, unsigned char **out, size_t *out_len);

#endif /* MC_CREDENTIALS_H */
