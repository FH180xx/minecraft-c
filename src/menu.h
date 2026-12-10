/*
 * menu.h - phase-1 screen: MD3 Expressive main menu + login-message dialog.
 */
#ifndef MC_MENU_H
#define MC_MENU_H

#include <stdbool.h>

#include "launcher.h"
#include "m3.h"
#include "widgets.h"

/* Where the signed-in account came from. */
enum {
    ACCT_NONE = 0,
    ACCT_MSA,     /* Microsoft device-code login */
    ACCT_OFFLINE, /* nickname -> Java offline UUID */
    ACCT_SKIN     /* third-party skin site (authlib-injector) */
};

/* Account shown in the menu / dialogs: either an in-app login or whatever the
 * launcher passed on the command line (LoginDump). */
typedef struct {
    bool online; /* true for any in-app login below */
    int source;  /* ACCT_* */
    char username[64];
    char uuid[64];
    char token[1024];
    char xuid[64];
    char site[128]; /* skin site host, ACCT_SKIN only */
    int kind;       /* LoginKind */
} Account;

typedef struct {
    float dt;
    float time;

    bool wide;
    Rect topbar, mark, wordmark, chip_phase;
    Rect icon_acct, icon_quit, icon_back;
    Rect overline, headline, body;
    Rect btn[4];
    Rect account;
    Rect login_pill; /* "登录" pill inside the account card while signed out */
    Rect hero, scene, hero_chip;
    Rect footer_l, footer_r;

    Btn b_btn[4];
    Btn b_account;
    Btn b_icon_acct;
    Btn b_icon_quit;
    Btn b_login; /* "登录" pill inside the account card (shown when signed out) */

    int focus_index;
    bool focus_visible;

    /* account dialog */
    bool dialog_open;
    int dialog_focus;
    Spring s_dlg_scale, s_dlg_alpha, s_scrim;
    Rect dlg, dlg_head, dlg_body, dlg_info, dlg_verdict;
    Rect dlg_copy, dlg_close, dlg_signout;
    Rect dlg_switch; /* "switch account": open the login page, keep the account */
    Btn b_dlg_copy, b_dlg_close, b_dlg_signout;
    Btn b_dlg_switch;

    /* snackbar */
    char snack[192];
    float snack_timer;
    Spring s_snack_y, s_snack_alpha;

    /* entrance */
    Spring intro_title, intro_btn[4], intro_account, intro_hero, intro_top;
    float intro_t;

    bool request_quit;
    bool wants_hand;

    /* requests raised by the menu for the app shell */
    bool request_world;    /* enter the 3D world */
    bool request_servers;  /* open the multiplayer screen */
    bool request_login;    /* go to the login screen */
    bool request_settings; /* go to the settings screen */
    bool request_signout; /* drop the online account */
    bool request_switch;  /* open the login page without dropping it   */
} Menu;

void menu_init(Menu *m);
void menu_update(Menu *m, Input *in, const LoginInfo *li, const Account *acct);
void menu_draw(Menu *m, const LoginInfo *li, const Account *acct);
void menu_toast(Menu *m, const char *text);

#endif /* MC_MENU_H */
