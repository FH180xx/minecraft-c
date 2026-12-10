/*
 * screen_inventory.h - the inventory / crafting screen.
 *
 * This is the C translation of the screen's web reference: three panels in one
 * row (category rail, searchable item catalogue, player + armour + 2x2 crafting
 * + backpack), rendered entirely with the game's rounded-rect UI renderer and
 * the role-based M3 palette. The model lives in inventory.c; this file owns only
 * layout, hit-testing, animation and drawing.
 */
#ifndef MC_SCREEN_INVENTORY_H
#define MC_SCREEN_INVENTORY_H

#include <stdbool.h>

#include "inventory.h"
#include "m3.h"
#include "widgets.h"

#define INV_FILTER_MAX 1024
#define INV_RIPPLE_MAX 12
#define INV_ANIM_COUNT (INV_STORAGE + INV_CRAFT + 1)

typedef struct {
    Spring s_scale;
    Spring s_layer;
    float scale;
    float layer;
    float flash;
} InvSlotAnim;

typedef struct {
    Spring s_scale;
    Spring s_layer;
    float scale;
    float layer;
} InvTabAnim;

typedef struct {
    float x, y;
    float t;
    bool active;
} InvRipple;

typedef struct {
    Inventory *inv;
    char player[64];

    bool open;
    bool closing;
    bool finished;
    bool request_close;
    bool wants_hand;
    float t;

    Spring s_open;
    Spring s_scrim;
    Spring s_rail;
    Spring s_cat;
    Spring s_inv;

    TextField search;
    int category;
    bool recipe_mode;
    float scroll;

    int filtered[INV_FILTER_MAX];
    int filtered_count;
    int recipes[32];
    int recipe_count;

    /* layout, in dp, recomputed every frame */
    Rect panel_rail;
    Rect panel_cat;
    Rect panel_inv;
    Rect tabs[ITEMCAT_COUNT];
    Rect search_r;
    Rect search_clear;
    Rect seg_item;
    Rect seg_recipe;
    Rect cat_grid;
    Rect cat_scroll_track;
    Rect cat_scroll_thumb;
    Rect inv_header;
    Rect avatar;
    Rect armor[INV_ARMOR];
    Rect craft[INV_CRAFT];
    Rect craft_out;
    Rect craft_arrow;
    Rect backpack[INV_MAIN];
    Rect hotbar[INV_HOTBAR];
    Rect btn_close;
    Rect btn_save;
    Rect btn_sort;
    Rect craft_label;
    Rect craft_hint;
    Rect armor_label;
    float k;
    float slot;
    float slot_gap;
    float cat_slot;
    float cat_gap;
    float pad;

    InvSlotAnim anim[INV_ANIM_COUNT];
    InvSlotAnim cat_anim[36];
    InvTabAnim tab_anim[ITEMCAT_COUNT];
    Btn b_close;
    Btn b_save;
    Btn b_sort;
    InvRipple ripples[INV_RIPPLE_MAX];

    int hover_zone;  /* -1 none, INV_ZONE_* */
    int hover_index; /* index inside the zone */
    int hover_recipe;
    float tooltip_t;

    bool scroll_drag;
    float scroll_drag_y;
    float scroll_drag_start;

    char status[192];
    float status_t;
    bool status_error;
    float dirty_timer;

    int hotbar_flash;
    float hotbar_flash_t;
    bool was_open;
} InventoryScreen;

void inventory_screen_init(InventoryScreen *s);
void inventory_screen_enter(InventoryScreen *s, Inventory *inv, const char *player);
void inventory_screen_update(InventoryScreen *s, Input *in, float dt);
void inventory_screen_draw(InventoryScreen *s);

#endif /* MC_SCREEN_INVENTORY_H */
