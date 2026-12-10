/*
 * skinsite.h - third-party skin site accounts (Blessing Skin / LittleSkin and
 * anything else speaking the authlib-injector Yggdrasil API):
 *
 *   POST https://<site>/api/yggdrasil/authserver/authenticate
 *   {"agent":{"name":"Minecraft","version":1},"username":"...","password":"..."}
 *
 * The password is never logged: the trace hook redacts it. Work happens on a
 * worker thread, the UI reads snapshots.
 */
#ifndef MC_SKINSITE_H
#define MC_SKINSITE_H

#include <windows.h>

#include <stdbool.h>

typedef enum {
    SKIN_IDLE = 0,
    SKIN_RUNNING,
    SKIN_SUCCESS,
    SKIN_FAILED
} SkinPhase;

typedef struct {
    CRITICAL_SECTION cs;
    bool inited;
    HANDLE thread;
    bool running;
    volatile LONG cancel;
    SkinPhase phase;
    char host[192];
    char user[96];
    char pass[96];
    char username[64];
    char uuid[64];
    char token[2048];
    char error[512];
} SkinSession;

typedef struct {
    SkinPhase phase;
    char username[64];
    char uuid[64];
    char token[2048];
    char error[512];
} SkinSnapshot;

void skin_init(SkinSession *s);
void skin_shutdown(SkinSession *s);
/* host may be "littleskin.cn" or "https://littleskin.cn/api/yggdrasil". */
bool skin_begin(SkinSession *s, const char *host, const char *user, const char *pass);
void skin_cancel(SkinSession *s);
void skin_snapshot(SkinSession *s, SkinSnapshot *out);

/* Exposed for tools/skin_test.c: URL normalization and response parsing. */
bool skin_parse_site(const char *raw, char *host, size_t host_cap, char *base, size_t base_cap);
bool skin_parse_auth(const char *json, char *user, size_t user_cap, char *uuid, size_t uuid_cap,
                     char *token, size_t token_cap, char *error, size_t error_cap);

#endif /* MC_SKINSITE_H */
