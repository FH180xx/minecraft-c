/*
 * svgpath.h - tiny SVG path filler used for the survival HUD icons.
 *
 * Only the subset the icons need is implemented: M/L/H/V/C/S/Q/T/Z, absolute
 * and relative, with implicit command repetition exactly like SVG. Curves are
 * flattened and filled with the non-zero winding rule, 8x supersampled, into a
 * square RGBA bitmap (white RGB, coverage in alpha) so the UI tint multiplies
 * the colour.
 */
#ifndef MC_SVGPATH_H
#define MC_SVGPATH_H

#include <stdbool.h>

/* Renders a path whose design space is 24x24 units into size x size RGBA. */
bool svg_fill_path(const char *d, int size, unsigned char *rgba);

#endif
