/*
 * launcher.h - the login message a Minecraft launcher passes on the command
 * line. This mirrors LoginDump.java exactly:
 *
 *     --username <name> --uuid <uuid> --accessToken <token> --userType <msa>
 *     --xuid <xuid> --clientId <id> --profileProperties <json>
 *
 * Rule from the Java reference: a token starting with '-' and longer than one
 * character starts a new key, and every following token until the next key is
 * that key's value list (the first value is what we display).
 */
#ifndef MC_LAUNCHER_H
#define MC_LAUNCHER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char username[128];
    char uuid[160];
    char access_token[1024];
    char user_type[48];
    char xuid[96];
    char client_id[160];

    bool has_username;
    bool has_uuid;
    bool has_token;
    bool has_user_type;
    bool has_xuid;
    bool has_client_id;

    bool full_token;
    bool token_equals_uuid;
    int arg_count;
} LoginInfo;

typedef enum {
    LOGIN_GUEST = 0, /* nothing was passed: local placeholder player */
    LOGIN_MSA,       /* userType == msa: Microsoft account */
    LOGIN_MOJANG,
    LOGIN_LEGACY,
    LOGIN_OTHER
} LoginKind;

void launcher_parse(LoginInfo *li, int argc, char **argv);

LoginKind launcher_kind(const LoginInfo *li);
const char *launcher_kind_name(const LoginInfo *li); /* 微软账户 / Mangjong / 离线 ... */
const char *launcher_kind_subtitle(const LoginInfo *li);
const char *launcher_tag(const LoginInfo *li); /* 正版 / 离线 / 访客 */

/* Masked the same way LoginDump does: first 5 + ***** + last 5. */
/* Sensitive values are never shown in full: only the first and last character
 * survive, e.g. "0…5". Applies to the access token and, since it identifies the
 * account just as well, to the UUID. */
void secret_mask(const char *value, char *out, size_t cap);
void launcher_token_masked(const LoginInfo *li, char *out, size_t cap);
void launcher_uuid_masked(const LoginInfo *li, char *out, size_t cap);

/* Multi-line report shaped like LoginDump's console output (for the clipboard). */
void launcher_report(const LoginInfo *li, char *out, size_t cap);

#endif /* MC_LAUNCHER_H */
