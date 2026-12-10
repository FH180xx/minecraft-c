/*
 * svgicon.h - small HUD icons drawn from SVG path data.
 *
 * The icons are rasterised once into a GL_TEXTURE_2D_ARRAY (one layer each) and
 * drawn through ui_tex, so the HUD keeps the same rounded-rect shader and tint
 * pipeline as the rest of the UI. The path source lives in svgicon_paths.c.
 */
#ifndef MC_SVGICON_H
#define MC_SVGICON_H

#include <stdbool.h>

#include "ui.h"

enum { ICON_HEART = 0, ICON_DRUMSTICK = 1, ICON_COUNT };

/* SVG path data for one icon (design box 24x24). */
const char *svgicon_path(int icon);

/* Builds the two-layer icon texture. Needs a current GL context. */
bool icons_init(void);
void icons_shutdown(void);
/* Draws one icon; restores the block texture array afterwards. */
void icon_draw(int icon, Rect r, Color tint);

#endif
