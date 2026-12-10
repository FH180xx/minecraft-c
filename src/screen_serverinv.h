/*
 * screen_serverinv.h - the server's copy of the player inventory.
 *
 * The worker in join.c keeps the 46 slots of window 0 in sync from Window
 * Items / Set Slot packets. This overlay shows them read-only in the sense that
 * no local prediction is made: a click is sent to the server, the server
 * answers with the authoritative Set Slot, and the grid follows. Left/right
 * click pick up or place, Q drops, and clicking outside the grid drops the
 * cursor stack.
 */
#ifndef MC_SCREEN_SERVERINV_H
#define MC_SCREEN_SERVERINV_H

#include <stdbool.h>

#include "join.h"
#include "widgets.h"

typedef struct {
    bool open;
    bool request_close;
    int hover; /* server slot 0..45, or -1 */
    Rect panel;
    Rect grid[45];
    int grid_slot[45];
    Rect title;
    Rect sub;
    Rect close;
    Rect cursor;
    Btn b_close;
    float t;
    float status_t;
    float mx, my;
    char status[160];
    bool wants_hand;
} ServerInvScreen;

void serverinv_init(ServerInvScreen *s);
void serverinv_open(ServerInvScreen *s, JoinSession *js);
void serverinv_update(ServerInvScreen *s, JoinSession *js, Input *in, float dt);
void serverinv_draw(ServerInvScreen *s, JoinSession *js);

#endif /* MC_SCREEN_SERVERINV_H */
