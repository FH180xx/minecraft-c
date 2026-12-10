/*
 * screen_servers.h - the multiplayer screen.
 *
 * Layout, exactly as specified: the server list owns the top of the window with
 * no side columns, the bottom third is a rounded action sheet (添加服务器 /
 * 直接连接 / 编辑 / 删除 + the selected server's details), and in developer
 * mode a log panel sits in the lower right corner with Ctrl+C to copy it.
 */
#ifndef MC_SCREEN_SERVERS_H
#define MC_SCREEN_SERVERS_H

#include <stdbool.h>

#include "m3.h"
#include "servers.h"
#include "widgets.h"

typedef struct {
    float dt;
    float time;
    float scroll;
    Rect back, title, count_chip;
    Rect list;
    Rect sheet;
    Rect detail;
    Rect b_connect, b_add, b_direct, b_edit, b_del, b_refresh;
    Btn bb_connect, bb_add, bb_direct, bb_edit, bb_del, bb_refresh;
    float last_click;  /* double-click detection on the rows */
    int last_click_row;
    Btn btn_back;
    /* form */
    bool form_open;
    int form_mode; /* 0 = 添加, 1 = 编辑, 2 = 直接连接 */
    Rect form, form_title, tf_name_r, tf_addr_r, b_form_ok, b_form_cancel;
    Btn bb_form_ok, bb_form_cancel;
    TextField tf_name, tf_addr;
    /* debug log */
    Rect log_panel;
    bool log_visible;
    float log_copied;
    /* requests */
    bool request_back;
    bool request_connect;
    char connect_host[NET_HOST_MAX];
    unsigned short connect_port;
    bool wants_hand;
} ServerScreen;

void srv_screen_init(ServerScreen *s);
void srv_screen_enter(ServerScreen *s, Servers *sv, bool auto_ping);
void srv_screen_update(ServerScreen *s, Input *in, Servers *sv, bool dev_mode);
void srv_screen_draw(ServerScreen *s, Servers *sv, bool dev_mode);

#endif /* MC_SCREEN_SERVERS_H */
