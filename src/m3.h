/*
 * m3.h - Material Design 3 type/color/motion primitives shared by every module.
 *
 * Source contract for the numbers in theme.c: every size, line height, tracking,
 * radius and spring value comes from the M3 Expressive token set
 * (m3.material.io / androidx.compose.material3.tokens). Values that are NOT in
 * M3 are marked "design decision" where they are used.
 */
#ifndef MC_M3_H
#define MC_M3_H

#include <stdbool.h>
#include <stdint.h>

/* ------------------------------------------------------------------ geometry */

typedef struct {
    float x, y, w, h;
} Rect;

/* Per-corner radii, clockwise from top-left. Corners are the only shapes this
 * game draws: a "circle" is just a rounded rect whose radius == half size. */
typedef struct {
    float tl, tr, br, bl;
} Corners;

/* ------------------------------------------------------------------- colors */

typedef struct {
    float r, g, b, a;
} Color;

static inline Color color_rgba(float r, float g, float b, float a)
{
    Color c;
    c.r = r;
    c.g = g;
    c.b = b;
    c.a = a;
    return c;
}

static inline Color color_hex(uint32_t rgb, float a)
{
    Color c;
    c.r = (float)((rgb >> 16) & 0xFFu) / 255.0f;
    c.g = (float)((rgb >> 8) & 0xFFu) / 255.0f;
    c.b = (float)(rgb & 0xFFu) / 255.0f;
    c.a = a;
    return c;
}

static inline Color color_alpha(Color c, float a)
{
    c.a = a;
    return c;
}

static inline Color color_mix(Color a, Color b, float t)
{
    Color c;
    c.r = a.r + (b.r - a.r) * t;
    c.g = a.g + (b.g - a.g) * t;
    c.b = a.b + (b.b - a.b) * t;
    c.a = a.a + (b.a - a.a) * t;
    return c;
}

/* Composite fg over base with fg's alpha scaled by t (M3 state layer). */
static inline Color color_layer(Color base, Color fg, float t)
{
    float fa = fg.a * t;
    float ba = base.a;
    Color c;
    c.a = fa + ba * (1.0f - fa);
    if (c.a <= 0.00001f) {
        return color_rgba(0.0f, 0.0f, 0.0f, 0.0f);
    }
    c.r = (fg.r * fa + base.r * ba * (1.0f - fa)) / c.a;
    c.g = (fg.g * fa + base.g * ba * (1.0f - fa)) / c.a;
    c.b = (fg.b * fa + base.b * ba * (1.0f - fa)) / c.a;
    return c;
}

static inline Color color_lerp(Color a, Color b, float t)
{
    return color_mix(a, b, t);
}

/* ---------------------------------------------------------------- arithmetic */

#define MC_PI 3.14159265358979f

static inline float mc_clamp(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline float mc_clamp01(float v)
{
    return mc_clamp(v, 0.0f, 1.0f);
}

static inline float mc_lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

static inline float mc_radians(float deg)
{
    return deg * (MC_PI / 180.0f);
}

static inline float mc_smooth(float t)
{
    t = mc_clamp01(t);
    return t * t * (3.0f - 2.0f * t);
}

/* --------------------------------------------------------------- rectangles */

static inline Rect rect(float x, float y, float w, float h)
{
    Rect r;
    r.x = x;
    r.y = y;
    r.w = w;
    r.h = h;
    return r;
}

static inline Rect rect_inset(Rect r, float d)
{
    return rect(r.x + d, r.y + d, r.w - d * 2.0f, r.h - d * 2.0f);
}

static inline Rect rect_inset2(Rect r, float dx, float dy)
{
    return rect(r.x + dx, r.y + dy, r.w - dx * 2.0f, r.h - dy * 2.0f);
}

static inline Rect rect_offset(Rect r, float dx, float dy)
{
    return rect(r.x + dx, r.y + dy, r.w, r.h);
}

static inline float rect_right(Rect r)
{
    return r.x + r.w;
}

static inline float rect_bottom(Rect r)
{
    return r.y + r.h;
}

static inline float rect_cx(Rect r)
{
    return r.x + r.w * 0.5f;
}

static inline float rect_cy(Rect r)
{
    return r.y + r.h * 0.5f;
}

static inline bool rect_contains(Rect r, float px, float py)
{
    return px >= r.x && py >= r.y && px < r.x + r.w && py < r.y + r.h;
}

static inline Corners corners_all(float r)
{
    Corners c;
    c.tl = c.tr = c.br = c.bl = r;
    return c;
}

/* Radius clamped to half size is what makes corners_all(9999) a circle/stadium. */
static inline Corners corners_lerp(Corners a, Corners b, float t)
{
    Corners c;
    c.tl = mc_lerp(a.tl, b.tl, t);
    c.tr = mc_lerp(a.tr, b.tr, t);
    c.br = mc_lerp(a.br, b.br, t);
    c.bl = mc_lerp(a.bl, b.bl, t);
    return c;
}

/* ------------------------------------------------------------------ typog. */

/* M3 typescale ids. Emphasized variants only change weight (+tracking). */
typedef enum {
    TS_DISPLAY_LARGE = 0,
    TS_DISPLAY_MEDIUM,
    TS_DISPLAY_SMALL,
    TS_HEADLINE_LARGE,
    TS_HEADLINE_MEDIUM,
    TS_HEADLINE_SMALL,
    TS_TITLE_LARGE,
    TS_TITLE_MEDIUM,
    TS_TITLE_SMALL,
    TS_BODY_LARGE,
    TS_BODY_MEDIUM,
    TS_BODY_SMALL,
    TS_LABEL_LARGE,
    TS_LABEL_MEDIUM,
    TS_LABEL_SMALL,
    TS_COUNT
} TypeStyle;

/* Typeface slots: Brand for display/headline/title-large, Plain for the rest. */
enum { MC_FACE_PLAIN = 0, MC_FACE_BRAND = 1 };

typedef struct {
    float size;     /* sp */
    float line;     /* sp */
    float tracking; /* sp */
    int weight;     /* 400 / 500 / 700 */
    int face;       /* MC_FACE_* */
} TextStyle;

const TextStyle *type_style(TypeStyle id, bool emphasized);

/* ---------------------------------------------------------------- palette */

typedef struct {
    Color primary, on_primary, primary_container, on_primary_container;
    Color secondary, on_secondary, secondary_container, on_secondary_container;
    Color tertiary, on_tertiary, tertiary_container, on_tertiary_container;
    Color error, on_error, error_container, on_error_container;
    Color surface, on_surface, surface_variant, on_surface_variant;
    Color surface_container_lowest, surface_container_low, surface_container;
    Color surface_container_high, surface_container_highest;
    Color outline, outline_variant;
    Color inverse_surface, inverse_on_surface, inverse_primary;
    Color scrim, shadow;
} Palette;

extern Palette g_pal;

/* Alternate M3 dark scheme used by the inventory/crafting screen. It is the
 * Purple fallback from the screen's design reference, kept as its own palette so
 * the rest of the shell can stay on the game's Minecraft-seeded scheme. */
extern Palette g_inv_pal;

/* Dark, Minecraft-flavoured baseline scheme (grass / dirt / sky seed colors). */
void theme_init(void);
void theme_init_inventory(void);

/* M3 state layer opacities. */
#define MC_STATE_HOVER 0.08f
#define MC_STATE_FOCUS 0.10f
#define MC_STATE_PRESS 0.10f
#define MC_STATE_DRAG 0.16f

/* M3 shape scale (dp). */
#define MC_SHAPE_XS 4.0f
#define MC_SHAPE_S 8.0f
#define MC_SHAPE_M 12.0f
#define MC_SHAPE_L 16.0f
#define MC_SHAPE_L_INC 20.0f
#define MC_SHAPE_XL 28.0f
#define MC_SHAPE_XL_INC 32.0f
#define MC_SHAPE_XXL 48.0f
#define MC_SHAPE_FULL 9999.0f

/* ------------------------------------------------------------------ motion */

/* M3 expressive scheme springs: damping is a ratio, stiffness is k. */
#define MC_SPATIAL_K_DEFAULT 380.0f
#define MC_SPATIAL_K_FAST 800.0f
#define MC_SPATIAL_K_SLOW 200.0f
#define MC_SPATIAL_Z_DEFAULT 0.8f
#define MC_SPATIAL_Z_FAST 0.6f
#define MC_SPATIAL_Z_SLOW 0.8f
#define MC_EFFECTS_K_DEFAULT 1600.0f
#define MC_EFFECTS_K_FAST 3800.0f
#define MC_EFFECTS_Z 1.0f

typedef struct {
    float value, target, vel;
    float k, zeta;
} Spring;

Spring spring_make(float value, float k, float zeta);
void spring_set(Spring *s, float target);
void spring_jump(Spring *s, float value);
float spring_step(Spring *s, float dt);

static inline float spring_val(const Spring *s)
{
    return s->value;
}

#endif /* MC_M3_H */
