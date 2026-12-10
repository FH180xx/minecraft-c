#include "ui.h"

#include "gl_loader.h"
#include "log.h"
#include "text.h"

#include <math.h>
#include <string.h>

#define MAX_RECTS 4096
#define MAX_GLYPHS 8192
#define CLIP_MAX 16

typedef struct {
    float cx, cy, hw, hh;
    float rtl, rtr, rbr, rbl;
    float r, g, b, a;
    float r2, g2, b2, a2;
    float rot, mode, stroke, blur;
    float u0, v0, u1, v1;
    float layer;
} RectInst;

typedef struct {
    float x, y, w, h;
    float u0, v0, u1, v1;
    float r, g, b, a;
} GlyphInst;

enum {
    MODE_SOLID = 0,
    MODE_STROKE = 1,
    MODE_SHADOW = 2,
    MODE_SOFT = 3,
    MODE_TEXTURED = 4
};

typedef struct {
    int w_px, h_px;
    float scale;
    float w_dp, h_dp;

    RectInst rects[MAX_RECTS];
    int nrects;
    GlyphInst glyphs[MAX_GLYPHS];
    int nglyphs;
    int kind; /* 0 none, 1 rects, 2 glyphs */

    GLuint prog_rect, prog_text;
    GLuint quad_vbo, rect_vbo, text_vbo;
    GLuint rect_vao, text_vao;
    GLuint tex_array;
    GLint u_rect_view, u_text_view, u_text_atlas, u_rect_atlas;
    GLint u_rect_clip_on, u_rect_clip, u_rect_clip_r;
    GLint u_text_clip_on, u_text_clip, u_text_clip_r;

    Rect clip[CLIP_MAX];
    int nclip;
    struct {
        bool on;
        float cx, cy, hw, hh, r;
    } rclip;
} UiState;

static UiState U;

/* ------------------------------------------------------------------ shaders */

static const char *kRectVS =
    "#version 330 core\n"
    "layout(location=0) in vec2 a_pos;\n"
    "layout(location=1) in vec2 i_center;\n"
    "layout(location=2) in vec2 i_half;\n"
    "layout(location=3) in vec4 i_radii;\n"
    "layout(location=4) in vec4 i_color;\n"
    "layout(location=5) in vec4 i_color2;\n"
    "layout(location=6) in vec4 i_params;\n"
    "layout(location=7) in vec4 i_uv;\n"
    "layout(location=8) in float i_layer;\n"
    "uniform vec2 u_view;\n"
    "out vec2 v_local;\n"
    "out vec2 v_half;\n"
    "out vec4 v_radii;\n"
    "out vec4 v_color;\n"
    "out vec4 v_color2;\n"
    "out vec4 v_params;\n"
    "out vec4 v_uv;\n"
    "out float v_layer;\n"
    "out vec2 v_world;\n"
    "void main() {\n"
    "  float mode = i_params.y;\n"
    "  float expand = 1.5;\n"
    "  if (mode > 1.5 && mode < 2.5) expand = max(i_params.w, 1.0);\n"
    "  if (mode > 2.5) expand = max(i_params.w, 1.0) + 1.5;\n"
    "  vec2 lp = a_pos * (i_half + vec2(expand));\n"
    "  float s = sin(i_params.x);\n"
    "  float c = cos(i_params.x);\n"
    "  vec2 rp = vec2(lp.x * c - lp.y * s, lp.x * s + lp.y * c);\n"
    "  vec2 world = i_center + rp;\n"
    "  vec2 ndc = vec2(world.x / u_view.x * 2.0 - 1.0, 1.0 - world.y / u_view.y * 2.0);\n"
    "  gl_Position = vec4(ndc, 0.0, 1.0);\n"
    "  v_world = world;\n"
    "  v_local = lp; v_half = i_half; v_radii = i_radii;\n"
    "  v_color = i_color; v_color2 = i_color2; v_params = i_params;\n"
    "  v_uv = i_uv; v_layer = i_layer;\n"
    "}\n";

static const char *kRectFS =
    "#version 330 core\n"
    "in vec2 v_local;\n"
    "in vec2 v_half;\n"
    "in vec4 v_radii;\n"
    "in vec4 v_color;\n"
    "in vec4 v_color2;\n"
    "in vec4 v_params;\n"
    "in vec4 v_uv;\n"
    "in float v_layer;\n"
    "in vec2 v_world;\n"
    "uniform sampler2DArray u_atlas;\n"
    "uniform int u_clip_on;\n"
    "uniform vec4 u_clip;\n"
    "uniform float u_clip_r;\n"
    "out vec4 fragColor;\n"
    "void main() {\n"
    "  float r = (v_local.y > 0.0) ? ((v_local.x > 0.0) ? v_radii.z : v_radii.w)\n"
    "                              : ((v_local.x > 0.0) ? v_radii.y : v_radii.x);\n"
    "  r = clamp(r, 0.0, min(v_half.x, v_half.y));\n"
    "  vec2 q = abs(v_local) - v_half + vec2(r);\n"
    "  float d = min(max(q.x, q.y), 0.0) + length(max(q, vec2(0.0))) - r;\n"
    "  float aa = max(fwidth(d), 0.0001);\n"
    "  float t = clamp(v_local.y / max(v_half.y, 0.001) * 0.5 + 0.5, 0.0, 1.0);\n"
    "  vec3 rgb = mix(v_color.rgb, v_color2.rgb, t);\n"
    "  int mode = int(v_params.y + 0.5);\n"
    "  float alpha = 0.0;\n"
    "  if (mode == 0) {\n"
    "    alpha = 1.0 - smoothstep(-aa, aa, d);\n"
    "  } else if (mode == 1) {\n"
    "    float w = max(v_params.z, 1.0);\n"
    "    float ring = abs(d + w * 0.5) - w * 0.5;\n"
    "    alpha = 1.0 - smoothstep(-aa, aa, ring);\n"
    "  } else if (mode == 2) {\n"
    "    float blur = max(v_params.w, 0.001);\n"
    "    float k = 1.0 - smoothstep(0.0, blur, d);\n"
    "    alpha = k * k;\n"
    "  } else if (mode == 4) {\n"
    "    vec2 uv = mix(v_uv.xy, v_uv.zw, clamp(v_local / max(v_half, vec2(0.001)) * 0.5 + 0.5, 0.0, 1.0));\n"
    "    vec4 tx = texture(u_atlas, vec3(uv, v_layer));\n"
    "    rgb = tx.rgb * v_color.rgb;\n"
    "    alpha = (1.0 - smoothstep(-aa, aa, d)) * tx.a;\n"
    "  } else {\n"
    "    float blur = max(v_params.w, 0.001);\n"
    "    alpha = 1.0 - smoothstep(-blur, blur, d);\n"
    "  }\n"
    "  if (u_clip_on == 1) {\n"
    "    float cr = clamp(u_clip_r, 0.0, min(u_clip.z, u_clip.w));\n"
    "    vec2 cq = abs(v_world - u_clip.xy) - u_clip.zw + vec2(cr);\n"
    "    float cd = min(max(cq.x, cq.y), 0.0) + length(max(cq, vec2(0.0))) - cr;\n"
    "    alpha *= 1.0 - smoothstep(-0.8, 0.8, cd);\n"
    "  }\n"
    "  if (alpha <= 0.0005) discard;\n"
    "  fragColor = vec4(rgb, v_color.a * alpha);\n"
    "}\n";

static const char *kTextVS =
    "#version 330 core\n"
    "layout(location=0) in vec2 a_pos;\n"
    "layout(location=1) in vec2 i_pos;\n"
    "layout(location=2) in vec2 i_size;\n"
    "layout(location=3) in vec4 i_uv;\n"
    "layout(location=4) in vec4 i_color;\n"
    "uniform vec2 u_view;\n"
    "out vec2 v_uv;\n"
    "out vec4 v_color;\n"
    "out vec2 v_world;\n"
    "void main() {\n"
    "  vec2 lp = a_pos * 0.5 + 0.5;\n"
    "  vec2 world = i_pos + lp * i_size;\n"
    "  v_uv = mix(i_uv.xy, i_uv.zw, lp);\n"
    "  vec2 ndc = vec2(world.x / u_view.x * 2.0 - 1.0, 1.0 - world.y / u_view.y * 2.0);\n"
    "  gl_Position = vec4(ndc, 0.0, 1.0);\n"
    "  v_world = world;\n"
    "  v_color = i_color;\n"
    "}\n";

static const char *kTextFS =
    "#version 330 core\n"
    "in vec2 v_uv;\n"
    "in vec4 v_color;\n"
    "in vec2 v_world;\n"
    "uniform sampler2D u_atlas;\n"
    "uniform int u_clip_on;\n"
    "uniform vec4 u_clip;\n"
    "uniform float u_clip_r;\n"
    "out vec4 fragColor;\n"
    "void main() {\n"
    "  float a = texture(u_atlas, v_uv).r;\n"
    "  float alpha = v_color.a * a;\n"
    "  if (u_clip_on == 1) {\n"
    "    float cr = clamp(u_clip_r, 0.0, min(u_clip.z, u_clip.w));\n"
    "    vec2 cq = abs(v_world - u_clip.xy) - u_clip.zw + vec2(cr);\n"
    "    float cd = min(max(cq.x, cq.y), 0.0) + length(max(cq, vec2(0.0))) - cr;\n"
    "    alpha *= 1.0 - smoothstep(-0.8, 0.8, cd);\n"
    "  }\n"
    "  if (alpha <= 0.003) discard;\n"
    "  fragColor = vec4(v_color.rgb, alpha);\n"
    "}\n";

static GLuint compile_shader(GLenum type, const char *src)
{
    GLuint sh = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        GLsizei n = 0;
        glGetShaderInfoLog(sh, (GLsizei)sizeof(log), &n, log);
        log[n < (GLsizei)sizeof(log) ? n : (GLsizei)sizeof(log) - 1] = 0;
        mc_logf("shader compile failed (%s): %s", type == GL_VERTEX_SHADER ? "vs" : "fs", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static GLuint build_program(const char *vs_src, const char *fs_src)
{
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
    GLuint p;
    GLint ok = 0;
    if (vs == 0 || fs == 0) {
        return 0;
    }
    p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) {
        char log[2048];
        GLsizei n = 0;
        glGetProgramInfoLog(p, (GLsizei)sizeof(log), &n, log);
        log[n < (GLsizei)sizeof(log) ? n : (GLsizei)sizeof(log) - 1] = 0;
        mc_logf("program link failed: %s", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

/* --------------------------------------------------------------- init / draw */

/* Blend and depth state are set per batch: the 3D pass in front of the HUD
 * leaves GL_BLEND disabled, which would silently turn every translucent UI
 * colour opaque (scrims, state layers, disabled buttons). */
static void prepare_2d(void)
{
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

static void flush_rects(void)
{
    if (U.nrects <= 0) {
        return;
    }
    prepare_2d();
    glUseProgram(U.prog_rect);
    glUniform2f(U.u_rect_view, (float)U.w_px, (float)U.h_px);
    glUniform1i(U.u_rect_clip_on, U.rclip.on ? 1 : 0);
    glUniform4f(U.u_rect_clip, U.rclip.cx, U.rclip.cy, U.rclip.hw, U.rclip.hh);
    glUniform1f(U.u_rect_clip_r, U.rclip.r);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, U.tex_array);
    glUniform1i(U.u_rect_atlas, 0);
    glBindVertexArray(U.rect_vao);
    glBindBuffer(GL_ARRAY_BUFFER, U.rect_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof(RectInst) * (size_t)U.nrects), U.rects,
                 GL_DYNAMIC_DRAW);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, U.nrects);
    U.nrects = 0;
}

static void flush_glyphs(void)
{
    if (U.nglyphs <= 0) {
        return;
    }
    prepare_2d();
    glUseProgram(U.prog_text);
    glUniform2f(U.u_text_view, (float)U.w_px, (float)U.h_px);
    glUniform1i(U.u_text_clip_on, U.rclip.on ? 1 : 0);
    glUniform4f(U.u_text_clip, U.rclip.cx, U.rclip.cy, U.rclip.hw, U.rclip.hh);
    glUniform1f(U.u_text_clip_r, U.rclip.r);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, text_atlas_tex());
    glUniform1i(U.u_text_atlas, 0);
    glBindVertexArray(U.text_vao);
    glBindBuffer(GL_ARRAY_BUFFER, U.text_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof(GlyphInst) * (size_t)U.nglyphs), U.glyphs,
                 GL_DYNAMIC_DRAW);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, U.nglyphs);
    U.nglyphs = 0;
}

void ui_flush(void)
{
    flush_rects();
    flush_glyphs();
    U.kind = 0;
}

static void want(int kind)
{
    if (U.kind == kind) {
        return;
    }
    ui_flush();
    U.kind = kind;
}

static void push_rect(float cx, float cy, float hw, float hh, Corners c, Color top,
                      Color bottom, float rot, int mode, float stroke, float blur)
{
    RectInst *r;
    want(1);
    if (U.nrects >= MAX_RECTS) {
        flush_rects();
    }
    r = &U.rects[U.nrects++];
    r->cx = cx;
    r->cy = cy;
    r->hw = hw;
    r->hh = hh;
    r->rtl = c.tl;
    r->rtr = c.tr;
    r->rbr = c.br;
    r->rbl = c.bl;
    r->r = top.r;
    r->g = top.g;
    r->b = top.b;
    r->a = top.a;
    r->r2 = bottom.r;
    r->g2 = bottom.g;
    r->b2 = bottom.b;
    r->a2 = bottom.a;
    r->rot = rot;
    r->mode = (float)mode;
    r->stroke = stroke;
    r->blur = blur;
    r->u0 = 0.0f;
    r->v0 = 0.0f;
    r->u1 = 1.0f;
    r->v1 = 1.0f;
    r->layer = 0.0f;
}

static void glyph_sink(void *ud, float x, float y, float w, float h, float u0, float v0, float u1,
                       float v1, Color color)
{
    GlyphInst *g;
    (void)ud;
    want(2);
    if (U.nglyphs >= MAX_GLYPHS) {
        flush_glyphs();
    }
    g = &U.glyphs[U.nglyphs++];
    g->x = floorf(x + 0.5f);
    g->y = floorf(y + 0.5f);
    g->w = w;
    g->h = h;
    g->u0 = u0;
    g->v0 = v0;
    g->u1 = u1;
    g->v1 = v1;
    g->r = color.r;
    g->g = color.g;
    g->b = color.b;
    g->a = color.a;
}

bool ui_init(void)
{
    static const float quad[8] = {-1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f};
    memset(&U, 0, sizeof(U));
    U.scale = 1.0f;

    U.prog_rect = build_program(kRectVS, kRectFS);
    U.prog_text = build_program(kTextVS, kTextFS);
    if (U.prog_rect == 0 || U.prog_text == 0) {
        return false;
    }
    U.u_rect_view = glGetUniformLocation(U.prog_rect, "u_view");
    U.u_rect_atlas = glGetUniformLocation(U.prog_rect, "u_atlas");
    U.u_rect_clip_on = glGetUniformLocation(U.prog_rect, "u_clip_on");
    U.u_rect_clip = glGetUniformLocation(U.prog_rect, "u_clip");
    U.u_rect_clip_r = glGetUniformLocation(U.prog_rect, "u_clip_r");
    U.u_text_view = glGetUniformLocation(U.prog_text, "u_view");
    U.u_text_atlas = glGetUniformLocation(U.prog_text, "u_atlas");
    U.u_text_clip_on = glGetUniformLocation(U.prog_text, "u_clip_on");
    U.u_text_clip = glGetUniformLocation(U.prog_text, "u_clip");
    U.u_text_clip_r = glGetUniformLocation(U.prog_text, "u_clip_r");

    glGenBuffers(1, &U.quad_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, U.quad_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);

    /* rect instances */
    glGenBuffers(1, &U.rect_vbo);
    glGenVertexArrays(1, &U.rect_vao);
    glBindVertexArray(U.rect_vao);
    glBindBuffer(GL_ARRAY_BUFFER, U.quad_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (const void *)0);
    glBindBuffer(GL_ARRAY_BUFFER, U.rect_vbo);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(RectInst), (const void *)0);
    glVertexAttribDivisor(1, 1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(RectInst), (const void *)8);
    glVertexAttribDivisor(2, 1);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(RectInst), (const void *)16);
    glVertexAttribDivisor(3, 1);
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, sizeof(RectInst), (const void *)32);
    glVertexAttribDivisor(4, 1);
    glEnableVertexAttribArray(5);
    glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, sizeof(RectInst), (const void *)48);
    glVertexAttribDivisor(5, 1);
    glEnableVertexAttribArray(6);
    glVertexAttribPointer(6, 4, GL_FLOAT, GL_FALSE, sizeof(RectInst), (const void *)64);
    glVertexAttribDivisor(6, 1);
    glEnableVertexAttribArray(7);
    glVertexAttribPointer(7, 4, GL_FLOAT, GL_FALSE, sizeof(RectInst), (const void *)80);
    glVertexAttribDivisor(7, 1);
    glEnableVertexAttribArray(8);
    glVertexAttribPointer(8, 1, GL_FLOAT, GL_FALSE, sizeof(RectInst), (const void *)96);
    glVertexAttribDivisor(8, 1);

    /* glyph instances */
    glGenBuffers(1, &U.text_vbo);
    glGenVertexArrays(1, &U.text_vao);
    glBindVertexArray(U.text_vao);
    glBindBuffer(GL_ARRAY_BUFFER, U.quad_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (const void *)0);
    glBindBuffer(GL_ARRAY_BUFFER, U.text_vbo);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(GlyphInst), (const void *)0);
    glVertexAttribDivisor(1, 1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(GlyphInst), (const void *)8);
    glVertexAttribDivisor(2, 1);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(GlyphInst), (const void *)16);
    glVertexAttribDivisor(3, 1);
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, sizeof(GlyphInst), (const void *)32);
    glVertexAttribDivisor(4, 1);

    glBindVertexArray(0);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    return true;
}

void ui_shutdown(void)
{
    if (U.rect_vbo) {
        glDeleteBuffers(1, &U.rect_vbo);
    }
    if (U.text_vbo) {
        glDeleteBuffers(1, &U.text_vbo);
    }
    if (U.quad_vbo) {
        glDeleteBuffers(1, &U.quad_vbo);
    }
    if (U.rect_vao) {
        glDeleteVertexArrays(1, &U.rect_vao);
    }
    if (U.text_vao) {
        glDeleteVertexArrays(1, &U.text_vao);
    }
    if (U.prog_rect) {
        glDeleteProgram(U.prog_rect);
    }
    if (U.prog_text) {
        glDeleteProgram(U.prog_text);
    }
    memset(&U, 0, sizeof(U));
}

void ui_begin(int w_px, int h_px, float scale)
{
    if (w_px < 1) {
        w_px = 1;
    }
    if (h_px < 1) {
        h_px = 1;
    }
    if (scale < 0.5f) {
        scale = 0.5f;
    }
    U.w_px = w_px;
    U.h_px = h_px;
    U.scale = scale;
    U.w_dp = (float)w_px / scale;
    U.h_dp = (float)h_px / scale;
    U.nrects = 0;
    U.nglyphs = 0;
    U.kind = 0;
    U.nclip = 0;
    U.rclip.on = false;
    glViewport(0, 0, w_px, h_px);
    glDisable(GL_SCISSOR_TEST);
}

void ui_end(void)
{
    /* The 3D pass turns blending/depth off for its own draws, so the 2D flush
     * must restore the state it needs instead of trusting ui_init. */
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    ui_flush();
    glDisable(GL_SCISSOR_TEST);
    U.nclip = 0;
}

float ui_scale(void)
{
    return U.scale;
}

float ui_w(void)
{
    return U.w_dp;
}

float ui_h(void)
{
    return U.h_dp;
}

float ui_to_px(float dp)
{
    return dp * U.scale;
}

float ui_to_dp(float px)
{
    return px / U.scale;
}

void ui_clip_push(Rect r)
{
    Rect cur;
    int x, y, w, h;
    if (U.nclip >= CLIP_MAX) {
        return;
    }
    cur = r;
    if (U.nclip > 0) {
        Rect p = U.clip[U.nclip - 1];
        float x0 = fmaxf(cur.x, p.x);
        float y0 = fmaxf(cur.y, p.y);
        float x1 = fminf(cur.x + cur.w, p.x + p.w);
        float y1 = fminf(cur.y + cur.h, p.y + p.h);
        cur = rect(x0, y0, fmaxf(0.0f, x1 - x0), fmaxf(0.0f, y1 - y0));
    }
    U.clip[U.nclip++] = cur;
    ui_flush();
    x = (int)floorf(cur.x * U.scale);
    y = (int)floorf(cur.y * U.scale);
    w = (int)ceilf(cur.w * U.scale);
    h = (int)ceilf(cur.h * U.scale);
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, U.h_px - (y + h), w, h);
}

void ui_clip_pop(void)
{
    if (U.nclip <= 0) {
        return;
    }
    --U.nclip;
    ui_flush();
    if (U.nclip == 0) {
        glDisable(GL_SCISSOR_TEST);
    } else {
        Rect cur = U.clip[U.nclip - 1];
        int x = (int)floorf(cur.x * U.scale);
        int y = (int)floorf(cur.y * U.scale);
        int w = (int)ceilf(cur.w * U.scale);
        int h = (int)ceilf(cur.h * U.scale);
        glScissor(x, U.h_px - (y + h), w, h);
    }
}

/* ------------------------------------------------------------------- shapes */

void ui_clip_round_push(Rect r, float radius)
{
    ui_flush();
    U.rclip.on = true;
    U.rclip.cx = rect_cx(r) * U.scale;
    U.rclip.cy = rect_cy(r) * U.scale;
    U.rclip.hw = r.w * 0.5f * U.scale;
    U.rclip.hh = r.h * 0.5f * U.scale;
    U.rclip.r = radius * U.scale;
}

void ui_clip_round_pop(void)
{
    ui_flush();
    U.rclip.on = false;
}

void ui_fill(Rect r, Corners c, Color col)
{
    Corners cs;
    if (r.w <= 0.0f || r.h <= 0.0f || col.a <= 0.0f) {
        return;
    }
    cs.tl = c.tl * U.scale;
    cs.tr = c.tr * U.scale;
    cs.br = c.br * U.scale;
    cs.bl = c.bl * U.scale;
    push_rect(rect_cx(r) * U.scale, rect_cy(r) * U.scale, r.w * 0.5f * U.scale,
              r.h * 0.5f * U.scale, cs, col, col, 0.0f, MODE_SOLID, 0.0f, 0.0f);
}

void ui_fill_grad(Rect r, Corners c, Color top, Color bottom)
{
    Corners cs;
    if (r.w <= 0.0f || r.h <= 0.0f) {
        return;
    }
    cs.tl = c.tl * U.scale;
    cs.tr = c.tr * U.scale;
    cs.br = c.br * U.scale;
    cs.bl = c.bl * U.scale;
    push_rect(rect_cx(r) * U.scale, rect_cy(r) * U.scale, r.w * 0.5f * U.scale,
              r.h * 0.5f * U.scale, cs, top, bottom, 0.0f, MODE_SOLID, 0.0f, 0.0f);
}

void ui_fill_rot(Rect r, Corners c, float radians, Color col)
{
    Corners cs;
    if (r.w <= 0.0f || r.h <= 0.0f || col.a <= 0.0f) {
        return;
    }
    cs.tl = c.tl * U.scale;
    cs.tr = c.tr * U.scale;
    cs.br = c.br * U.scale;
    cs.bl = c.bl * U.scale;
    push_rect(rect_cx(r) * U.scale, rect_cy(r) * U.scale, r.w * 0.5f * U.scale,
              r.h * 0.5f * U.scale, cs, col, col, radians, MODE_SOLID, 0.0f, 0.0f);
}

void ui_stroke(Rect r, Corners c, float width, Color col)
{
    Corners cs;
    if (r.w <= 0.0f || r.h <= 0.0f || col.a <= 0.0f) {
        return;
    }
    cs.tl = c.tl * U.scale;
    cs.tr = c.tr * U.scale;
    cs.br = c.br * U.scale;
    cs.bl = c.bl * U.scale;
    push_rect(rect_cx(r) * U.scale, rect_cy(r) * U.scale, r.w * 0.5f * U.scale,
              r.h * 0.5f * U.scale, cs, col, col, 0.0f, MODE_STROKE,
              fmaxf(1.0f, width * U.scale), 0.0f);
}

void ui_soft(Rect r, Corners c, float blur, Color col)
{
    Corners cs;
    if (r.w <= 0.0f || r.h <= 0.0f || col.a <= 0.0f) {
        return;
    }
    cs.tl = c.tl * U.scale;
    cs.tr = c.tr * U.scale;
    cs.br = c.br * U.scale;
    cs.bl = c.bl * U.scale;
    push_rect(rect_cx(r) * U.scale, rect_cy(r) * U.scale, r.w * 0.5f * U.scale,
              r.h * 0.5f * U.scale, cs, col, col, 0.0f, MODE_SOFT, 0.0f,
              fmaxf(1.0f, blur * U.scale));
}

void ui_shadow(Rect r, Corners c, float blur, Color col)
{
    Corners cs;
    if (r.w <= 0.0f || r.h <= 0.0f || col.a <= 0.0f) {
        return;
    }
    cs.tl = c.tl * U.scale;
    cs.tr = c.tr * U.scale;
    cs.br = c.br * U.scale;
    cs.bl = c.bl * U.scale;
    push_rect(rect_cx(r) * U.scale, rect_cy(r) * U.scale, r.w * 0.5f * U.scale,
              r.h * 0.5f * U.scale, cs, col, col, 0.0f, MODE_SHADOW, 0.0f,
              fmaxf(1.0f, blur * U.scale));
}

void ui_set_texture_array(unsigned int tex)
{
    if (U.tex_array != (GLuint)tex) {
        ui_flush(); /* quads already batched must keep sampling the old array */
        U.tex_array = (GLuint)tex;
    }
}

unsigned int ui_texture_array(void)
{
    return (unsigned int)U.tex_array;
}

void ui_tex(Rect r, Corners c, float layer, Color tint)
{
    Corners cs;
    if (r.w <= 0.0f || r.h <= 0.0f || tint.a <= 0.0f) {
        return;
    }
    cs.tl = c.tl * U.scale;
    cs.tr = c.tr * U.scale;
    cs.br = c.br * U.scale;
    cs.bl = c.bl * U.scale;
    push_rect(rect_cx(r) * U.scale, rect_cy(r) * U.scale, r.w * 0.5f * U.scale,
              r.h * 0.5f * U.scale, cs, tint, tint, 0.0f, MODE_TEXTURED, 0.0f, 0.0f);
    if (U.nrects > 0) {
        RectInst *inst = &U.rects[U.nrects - 1];
        inst->u0 = 0.0f;
        inst->v0 = 0.0f;
        inst->u1 = 1.0f;
        inst->v1 = 1.0f;
        inst->layer = layer;
    }
}

/* --------------------------------------------------------------------- text */

static void text_line_px(float x_px, float y_top_px, const char *s, const TextStyle *st,
                         Color col)
{
    float px = st->size * U.scale;
    float line_px = st->line * U.scale;
    const TextMetrics *m = text_metrics(px, st->weight, st->face);
    float baseline = y_top_px + (line_px + m->ascent - m->descent) * 0.5f;

    if (s == NULL || *s == 0) {
        return;
    }
    text_run(x_px, baseline, s, px, st->weight, st->face, st->tracking * U.scale, col, glyph_sink,
             NULL);
}

void ui_text(float x, float y_top, const char *s, const TextStyle *st, Color col)
{
    const char *p = s;
    float y = y_top;
    if (st == NULL || s == NULL || col.a <= 0.0f) {
        return;
    }
    while (1) {
        const char *nl = strchr(p, '\n');
        char buf[1024];
        if (nl == NULL) {
            text_line_px(x * U.scale, y * U.scale, p, st, col);
            break;
        }
        {
            size_t n = (size_t)(nl - p);
            if (n >= sizeof(buf)) {
                n = sizeof(buf) - 1;
            }
            memcpy(buf, p, n);
            buf[n] = 0;
            text_line_px(x * U.scale, y * U.scale, buf, st, col);
        }
        y += st->line;
        p = nl + 1;
    }
}

void ui_text_center(float cx, float y_top, const char *s, const TextStyle *st, Color col)
{
    float w;
    if (s == NULL) {
        return;
    }
    w = ui_text_width(s, st);
    ui_text(cx - w * 0.5f, y_top, s, st, col);
}

void ui_text_right(float x_right, float y_top, const char *s, const TextStyle *st, Color col)
{
    float w;
    if (s == NULL) {
        return;
    }
    w = ui_text_width(s, st);
    ui_text(x_right - w, y_top, s, st, col);
}

void ui_text_in(Rect box, float x_offset, const char *s, const TextStyle *st, Color col)
{
    float y_top = rect_cy(box) - st->line * 0.5f;
    ui_text(box.x + x_offset, y_top, s, st, col);
}

void ui_text_center_in(Rect box, const char *s, const TextStyle *st, Color col)
{
    float y_top = rect_cy(box) - st->line * 0.5f;
    ui_text_center(rect_cx(box), y_top, s, st, col);
}

float ui_text_width(const char *s, const TextStyle *st)
{
    if (s == NULL || st == NULL) {
        return 0.0f;
    }
    return text_measure(s, st->size * U.scale, st->weight, st->face, st->tracking * U.scale) /
           U.scale;
}

float ui_line_height(const TextStyle *st)
{
    return st != NULL ? st->line : 0.0f;
}

/* Width of the first `bytes` bytes of a UTF-8 string, in dp. */
static float measure_prefix(const char *s, size_t bytes, const TextStyle *st)
{
    char buf[1024];
    if (bytes >= sizeof(buf)) {
        bytes = sizeof(buf) - 1;
    }
    memcpy(buf, s, bytes);
    buf[bytes] = 0;
    return ui_text_width(buf, st);
}

void ui_text_ellipsis(float x, float y_top, float max_w, const char *s, const TextStyle *st,
                      Color col)
{
    size_t i = 0;
    size_t last_ok = 0;
    float ell_w;

    if (s == NULL || st == NULL) {
        return;
    }
    if (ui_text_width(s, st) <= max_w) {
        ui_text(x, y_top, s, st, col);
        return;
    }
    ell_w = ui_text_width("…", st);
    while (s[i] != 0) {
        size_t adv = 1;
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xE0) == 0xC0) {
            adv = 2;
        } else if ((c & 0xF0) == 0xE0) {
            adv = 3;
        } else if ((c & 0xF8) == 0xF0) {
            adv = 4;
        }
        if (measure_prefix(s, i + adv, st) + ell_w > max_w) {
            break;
        }
        i += adv;
        last_ok = i;
    }
    {
        char buf[1024];
        size_t n = last_ok < sizeof(buf) - 4 ? last_ok : sizeof(buf) - 4;
        memcpy(buf, s, n);
        memcpy(buf + n, "…", 4); /* UTF-8 ellipsis */
        ui_text(x, y_top, buf, st, col);
    }
}

/* -------------------------------------------------------------------------
 * Wrapping: greedy, breaks at spaces for latin runs and anywhere for CJK, but
 * refuses to leave a tiny fragment (e.g. a lone "OBS") on its own line.
 * One core shared by the drawing and the measuring entry points so the layout
 * always agrees with what is painted.
 * ---------------------------------------------------------------------- */
static size_t utf8_adv(unsigned char c)
{
    if ((c & 0xE0) == 0xC0) {
        return 2;
    }
    if ((c & 0xF0) == 0xE0) {
        return 3;
    }
    if ((c & 0xF8) == 0xF0) {
        return 4;
    }
    return 1;
}

static int wrap_impl(float x, float y_top, float max_w, const char *s, const TextStyle *st,
                     Color col, bool draw)
{
    size_t i = 0;
    float y = y_top;
    int lines = 0;
    char buf[1024];

    if (s == NULL || st == NULL) {
        return 0;
    }
    while (s[i] != 0) {
        size_t start = i;
        size_t best;
        size_t space = 0;
        size_t j = start;
        size_t len;

        if (s[i] == '\n') { /* explicit break, empty line */
            if (draw) {
                ui_text(x, y, "", st, col);
            }
            y += st->line;
            lines++;
            ++i;
            continue;
        }

        best = start;
        while (s[j] != 0 && s[j] != '\n') {
            size_t adv = utf8_adv((unsigned char)s[j]);
            size_t cand = j + adv - start;
            if (cand >= sizeof(buf) - 1) {
                break;
            }
            if (cand > (j - start) && measure_prefix(s + start, cand, st) > max_w && j > start) {
                break;
            }
            if (s[j] == ' ') {
                space = j + adv - start;
            }
            j += adv;
            best = j;
        }
        if (best == start) { /* not even one glyph fits: force it */
            best = start + utf8_adv((unsigned char)s[start]);
        }
        /* Prefer a space break only when the line actually had to be broken;
         * a short string that fits must not be split at its space. */
        if (s[best] != 0 && s[best] != '\n' && space > 0 && space > (best - start) / 3) {
            best = start + space;
        }

        len = best - start;
        if (len >= sizeof(buf)) {
            len = sizeof(buf) - 1;
        }
        memcpy(buf, s + start, len);
        buf[len] = 0;
        while (len > 0 && buf[len - 1] == ' ') { /* no trailing spaces */
            buf[--len] = 0;
        }
        if (draw) {
            ui_text(x, y, buf, st, col);
        }
        y += st->line;
        lines++;
        i = best;
        while (s[i] == ' ') { /* the next line starts clean */
            ++i;
        }
    }
    return lines;
}

float ui_text_wrapped(float x, float y_top, float max_w, const char *s, const TextStyle *st,
                      Color col)
{
    return (float)wrap_impl(x, y_top, max_w, s, st, col, true) * st->line;
}

float ui_text_height_wrapped(float max_w, const char *s, const TextStyle *st)
{
    return (float)wrap_impl(0.0f, 0.0f, max_w, s, st, color_rgba(0.0f, 0.0f, 0.0f, 0.0f), false) *
           st->line;
}
