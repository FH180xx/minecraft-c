/*
 * settings.h - settings page: render distance / boundary fog sliders,
 * developer verification mode and its red warning panel, and LAN hosting.
 */
#ifndef MC_SETTINGS_H
#define MC_SETTINGS_H

#include <stdbool.h>

#include "m3.h"
#include "widgets.h"

typedef struct {
    float dt;
    float time;

    /* page */
    Rect back, title;
    Rect overline, headline, body;
    Rect card, card_switch, row_title, row_desc;
    Rect card2, card2_switch, row2_title, row2_desc;
    /* LAN hosting */
    Rect card3, row3_title, row3_desc, lan_minus, lan_plus, lan_toggle;
    /* render distance + boundary fog */
    Rect card_view, view_title, view_desc;
    Rect rd_label, rd_track, fs_label, fs_track, fe_label, fe_track;
    Rect rd_value, fs_value, fe_value;
    bool drag_rd, drag_fs, drag_fe;
    int render_distance; /* chunks, 2..8 */
    int fog_start;       /* blocks */
    int fog_end;         /* blocks */
    bool view_dirty;
    char path[600];      /* settings.txt next to the exe */
    Btn btn_lan_minus, btn_lan_plus, btn_lan_toggle;
    Rect warn, note;
    Btn btn_back, btn_row, btn_row2;
    Spring s_switch; /* 0 = off, 1 = on */

    /* warning dialog */
    bool dialog_open;
    Spring s_dlg_alpha, s_dlg_scale, s_scrim;
    Rect dlg, dlg_icon, dlg_head, dlg_body;
    Rect dlg_b_cancel, dlg_b_confirm;
    Btn btn_cancel, btn_confirm;
    bool focus_visible;
    int focus;

    bool dev_mode;
    bool trace_window; /* second, developer-only option */
    bool just_enabled; /* one-shot: the app logs the account when this turns true */
    bool request_back;
    bool request_lan_toggle; /* ask the app to open/close the LAN server */
    int lan_port;            /* the port the user picked */
    bool lan_open;           /* the app tells us whether it is running */
    bool lan_busy;           /* the port was occupied: hide the open button */
    char lan_hint[96];
    bool wants_hand;
} Settings;

void settings_init(Settings *s);
/* Load/save render distance + fog range; path may be empty to skip I/O. */
void settings_load(Settings *s, const char *path);
void settings_save(Settings *s);
void settings_enter(Settings *s);
void settings_update(Settings *s, Input *in);
void settings_draw(Settings *s);
bool settings_dev_mode(const Settings *s);
bool settings_take_just_enabled(Settings *s);
void settings_open_warning(Settings *s);

#endif /* MC_SETTINGS_H */
