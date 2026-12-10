/* screen_saves.h - single-player save slot picker. */
#ifndef MC_SCREEN_SAVES_H
#define MC_SCREEN_SAVES_H

#include <stdbool.h>

#include "m3.h"
#include "widgets.h"
#include "worldsave.h"

typedef struct {
    char dir[600];
    SaveInfo slot_info[SAVE_SLOTS];
    float dt;
    float time;
    bool wants_hand;

    Rect panel;
    Rect title;
    Rect sub;
    Rect row[SAVE_SLOTS];
    Rect b_main[SAVE_SLOTS];
    Rect b_del[SAVE_SLOTS];
    Rect b_back;
    Btn bb_main[SAVE_SLOTS];
    Btn bb_del[SAVE_SLOTS];
    Btn bb_back;

    bool request_back;
    int request_load;  /* 0..SAVE_SLOTS-1, -1 none */
    int request_new;
    int request_delete;
} SaveScreen;

void save_screen_enter(SaveScreen *s, const char *dir);
void save_screen_update(SaveScreen *s, Input *in, float dt);
void save_screen_draw(SaveScreen *s);

#endif /* MC_SCREEN_SAVES_H */
