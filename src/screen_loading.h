/*
 * screen_loading.h - the connecting overlay.
 *
 * Shown over the server list from the moment 连接 is pressed until the world is
 * up: connection, login, encryption, configuration, chunk loading and world
 * generation each get a row with their own progress. On failure the same card
 * turns into the error state with 重试 / 关闭.
 */
#ifndef MC_SCREEN_LOADING_H
#define MC_SCREEN_LOADING_H

#include <stdbool.h>

#include "join.h"
#include "net.h"
#include "ui.h"
#include "widgets.h"

enum {
    LOAD_STEP_CONNECT = 0,
    LOAD_STEP_LOGIN,
    LOAD_STEP_CRYPTO,
    LOAD_STEP_CONFIG,
    LOAD_STEP_CHUNKS,
    LOAD_STEP_WORLD,
    LOAD_STEP_COUNT
};

typedef struct {
    bool active;
    bool failed;
    bool cancelled;
    char name[64];
    char host[NET_HOST_MAX];
    unsigned short port;
    int phase;
    int chunks;
    int blocks;
    int encrypted;
    float progress;   /* 0..1 overall */
    float shown;      /* eased towards progress */
    float time;
    float spin;       /* spinner phase */
    float fail_anim;
    char status[128];
    char error[192];
    Rect card;
    Rect btn_cancel;
    Rect btn_retry;
    Rect btn_close;
    Btn b_cancel, b_retry, b_close;
    bool request_cancel;
    bool request_retry;
    bool request_close;
} LoadScreen;

void load_screen_init(LoadScreen *ls);
void load_screen_begin(LoadScreen *ls, const char *name, const char *host, unsigned short port);
void load_screen_sync(LoadScreen *ls, const JoinSnapshot *snap, float dt);
void load_screen_fail(LoadScreen *ls, const char *error);
void load_screen_demo(LoadScreen *ls);
void load_screen_update(LoadScreen *ls, Input *in, float dt);
void load_screen_draw(LoadScreen *ls);

#endif /* MC_SCREEN_LOADING_H */
