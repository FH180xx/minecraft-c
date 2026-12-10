/*
 * text.h - glyph atlas text rendering.
 *
 * No font files are bundled: glyphs are rasterised once through GDI into an
 * R8 atlas and drawn as textured quads, so the UI keeps real Chinese support
 * (Microsoft YaHei UI) and real weights without any third-party dependency.
 */
#ifndef MC_TEXT_H
#define MC_TEXT_H

#include <stdbool.h>

#include "gl_loader.h"
#include "m3.h"

/* Extra face slot: CJK codepoints are routed here whatever face was asked for. */
enum { MC_FACE_CJK = 2 };

typedef void (*TextGlyphSink)(void *ud, float x, float y, float w, float h, float u0,
                              float v0, float u1, float v1, Color color);

typedef struct {
    float ascent;
    float descent;
    float cell_h;
} TextMetrics;

bool text_init(void);
void text_shutdown(void);
GLuint text_atlas_tex(void);

const TextMetrics *text_metrics(float px, int weight, int face);

/* Draws one line (stops at '\n'), returns the advance width in pixels. */
float text_run(float x, float baseline, const char *utf8, float px, int weight, int face,
               float tracking_px, Color color, TextGlyphSink sink, void *ud);

/* Width without rasterising anything (only advances are needed). */
float text_measure(const char *utf8, float px, int weight, int face, float tracking_px);

#endif /* MC_TEXT_H */
