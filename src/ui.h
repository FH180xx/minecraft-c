/*
 * ui.h - immediate-mode UI renderer.
 *
 * The whole game shell is drawn with ONE primitive: an anti-aliased rounded
 * rectangle with independent corner radii, optional rotation, vertical gradient,
 * stroke band or soft shadow falloff. Icons are compositions of that primitive
 * (a circle = rounded rect with radius == half size, a cross = two rotated
 * rounded rects), which is what "only rounded rectangles" means here.
 *
 * Coordinates are dp (density-independent). The renderer multiplies by the
 * current UI scale (dpi * window fit) on the way to pixels.
 */
#ifndef MC_UI_H
#define MC_UI_H

#include <stdbool.h>

#include "m3.h"

bool ui_init(void);
void ui_shutdown(void);

/* Starts a frame. w_px/h_px are the framebuffer size, scale is px per dp. */
void ui_begin(int w_px, int h_px, float scale);
void ui_end(void);

float ui_scale(void);
float ui_w(void);
float ui_h(void);
float ui_to_px(float dp);
float ui_to_dp(float px);

/* Flushes whatever is batched (needed before scissor changes). */
void ui_flush(void);
void ui_clip_push(Rect r);
void ui_clip_pop(void);

/* Rounded clip: content outside the rounded rect is discarded in the shader,
 * so inset scenes can overflow their host without breaking its corners. */
void ui_clip_round_push(Rect r, float radius);
void ui_clip_round_pop(void);

/* Shapes. blur/shadow are dp. */
void ui_fill(Rect r, Corners c, Color col);
void ui_fill_grad(Rect r, Corners c, Color top, Color bottom);
void ui_fill_rot(Rect r, Corners c, float radians, Color col);
void ui_stroke(Rect r, Corners c, float width, Color col);
void ui_soft(Rect r, Corners c, float blur, Color col);
void ui_shadow(Rect r, Corners c, float blur, Color col);

/* Textured rounded rect: samples the block texture array (one layer per
 * texture). Used by the inventory for real block icons; tint is multiplied into
 * the texture so a grayscale source can be coloured. */
void ui_set_texture_array(unsigned int tex);
unsigned int ui_texture_array(void);
void ui_tex(Rect r, Corners c, float layer, Color tint);

/* Text. y_top is the top of the M3 line box, not the baseline. */
void ui_text(float x, float y_top, const char *s, const TextStyle *st, Color col);
void ui_text_center(float cx, float y_top, const char *s, const TextStyle *st, Color col);
void ui_text_right(float x_right, float y_top, const char *s, const TextStyle *st, Color col);
void ui_text_in(Rect box, float x_offset, const char *s, const TextStyle *st, Color col);
void ui_text_center_in(Rect box, const char *s, const TextStyle *st, Color col);
void ui_text_ellipsis(float x, float y_top, float max_w, const char *s, const TextStyle *st,
                      Color col);
float ui_text_width(const char *s, const TextStyle *st);
float ui_line_height(const TextStyle *st);
float ui_text_wrapped(float x, float y_top, float max_w, const char *s, const TextStyle *st,
                      Color col);
float ui_text_height_wrapped(float max_w, const char *s, const TextStyle *st);

#endif /* MC_UI_H */
