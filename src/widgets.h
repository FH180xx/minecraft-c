/*
 * widgets.h - the shared MD3 interactive pieces used by every screen.
 *
 * Only rounded rectangles: a button is a rounded rect with a state layer and a
 * shape morph, an icon is a handful of rounded rects, a progress bar is a track
 * plus a sliding rounded rect.
 */
#ifndef MC_WIDGETS_H
#define MC_WIDGETS_H

#include <stdbool.h>

#include "m3.h"

/* Input snapshot for one frame (pixels plus a dp projection). */
typedef struct {
    float x, y; /* client pixels */
    float mx_dp, my_dp;
    bool down, pressed, released;
    bool mouse_in;
    bool keys[256];
    bool key_pressed[256];
    float wheel;
    float mdx;      /* raw look delta while the pointer is captured */
    float mdy;
    bool click_left;
    bool click_right;
    char chars[96]; /* UTF-8 typed this frame (WM_CHAR) */
    int chars_len;
} Input;

typedef enum {
    BTN_FILLED = 0,
    BTN_TONAL,
    BTN_OUTLINED,
    BTN_TEXT
} BtnStyle;

typedef enum {
    ICON_NONE = 0,
    ICON_BLOCK,
    ICON_PEOPLE,
    ICON_TUNE,
    ICON_DOOR,
    ICON_X,
    ICON_PERSON,
    ICON_CHEVRON,
    ICON_BACK,
    ICON_COPY,
    ICON_BROWSER,
    ICON_CHECK,
    ICON_SEARCH,
    ICON_SAVE,
    ICON_SORT,
    ICON_LEAF,
    ICON_GEAR,
    ICON_PALETTE,
    ICON_INGOT,
    ICON_GRID,
    ICON_ARROW_RIGHT,
    ICON_HELMET,
    ICON_CHESTPLATE,
    ICON_LEGGINGS,
    ICON_BOOTS,
    ICON_PLUS
} IconKind;

typedef struct {
    Rect r;
    bool hover;
    bool held;
    bool focused;
    bool enabled;
    float layer;
    float press_flash;
    float morph;
    float scale;
    Spring s_scale;
    Spring s_morph;
    Spring s_layer;
} Btn;

Color col_fade(Color c, float a);

void btn_init(Btn *b, float scale);
/* Hit-tests and returns true on click (mouse release inside or key activate). */
bool btn_interact(Btn *b, Rect r, bool enabled, Input *in, bool focused, bool key_activate,
                  bool *hover_any);
/* Advances springs: spatial for size/shape, effects for the tint. */
void btn_animate(Btn *b, float dt, bool focus_visible, float hover_scale);
void draw_button(Btn *b, const char *label, BtnStyle style, IconKind icon, const TextStyle *st,
                 bool show_focus);
void draw_icon(IconKind kind, Rect box, Color col);

/* Indeterminate M3 linear progress: 4dp track, sliding 30% indicator. */
void draw_progress(Rect track, float phase, Color track_col, Color active_col);

/* M3 switch: 52x32 track, handle 16dp (off) -> 24dp (on), all rounded rects.
 * pos is the selection spring value (0 = off, 1 = on). */
void draw_switch(Rect track, float pos, float state_layer);

/* --------------------------------------------------------------- text field
 * Single-line, caret only, optional masking (passwords). Editing comes from
 * WM_CHAR (UTF-8) plus Backspace and Ctrl+V; Tab/Esc are handled by the page. */
typedef struct {
    char text[128];
    int len;
    int max_len;
    bool masked;
    bool focused;
    float blink;
} TextField;

void tf_init(TextField *f, int max_len, bool masked);
/* Returns true when the content changed this frame. */
bool tf_edit(TextField *f, Rect r, Input *in, float dt, bool enabled, bool *hover_any);
void tf_draw(TextField *f, Rect r, const char *placeholder, const TextStyle *st);

#endif /* MC_WIDGETS_H */
