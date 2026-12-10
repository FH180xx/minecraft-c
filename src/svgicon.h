/*
 * svgicon.h - HUD icon geometry.
 *
 * The icons are only used as path data now: the 16x16 vanilla HUD art replaced
 * the rasterised icon atlas, so `build.bat icons` rasterises these paths with
 * tools/svgicon_test.c instead of a GL texture. The path source lives in
 * svgicon_paths.c.
 */
#ifndef MC_SVGICON_H
#define MC_SVGICON_H

enum { ICON_HEART = 0, ICON_DRUMSTICK = 1, ICON_COUNT };

/* SVG path data for one icon (design box 24x24). */
const char *svgicon_path(int icon);

#endif
