/*
 * login.h - the sign-in page. Three ways in, all built from rounded rects:
 *   · 微软账户  : OAuth device code (browser + floating code window)
 *   · 离线账号  : nickname -> Java offline UUID, no network
 *   · 皮肤站    : authlib-injector / Yggdrasil account on a skin site
 * When developer verification mode + the trace option are on, a scrollable
 * "total output" window shows every request/response with one-click copy.
 */
#ifndef MC_LOGIN_H
#define MC_LOGIN_H

#include <stdbool.h>

#include "m3.h"
#include "msa.h"
#include "widgets.h"

enum { LOGIN_MODE_MSA = 0, LOGIN_MODE_OFFLINE, LOGIN_MODE_SKIN };

typedef struct {
    float dt;
    float time;

    /* page */
    Rect back, title;
    Rect overline, headline, body;
    Rect seg[3];
    Rect card;
    Rect b_msa_r, b_offline_r, b_skin_r;
    Rect steps, step_rows[4];
    Rect tf_name_r, note_offline;
    Rect lbl_host, lbl_user, lbl_pass;
    Rect tf_host_r, tf_user_r, tf_pass_r, b_skin, note_skin, skin_status;
    Rect b_trace;
    Btn btn_back, btn_seg[3], btn_msa, btn_offline, btn_skin, btn_trace;
    TextField tf_name, tf_host, tf_user, tf_pass;

    int mode;
    int focus;
    bool focus_visible;

    /* Microsoft device-code dialog */
    bool dialog_open;
    Spring s_dlg_alpha, s_dlg_scale, s_scrim;
    Rect dlg, dlg_head, dlg_body, dlg_code, dlg_status, dlg_progress;
    Rect dlg_b_copy, dlg_b_browser, dlg_b_cancel, dlg_b_done, dlg_b_retry;
    Btn btn_copy_code, btn_browser, btn_cancel, btn_done, btn_retry, btn_code_tile;
    int dlg_focus;
    char code[32];
    char verify_uri[256];
    bool browser_opened;
    bool browser_failed;
    float copied_timer;
    int last_phase;

    /* total output window (developer) */
    bool trace_available; /* set by the app: dev mode && trace option */
    bool trace_open;
    float trace_scroll;
    float trace_copied;
    Rect trace_card, trace_head, trace_view, trace_b_copy, trace_b_close;
    Btn b_trace_copy, b_trace_close;

    /* skin site status, written by the app */
    bool skin_busy;
    bool skin_failed;
    char skin_error[512];

    /* requests raised for the app shell */
    bool request_back;
    bool request_msa;
    bool request_offline;
    bool request_skin;
    char offline_name[64];
    char skin_host[128];
    char skin_user[96];
    char skin_pass[96];

    bool wants_hand;
} Login;

void login_init(Login *l);
void login_enter(Login *l);
void login_update(Login *l, Input *in, MsaSession *session);
void login_draw(Login *l, const MsaSnapshot *snap);
void login_open_dialog(Login *l);
void login_close_dialog(Login *l);
void login_restart(Login *l);
void login_open_trace(Login *l);

#endif /* MC_LOGIN_H */
