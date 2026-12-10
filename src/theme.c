/*
 * theme.c - M3 Expressive tokens for the game's dark baseline scheme, plus the
 * spring integrator used by every animation in the shell.
 */
#include "m3.h"

#include <math.h>
#include <string.h>

Palette g_pal;
Palette g_inv_pal;

/* ---------------------------------------------------------------------------
 * Dark scheme.
 *
 * From M3: the 26-role structure and the role pairing rules (on* roles sit on
 * their container, outline >= 3:1 against surface, on surface >= 7:1).
 * My design decision (not in M3): the exact hues/chromas, chosen as a
 * Minecraft-flavoured seed -- grass green primary, dirt brown secondary, sky
 * blue tertiary, warm neutral surfaces.
 * ------------------------------------------------------------------------- */
void theme_init(void)
{
    Palette p;
    memset(&p, 0, sizeof(p));

    p.primary = color_hex(0xA8D48A, 1.0f);      /* grass, tone ~80 */
    p.on_primary = color_hex(0x173205, 1.0f);
    p.primary_container = color_hex(0x2E4B1E, 1.0f);
    p.on_primary_container = color_hex(0xC6EBA8, 1.0f);

    p.secondary = color_hex(0xD9C3A2, 1.0f);     /* dirt / sand */
    p.on_secondary = color_hex(0x332415, 1.0f);
    p.secondary_container = color_hex(0x4B3823, 1.0f);
    p.on_secondary_container = color_hex(0xF4DFC4, 1.0f);

    p.tertiary = color_hex(0x9FCBEB, 1.0f);      /* sky / water */
    p.on_tertiary = color_hex(0x00243A, 1.0f);
    p.tertiary_container = color_hex(0x1E3B50, 1.0f);
    p.on_tertiary_container = color_hex(0xCBE6FA, 1.0f);

    p.error = color_hex(0xFFB4AB, 1.0f);
    p.on_error = color_hex(0x690005, 1.0f);
    p.error_container = color_hex(0x93000A, 1.0f);
    p.on_error_container = color_hex(0xFFDAD6, 1.0f);

    p.surface = color_hex(0x12140D, 1.0f);
    p.on_surface = color_hex(0xE4E2D4, 1.0f);
    p.surface_variant = color_hex(0x44483A, 1.0f);
    p.on_surface_variant = color_hex(0xC5C8B6, 1.0f);

    p.surface_container_lowest = color_hex(0x0A0C07, 1.0f);
    p.surface_container_low = color_hex(0x181B12, 1.0f);
    p.surface_container = color_hex(0x1D2016, 1.0f);
    p.surface_container_high = color_hex(0x272B1E, 1.0f);
    p.surface_container_highest = color_hex(0x323627, 1.0f);

    p.outline = color_hex(0x8E9280, 1.0f);
    p.outline_variant = color_hex(0x44483A, 1.0f);

    p.inverse_surface = color_hex(0xE4E2D4, 1.0f);
    p.inverse_on_surface = color_hex(0x2F3326, 1.0f);
    p.inverse_primary = color_hex(0x466A2A, 1.0f);

    p.scrim = color_hex(0x000000, 1.0f);
    p.shadow = color_hex(0x000000, 1.0f);

    g_pal = p;
}

/* ---------------------------------------------------------------------------
 * Inventory scheme.
 *
 * From the screen's design reference: the exact purple fallback role values.
 * Every colour the inventory paints comes from these role names, never from a
 * literal, so the whole screen can be re-themed by swapping this palette.
 * ------------------------------------------------------------------------- */
void theme_init_inventory(void)
{
    Palette p;
    memset(&p, 0, sizeof(p));

    p.primary = color_hex(0xD2BCFC, 1.0f);
    p.on_primary = color_hex(0x32226F, 1.0f);
    p.primary_container = color_hex(0x4C3889, 1.0f);
    p.on_primary_container = color_hex(0xE9DDFF, 1.0f);

    p.secondary = color_hex(0xCDC1E1, 1.0f);
    p.on_secondary = color_hex(0x332D41, 1.0f);
    p.secondary_container = color_hex(0x4B425D, 1.0f);
    p.on_secondary_container = color_hex(0xE9DDFD, 1.0f);

    p.tertiary = color_hex(0xEFB8C8, 1.0f);
    p.on_tertiary = color_hex(0x492532, 1.0f);
    p.tertiary_container = color_hex(0x6C3644, 1.0f);
    p.on_tertiary_container = color_hex(0xFDDAE1, 1.0f);

    p.error = color_hex(0xF2B8B5, 1.0f);
    p.on_error = color_hex(0x601410, 1.0f);
    p.error_container = color_hex(0x8C1D18, 1.0f);
    p.on_error_container = color_hex(0xF9DEDC, 1.0f);

    p.surface = color_hex(0x141317, 1.0f);
    p.on_surface = color_hex(0xE4E1E7, 1.0f);
    p.surface_variant = color_hex(0x494550, 1.0f);
    p.on_surface_variant = color_hex(0xC9C4D1, 1.0f);

    p.surface_container_lowest = color_hex(0x0F0E11, 1.0f);
    p.surface_container_low = color_hex(0x1C1B1F, 1.0f);
    p.surface_container = color_hex(0x201F23, 1.0f);
    p.surface_container_high = color_hex(0x2B292D, 1.0f);
    p.surface_container_highest = color_hex(0x363438, 1.0f);

    p.outline = color_hex(0x938F9B, 1.0f);
    p.outline_variant = color_hex(0x494550, 1.0f);

    p.inverse_surface = color_hex(0xE4E1E7, 1.0f);
    p.inverse_on_surface = color_hex(0x313034, 1.0f);
    p.inverse_primary = color_hex(0x6750A4, 1.0f);

    p.scrim = color_hex(0x000000, 1.0f);
    p.shadow = color_hex(0x000000, 1.0f);

    g_inv_pal = p;
}

/* ---------------------------------------------------------------------------
 * Type scale: 15 baseline + 15 emphasized styles.
 * Sizes / line heights / tracking / weights are copied from tokens.md; the
 * emphasized set only swaps weight and tracking, exactly as published.
 * ------------------------------------------------------------------------- */
typedef struct {
    float size;
    float line;
    float tracking;
    int weight;
} TypeTok;

static const TypeTok kBaseline[TS_COUNT] = {
    /* display */ {57.0f, 64.0f, -0.2f, 400},
                  {45.0f, 52.0f, 0.0f, 400},
                  {36.0f, 44.0f, 0.0f, 400},
    /* headline */ {32.0f, 40.0f, 0.0f, 400},
                   {28.0f, 36.0f, 0.0f, 400},
                   {24.0f, 32.0f, 0.0f, 400},
    /* title */    {22.0f, 28.0f, 0.0f, 400},
                   {16.0f, 24.0f, 0.2f, 500},
                   {14.0f, 20.0f, 0.1f, 500},
    /* body */     {16.0f, 24.0f, 0.5f, 400},
                   {14.0f, 20.0f, 0.2f, 400},
                   {12.0f, 16.0f, 0.4f, 400},
    /* label */    {14.0f, 20.0f, 0.1f, 500},
                   {12.0f, 16.0f, 0.5f, 500},
                   {11.0f, 16.0f, 0.5f, 500},
};

static const TypeTok kEmphasized[TS_COUNT] = {
    /* display */ {57.0f, 64.0f, 0.0f, 500},
                  {45.0f, 52.0f, 0.0f, 500},
                  {36.0f, 44.0f, 0.0f, 500},
    /* headline */ {32.0f, 40.0f, 0.0f, 500},
                   {28.0f, 36.0f, 0.0f, 500},
                   {24.0f, 32.0f, 0.0f, 500},
    /* title */    {22.0f, 28.0f, 0.0f, 500},
                   {16.0f, 24.0f, 0.15f, 700},
                   {14.0f, 20.0f, 0.1f, 700},
    /* body */     {16.0f, 24.0f, 0.15f, 500},
                   {14.0f, 20.0f, 0.25f, 500},
                   {12.0f, 16.0f, 0.4f, 500},
    /* label */    {14.0f, 20.0f, 0.1f, 700},
                   {12.0f, 16.0f, 0.5f, 700},
                   {11.0f, 16.0f, 0.5f, 700},
};

static TextStyle kCache[TS_COUNT][2];
static bool kCacheReady = false;

const TextStyle *type_style(TypeStyle id, bool emphasized)
{
    if (id < 0 || id >= TS_COUNT) {
        id = TS_BODY_MEDIUM;
    }
    if (!kCacheReady) {
        int i;
        for (i = 0; i < TS_COUNT; ++i) {
            const TypeTok *b = &kBaseline[i];
            const TypeTok *e = &kEmphasized[i];
            kCache[i][0].size = b->size;
            kCache[i][0].line = b->line;
            kCache[i][0].tracking = b->tracking;
            kCache[i][0].weight = b->weight;
            kCache[i][1].size = e->size;
            kCache[i][1].line = e->line;
            kCache[i][1].tracking = e->tracking;
            kCache[i][1].weight = e->weight;
            /* Brand face for display/headline/title-large, Plain for the rest. */
            kCache[i][0].face = (i <= TS_TITLE_LARGE) ? MC_FACE_BRAND : MC_FACE_PLAIN;
            kCache[i][1].face = kCache[i][0].face;
        }
        kCacheReady = true;
    }
    return &kCache[id][emphasized ? 1 : 0];
}

/* ---------------------------------------------------------------------------
 * Springs. Semi-implicit Euler with fixed-size substeps so a 12ms or a 40ms
 * frame both integrate the same way (M3 springs are defined in physics, not ms).
 * ------------------------------------------------------------------------- */
Spring spring_make(float value, float k, float zeta)
{
    Spring s;
    s.value = value;
    s.target = value;
    s.vel = 0.0f;
    s.k = k;
    s.zeta = zeta;
    return s;
}

void spring_set(Spring *s, float target)
{
    s->target = target;
}

void spring_jump(Spring *s, float value)
{
    s->value = value;
    s->target = value;
    s->vel = 0.0f;
}

float spring_step(Spring *s, float dt)
{
    const float h = 1.0f / 240.0f;
    float remaining;
    float c;

    if (s->k <= 0.0f) {
        s->value = s->target;
        s->vel = 0.0f;
        return s->value;
    }
    c = 2.0f * s->zeta * sqrtf(s->k);
    remaining = mc_clamp(dt, 0.0f, 0.1f);
    while (remaining > 0.0f) {
        float step = remaining > h ? h : remaining;
        float acc = -s->k * (s->value - s->target) - c * s->vel;
        s->vel += acc * step;
        s->value += s->vel * step;
        remaining -= step;
    }
    /* Snap when it is visually done, so idle frames stop nudging pixels. */
    if (fabsf(s->value - s->target) < 0.0005f && fabsf(s->vel) < 0.005f) {
        s->value = s->target;
        s->vel = 0.0f;
    }
    return s->value;
}
