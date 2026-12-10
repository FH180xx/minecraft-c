/*
 * screen_assets.h - the first-run resource gate.
 *
 * Nothing Mojang-made ships with the program, so before the menu can appear the
 * player has to point it at their own client jar. The screen creates/uses
 * <exe dir>\MC-26.2-Assets, shows the jar it found, accepts a manual file name,
 * and displays extraction progress.
 */
#ifndef MC_SCREEN_ASSETS_H
#define MC_SCREEN_ASSETS_H

#include <stdbool.h>

#include "gameassets.h"
#include "widgets.h"

typedef struct {
    AssetGate *g;
    TextField tf;
    Btn b_open;
    Btn b_scan;
    Btn b_load;
    Btn b_quit;
    Btn b_continue;

    Rect card;
    Rect path_r;
    Rect field;
    Rect open_r;
    Rect scan_r;
    Rect load_r;
    Rect quit_r;
    Rect continue_r;
    Rect progress;
    Rect rows[8];
    int row_count;
    Rect row_rect[8];
    int row_hit;

    float t;
    float done_t;
    bool wants_hand;
    bool request_quit;
    bool request_done;
    char hint[192];
    char row_text[8][260];
} AssetScreen;

void assets_screen_init(AssetScreen *s, AssetGate *g);
void assets_screen_update(AssetScreen *s, Input *in, float dt);
void assets_screen_draw(AssetScreen *s);

#endif /* MC_SCREEN_ASSETS_H */
