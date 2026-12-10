/*
 * svgicon_paths.c - the SVG source of the survival HUD icons.
 *
 * Both are 24x24 faces, filled with the non-zero rule. Kept in their own
 * translation unit so tools/svgicon_test can rasterise them without pulling in
 * OpenGL or the UI.
 */
#include "svgicon.h"

#include <stddef.h>

/* Material "favorite": two lobes and a pointed bottom. */
static const char *const kHeart =
    "M12 21.35l-1.45-1.32C5.4 15.36 2 12.28 2 8.5 2 5.42 4.42 3 7.5 3"
    "c1.74 0 3.41.81 4.5 2.09C13.09 3.81 14.76 3 16.5 3 19.58 3 22 5.42 22 8.5"
    "c0 3.78-3.4 6.86-8.55 11.54L12 21.35z";

/* Material Design Icons "food-drumstick" (Apache-2.0, Pictogrammers).
 * A single flat silhouette: no highlight, no shading, so the HUD can tint it
 * pure white and it still reads at 18-22 px. */
static const char *const kDrumstick =
    "M20.16 12.73C22.93 9.96 22.57 5.26 19.09 3C17.08 1.67 14.39 1.66 12.36 2.97"
    "C10.6 4.1 9.63 5.86 9.46 7.68C9.33 9 8.83 10.23 7.91 11.15L7.88 11.18"
    "C6.72 12.34 6.72 14.11 7.81 15.19L8.8 16.18C9.89 17.27 11.66 17.27 12.75 16.18"
    "C13.72 15.21 15 14.68 16.39 14.53C17.76 14.38 19.1 13.78 20.16 12.73z"
    "M12.15 8.9L3.45 14.5L6.15 18.7L14.85 13.1z"
    "M7.0 17.0C7.0 15.56 5.84 14.4 4.4 14.4C2.96 14.4 1.8 15.56 1.8 17.0"
    "C1.8 18.44 2.96 19.6 4.4 19.6C5.84 19.6 7.0 18.44 7.0 17.0z";

const char *svgicon_path(int icon)
{
    if (icon == ICON_HEART) {
        return kHeart;
    }
    if (icon == ICON_DRUMSTICK) {
        return kDrumstick;
    }
    return NULL;
}
