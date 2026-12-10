#include "svgicon.h"

#include "gl_loader.h"
#include "log.h"
#include "svgpath.h"
#include "texture.h"

#include <GL/gl.h>
#include <stdlib.h>
#include <string.h>

/* 96px per icon keeps the 18-20dp HUD sizes smooth with GL_LINEAR. */
#define ICON_PIXELS 96

static unsigned int g_icons_tex;
static int g_ready;

bool icons_init(void)
{
    unsigned char *pixels;
    size_t layer_bytes = (size_t)ICON_PIXELS * ICON_PIXELS * 4;
    int i;

    if (g_ready) {
        return true;
    }
    /* Headless self-tests call game_init without a GL context; do not touch GL. */
    if (wglGetCurrentContext() == NULL) {
        return false;
    }
    pixels = (unsigned char *)calloc(layer_bytes * ICON_COUNT, 1);
    if (pixels == NULL) {
        return false;
    }
    for (i = 0; i < ICON_COUNT; ++i) {
        const char *d = svgicon_path(i);
        if (d == NULL || !svg_fill_path(d, ICON_PIXELS, pixels + layer_bytes * (size_t)i)) {
            mc_logf("icons: layer %d failed to rasterise", i);
            free(pixels);
            return false;
        }
    }
    glGenTextures(1, (GLuint *)&g_icons_tex);
    if (g_icons_tex == 0) {
        free(pixels);
        return false;
    }
    glBindTexture(GL_TEXTURE_2D_ARRAY, (GLuint)g_icons_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, ICON_PIXELS, ICON_PIXELS, ICON_COUNT, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    free(pixels);
    g_ready = 1;
    mc_logf("icons: 2 SVG layers (%dpx) uploaded", ICON_PIXELS);
    return true;
}

void icons_shutdown(void)
{
    if (g_icons_tex != 0) {
        GLuint tex = (GLuint)g_icons_tex;
        glDeleteTextures(1, &tex);
        g_icons_tex = 0;
    }
    g_ready = 0;
}

void icon_draw(int icon, Rect r, Color tint)
{
    unsigned int keep;
    if (!g_ready || g_icons_tex == 0 || icon < 0 || icon >= ICON_COUNT || r.w <= 0.0f ||
        r.h <= 0.0f) {
        return;
    }
    keep = ui_texture_array();
    ui_set_texture_array(g_icons_tex);
    ui_tex(r, corners_all(0.0f), (float)icon, tint);
    ui_set_texture_array(keep != 0 ? keep : tex_block_array());
}
