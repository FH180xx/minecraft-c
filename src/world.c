#include "m3.h"
#include "world.h"

#include "gl_loader.h"
#include "log.h"
#include "texture.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --------------------------------------------------------------- block table */

/* The block table itself is generated (blocktable.c): 599 kinds, each with a
 * top/side/bottom texture layer and solid/opaque/water/tint flags. */
const char *world_block_name(int id)
{
    if (id < 0 || id >= MC_KIND_COUNT) {
        return "?";
    }
    return MC_KINDS[id].name;
}

/* ------------------------------------------------------------------- shader */

/* The look follows the vanilla pipeline (assets/minecraft/shaders/core/
 * terrain.* + include/light.glsl + the lightmap curve) with the pieces a
 * hand-written renderer can afford:
 *
 *   - a baked ambient-occlusion term per vertex, so corners and steps get the
 *     contact shadows that make voxel terrain read as solid;
 *   - smooth per-vertex skylight instead of one sample per face;
 *   - the vanilla lightmap curve level/(4-3*level), which is far less washed
 *     out than a linear ramp;
 *   - a real sun direction with warm dawn/dusk light and blue night moon;
 *   - hemisphere ambient (sky above, ground bounce below) plus linear-space
 *     lighting, which restores the contrast the old gamma-space multiply ate;
 *   - biome tint for the grayscale grass/leaf/water textures, like vanilla;
 *   - water fresnel, sun specular and a moving ripple normal.
 */

static GLuint g_prog;
static GLuint g_tex;
static GLint g_u_tex;

void world_set_texture(GLuint tex)
{
    g_tex = tex;
}

static GLint g_u_mvp;
static GLint g_u_chunk;
static GLint g_u_eye;
static GLint g_u_fog_start;
static GLint g_u_fog_end;
static GLint g_u_fog_color;
static GLint g_u_day;
static GLint g_u_sun_dir;
static GLint g_u_sun_color;
static GLint g_u_sun_strength;
static GLint g_u_sky_color;
static GLint g_u_ground_color;
static GLint g_u_time;
static GLint g_u_exposure;
static GLint g_u_shade_mix;

/* Tweakable without a rebuild so the look can be A/B'd from screenshots:
 * MC_EXPOSURE=1.2 brightens the whole world. */
static float g_exposure = 1.05f;
/* MC_DEBUG_SHADOW=1 paints the raw sun visibility (white = lit, black = in the
 * sun's shadow) and MC_DEBUG_AO=1 paints the baked ao. Used when tuning. */
static int g_debug_mode;

static const char *VS =
    "#version 330 core\n"
    "layout(location=0) in vec3 a_pos;\n"
    "layout(location=1) in vec2 a_uv;\n"
    "layout(location=2) in float a_layer;\n"
    "layout(location=3) in float a_shade;\n"
    "layout(location=4) in vec3 a_normal;\n"
    "layout(location=5) in float a_sky;\n"
    "layout(location=6) in float a_ao;\n"
    "layout(location=7) in float a_mat;\n"

    "uniform mat4 u_mvp;\n"
    "uniform vec3 u_chunk;\n"
    "out vec2 v_uv;\n"
    "out float v_layer;\n"
    "out float v_shade;\n"
    "out vec3 v_world;\n"
    "out vec3 v_normal;\n"
    "out float v_sky;\n"
    "out float v_ao;\n"
    "out float v_mat;\n"

    "void main() {\n"
    "  vec3 world = a_pos + u_chunk;\n"
    "  v_uv = a_uv; v_layer = a_layer; v_shade = a_shade; v_world = world;\n"
    "  v_normal = a_normal; v_sky = a_sky; v_ao = a_ao; v_mat = a_mat;\n"

    "  gl_Position = u_mvp * vec4(world, 1.0);\n"
    "}\n";

static const char *FS =
    "#version 330 core\n"
    "in vec2 v_uv;\n"
    "in float v_layer;\n"
    "in float v_shade;\n"
    "in vec3 v_world;\n"
    "in vec3 v_normal;\n"
    "in float v_sky;\n"
    "in float v_ao;\n"
    "in float v_mat;\n"

    "uniform sampler2DArray u_tex;\n"
    "uniform vec3 u_eye;\n"
    "uniform float u_fog_start;\n"
    "uniform float u_fog_end;\n"
    "uniform vec3 u_fog_color;\n"
    "uniform float u_day;\n"
    "uniform vec3 u_sun_dir;\n"
    "uniform vec3 u_sun_color;\n"
    "uniform float u_sun_strength;\n"
    "uniform vec3 u_sky_color;\n"
    "uniform vec3 u_ground_color;\n"
    "uniform float u_time;\n"
    "uniform float u_exposure;\n"
    "uniform float u_shade_mix;\n"
    "uniform sampler2D u_shadow;\n"
    "uniform mat4 u_light_vp;\n"
    "uniform float u_shadow_texel;\n"
    "uniform float u_shadow_on;\n"
    "uniform float u_debug;\n"
    "out vec4 frag;\n"
    "\n"
    "/* vanilla lightmap brightness ramp: 15 -> 1, 8 -> .8, 4 -> .5, 0 -> 0 */\n"
    "float brightness_of(float level) { return level / (4.0 - 3.0 * level); }\n"
    "float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }\n"
    "\n"
    "/* Eight-tap PCF against the sun's depth map. The lookup point is pushed a\n"
    " * little along the normal (normal-offset shadows) so flat ground lit at a\n"
    " * grazing angle does not shadow itself. */\n"
    "float shadow_factor(vec3 world, vec3 n) {\n"
    "  if (u_shadow_on < 0.5) return 1.0;\n"
    "  vec4 lp = u_light_vp * vec4(world + n * 0.15, 1.0);\n"
    "  vec3 sc = lp.xyz / lp.w * 0.5 + 0.5;\n"
    "  if (sc.x < 0.0 || sc.x > 1.0 || sc.y < 0.0 || sc.y > 1.0 || sc.z > 1.0) return 1.0;\n"
    "  float bias = 0.0008 + 0.0022 * (1.0 - clamp(dot(n, u_sun_dir), 0.0, 1.0));\n"
    "  vec2 t = vec2(u_shadow_texel * 2.5);\n"
    "  const vec2 k[8] = vec2[](vec2(-1.0, -0.3), vec2(-0.5, -1.0), vec2(0.5, -0.9),\n"
    "                           vec2(1.0, -0.2), vec2(1.0, 0.4), vec2(0.4, 1.0),\n"
    "                           vec2(-0.6, 0.9), vec2(-1.0, 0.3));\n"
    "  float lit = 0.0;\n"
    "  for (int i = 0; i < 8; ++i) {\n"
    "    lit += step(sc.z - bias, texture(u_shadow, sc.xy + k[i] * t).r);\n"
    "  }\n"
    "  return lit * 0.125;\n"
    "}\n"
    "\n"
    "vec3 ripple_normal(vec3 n) {\n"
    "  vec2 p = v_world.xz * 1.35;\n"
    "  float t = u_time;\n"
    "  vec2 g;\n"
    "  g.x = sin(p.x * 1.7 + t * 1.3) + 0.55 * sin(p.x * 2.9 - p.y * 1.7 + t * 2.2);\n"
    "  g.y = sin(p.y * 1.9 - t * 1.1) + 0.55 * sin(p.y * 3.1 + p.x * 1.3 + t * 1.7);\n"
    "  return normalize(n + vec3(g.x, 0.0, g.y) * 0.09);\n"
    "}\n"
    "\n"
    "void main() {\n"
    "  vec4 t = texture(u_tex, vec3(v_uv, v_layer));\n"
    "  if (t.a < 0.35) discard;\n"
    "  bool water = v_mat > 0.5 && v_mat < 1.5;\n"
    "  if (u_debug > 1.5) { frag = vec4(vec3(v_ao) * 0.9 + 0.05, 1.0); return; }\n"
    "  vec3 N = normalize(v_normal);\n"
    "  if (water) N = ripple_normal(N);\n"
    "  vec3 V = normalize(u_eye - v_world);\n"
    "  vec3 L = normalize(u_sun_dir);\n"
    "\n"
    "  float level = clamp(v_sky * (1.0 / 15.0), 0.0, 1.0);\n"
    "  float lm = 0.055 + 0.945 * brightness_of(level);\n"
    "  float hemi = clamp(N.y * 0.5 + 0.5, 0.0, 1.0);\n"
    "  vec3 ambient = mix(u_ground_color, u_sky_color, hemi) * (0.20 + 0.80 * u_day);\n"
    "  float ndl = max(dot(N, L), 0.0);\n"
    "  float sh = mix(1.0, shadow_factor(v_world, N), 0.9);\n"
    "  vec3 light = (ambient + u_sun_color * (ndl * u_sun_strength * sh)) * lm;\n"
    "  if (u_debug > 0.5) { frag = vec4(vec3(sh) * 0.9 + 0.05, 1.0); return; }\n"
    "  light *= mix(1.0, v_shade, u_shade_mix);\n"
    "\n"
    "  vec3 albedo = pow(max(t.rgb, vec3(0.0)), vec3(2.2));\n"
    "  vec3 c = albedo * light * v_ao * u_exposure;\n"
    "\n"
    "  if (water) {\n"
    "    vec3 H = normalize(L + V);\n"
    "    float spec = pow(max(dot(N, H), 0.0), 96.0) * u_sun_strength * step(0.02, u_sun_dir.y);\n"
    "    float fres = pow(1.0 - clamp(dot(N, V), 0.0, 1.0), 5.0);\n"
    "    vec3 sky = pow(mix(u_fog_color, u_sky_color, 0.35), vec3(2.2));\n"
    "    c = mix(c, sky * (0.35 + 0.65 * u_day), fres * 0.85);\n"
    "    c += pow(u_sun_color, vec3(2.2)) * spec * 3.0;\n"
    "  }\n"
    "\n"
    "  c = pow(max(c, vec3(0.0)), vec3(1.0 / 2.2));\n"
    "  float d = distance(v_world, u_eye);\n"
    "  float f = clamp((d - u_fog_start) / max(u_fog_end - u_fog_start, 1.0), 0.0, 1.0);\n"
    "  c = mix(c, u_fog_color, f * f * (3.0 - 2.0 * f));\n"
    "\n"
    "  float a = t.a;\n"
    "  if (water) {\n"
    "    a = clamp(a + 0.35 * pow(1.0 - clamp(dot(N, V), 0.0, 1.0), 4.0), 0.0, 1.0);\n"
    "  }\n"
    "  frag = vec4(c, a);\n"
    "}\n";


static GLuint compile(GLenum type, const char *src, const char *label)
{
    GLuint sh = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(sh, sizeof(log), NULL, log);
        mc_logf("world: %s shader error: %s", label, log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

/* -------------------------------------------------------------- shadow map */

/* One square depth map covers the whole local world (the sun's ortho box is
 * fixed), so it is only re-rendered when the sun has turned enough or a chunk
 * mesh changed. In steady state the terrain pass is all that runs. */
#define SHADOW_SIZE 2048
#define SHADOW_EXTENT 96.0f /* half width of the covered square, in blocks */
#define SHADOW_DEPTH 400.0f
#define SHADOW_TURN 0.99990f /* cos(0.8 deg): re-render when the sun moves more */

static GLuint g_shadow_fbo;
static GLuint g_shadow_tex;
static GLuint g_shadow_prog;
static GLint g_sh_mvp;
static GLint g_sh_chunk;
static GLint g_sh_tex;
static GLint g_u_shadow;
static GLint g_u_light_vp;
static GLint g_u_shadow_texel;
static GLint g_u_shadow_on;
static GLint g_u_debug;
static Vec3 g_shadow_dir;
static Mat4 g_light_vp;
static bool g_shadow_dirty = true;
static bool g_shadow_ready;
static bool g_shadow_enabled = true;

static const char *SHADOW_VS =
    "#version 330 core\n"
    "layout(location=0) in vec3 a_pos;\n"
    "layout(location=1) in vec2 a_uv;\n"
    "layout(location=2) in float a_layer;\n"
    "uniform mat4 u_mvp;\n"
    "uniform vec3 u_chunk;\n"
    "out vec2 v_uv;\n"
    "out float v_layer;\n"
    "void main() {\n"
    "  v_uv = a_uv; v_layer = a_layer;\n"
    "  gl_Position = u_mvp * vec4(a_pos + u_chunk, 1.0);\n"
    "}\n";

/* Cut-out textures (leaves, plants) keep their shape in the shadow map. */
static const char *SHADOW_FS =
    "#version 330 core\n"
    "in vec2 v_uv;\n"
    "in float v_layer;\n"
    "uniform sampler2DArray u_tex;\n"
    "void main() {\n"
    "  if (texture(u_tex, vec3(v_uv, v_layer)).a < 0.5) discard;\n"
    "}\n";

static bool shadow_init(void)
{
    GLuint vs;
    GLuint fs;
    GLint ok = 0;

    glGenFramebuffers(1, &g_shadow_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_shadow_fbo);
    glGenTextures(1, &g_shadow_tex);
    glBindTexture(GL_TEXTURE_2D, g_shadow_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, SHADOW_SIZE, SHADOW_SIZE, 0,
                 GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, g_shadow_tex, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (!ok) {
        mc_logf("world: shadow framebuffer incomplete, shadows off");
        return false;
    }

    vs = compile(GL_VERTEX_SHADER, SHADOW_VS, "shadow vertex");
    fs = compile(GL_FRAGMENT_SHADER, SHADOW_FS, "shadow fragment");
    if (vs == 0 || fs == 0) {
        return false;
    }
    g_shadow_prog = glCreateProgram();
    glAttachShader(g_shadow_prog, vs);
    glAttachShader(g_shadow_prog, fs);
    glLinkProgram(g_shadow_prog);
    glGetProgramiv(g_shadow_prog, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(g_shadow_prog, sizeof(log), NULL, log);
        mc_logf("world: shadow link error: %s", log);
        glDeleteProgram(g_shadow_prog);
        g_shadow_prog = 0;
        return false;
    }
    g_sh_mvp = glGetUniformLocation(g_shadow_prog, "u_mvp");
    g_sh_chunk = glGetUniformLocation(g_shadow_prog, "u_chunk");
    g_sh_tex = glGetUniformLocation(g_shadow_prog, "u_tex");
    return true;
}

/* Depth-only pass from the sun. Front faces are *not* culled: chunk meshes only
 * contain visible faces, so culling would drop every ground plane and the hills
 * would stop shadowing the valley. Acne is handled with a normal offset plus a
 * small slope bias in the terrain shader. */
static void shadow_render(const World *w, const WorldEnv *env, int render_chunks)
{
    Vec3 up;
    Vec3 center;
    Vec3 eye;
    Mat4 lvp;
    GLint vp[4];
    int i;

    if (w == NULL || w->blocks == NULL) {
        return;
    }
    center = vec3((float)(w->sx / 2), 20.0f, (float)(w->sz / 2));
    up = fabsf(env->sun_dir.y) > 0.98f ? vec3(0.0f, 0.0f, 1.0f) : vec3(0.0f, 1.0f, 0.0f);
    eye = vec3_add(center, vec3_scale(env->sun_dir, 180.0f));
    lvp = mat4_mul(mat4_ortho(-SHADOW_EXTENT, SHADOW_EXTENT, -SHADOW_EXTENT, SHADOW_EXTENT, 1.0f,
                              SHADOW_DEPTH),
                   mat4_look_at(eye, center, up));
    g_light_vp = lvp;
    (void)render_chunks;

    glGetIntegerv(GL_VIEWPORT, vp);
    glBindFramebuffer(GL_FRAMEBUFFER, g_shadow_fbo);
    glViewport(0, 0, SHADOW_SIZE, SHADOW_SIZE);
    glClear(GL_DEPTH_BUFFER_BIT);
    glUseProgram(g_shadow_prog);
    glUniformMatrix4fv(g_sh_mvp, 1, GL_FALSE, lvp.m);
    glUniform1i(g_sh_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, g_tex);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 3.0f);
    for (i = 0; i < WORLD_CX * WORLD_CZ; ++i) {
        int cx = i % WORLD_CX;
        int cz = i / WORLD_CX;
        if (w->chunk[i].indices == 0) {
            continue;
        }
        glUniform3f(g_sh_chunk, (float)(cx * WORLD_CHUNK), 0.0f, (float)(cz * WORLD_CHUNK));
        glBindVertexArray(w->chunk[i].vao);
        glDrawElements(GL_TRIANGLES, w->chunk[i].indices, GL_UNSIGNED_INT, NULL);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
}

bool world_render_init(void)
{
    GLuint vs = compile(GL_VERTEX_SHADER, VS, "vertex");
    GLuint fs = compile(GL_FRAGMENT_SHADER, FS, "fragment");
    GLint ok = 0;

    if (vs == 0 || fs == 0) {
        return false;
    }
    g_prog = glCreateProgram();
    glAttachShader(g_prog, vs);
    glAttachShader(g_prog, fs);
    glLinkProgram(g_prog);
    glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(g_prog, sizeof(log), NULL, log);
        mc_logf("world: link error: %s", log);
        return false;
    }
    g_u_mvp = glGetUniformLocation(g_prog, "u_mvp");
    g_u_chunk = glGetUniformLocation(g_prog, "u_chunk");
    g_u_eye = glGetUniformLocation(g_prog, "u_eye");
    g_u_fog_start = glGetUniformLocation(g_prog, "u_fog_start");
    g_u_fog_end = glGetUniformLocation(g_prog, "u_fog_end");
    g_u_fog_color = glGetUniformLocation(g_prog, "u_fog_color");
    g_u_day = glGetUniformLocation(g_prog, "u_day");
    g_u_sun_dir = glGetUniformLocation(g_prog, "u_sun_dir");
    g_u_sun_color = glGetUniformLocation(g_prog, "u_sun_color");
    g_u_sun_strength = glGetUniformLocation(g_prog, "u_sun_strength");
    g_u_sky_color = glGetUniformLocation(g_prog, "u_sky_color");
    g_u_ground_color = glGetUniformLocation(g_prog, "u_ground_color");
    g_u_time = glGetUniformLocation(g_prog, "u_time");
    g_u_exposure = glGetUniformLocation(g_prog, "u_exposure");
    g_u_shade_mix = glGetUniformLocation(g_prog, "u_shade_mix");
    g_u_shadow = glGetUniformLocation(g_prog, "u_shadow");
    g_u_light_vp = glGetUniformLocation(g_prog, "u_light_vp");
    g_u_shadow_texel = glGetUniformLocation(g_prog, "u_shadow_texel");
    g_u_shadow_on = glGetUniformLocation(g_prog, "u_shadow_on");
    g_u_debug = glGetUniformLocation(g_prog, "u_debug");
    g_u_tex = glGetUniformLocation(g_prog, "u_tex");
    {
        const char *e = getenv("MC_EXPOSURE");
        if (e != NULL) {
            g_exposure = (float)atof(e);
        }
        if (getenv("MC_SHADOW") != NULL) {
            g_shadow_enabled = atoi(getenv("MC_SHADOW")) != 0;
        }
        g_debug_mode = getenv("MC_DEBUG_SHADOW") != NULL ? 1 : 0;
        if (getenv("MC_DEBUG_AO") != NULL) {
            g_debug_mode = 2;
        }
    }
    if (g_shadow_enabled) {
        g_shadow_ready = shadow_init();
        if (!g_shadow_ready) {
            mc_logf("world: sun shadows disabled");
        }
    }
    return true;
}

void world_render_shutdown(void)
{
    if (g_prog != 0) {
        glDeleteProgram(g_prog);
        g_prog = 0;
    }
    if (g_shadow_prog != 0) {
        glDeleteProgram(g_shadow_prog);
        g_shadow_prog = 0;
    }
    if (g_shadow_tex != 0) {
        glDeleteTextures(1, &g_shadow_tex);
        g_shadow_tex = 0;
    }
    if (g_shadow_fbo != 0) {
        glDeleteFramebuffers(1, &g_shadow_fbo);
        g_shadow_fbo = 0;
    }
    g_shadow_ready = false;
}

void world_init(World *w, unsigned int seed)
{
    memset(w, 0, sizeof(*w));
    w->sx = WORLD_SX;
    w->sy = WORLD_SY;
    w->sz = WORLD_SZ;
    w->seed = seed;
    w->origin_cx = 0;
    w->origin_cz = 0;
}

bool world_realloc_height(World *w, int sy)
{
    BlkId *blocks;
    if (sy <= 0 || sy == w->sy) {
        return sy == w->sy;
    }
    blocks = (BlkId *)calloc((size_t)w->sx * (size_t)sy * (size_t)w->sz, sizeof(BlkId));
    if (blocks == NULL) {
        return false;
    }
    free(w->blocks);
    free(w->sky);
    w->blocks = blocks;
    w->sky = (unsigned char *)calloc((size_t)w->sx * (size_t)sy * (size_t)w->sz, 1);
    w->sy = sy;
    {
        int i;
        memset(w->chunk_rev, 0, sizeof(w->chunk_rev));
        memset(w->chunk_sections, 0, sizeof(w->chunk_sections));
        memset(w->chunk_dirty, 0, sizeof(w->chunk_dirty));
        w->dirty_count = 0;
        w->mesh_active = false;
        /* The block array is new and empty: never draw the previous terrain. */
        for (i = 0; i < WORLD_SLOTS; ++i) {
            w->chunk[i].indices = 0;
            w->water[i].indices = 0;
        }
    }
    mc_logf("world: height resized to %d", sy);
    return true;
}

void world_free(World *w)
{
    int i;
    if (w != NULL) {
        w->mesh_active = false;
    }
    if (w->blocks != NULL) {
        free(w->blocks);
        w->blocks = NULL;
    }
    if (w->sky != NULL) {
        free(w->sky);
        w->sky = NULL;
    }
    for (i = 0; i < WORLD_CX * WORLD_CZ; ++i) {
        if (w->chunk[i].vao != 0) {
            glDeleteVertexArrays(1, &w->chunk[i].vao);
            glDeleteBuffers(1, &w->chunk[i].vbo);
            glDeleteBuffers(1, &w->chunk[i].ibo);
            w->chunk[i].vao = 0;
        }
        if (w->water[i].vao != 0) {
            glDeleteVertexArrays(1, &w->water[i].vao);
            glDeleteBuffers(1, &w->water[i].vbo);
            glDeleteBuffers(1, &w->water[i].ibo);
            w->water[i].vao = 0;
        }
    }
}

/* -------------------------------------------------------------- generation */

static float hash01(int x, int z, unsigned int seed)
{
    unsigned int h = (unsigned int)x * 374761393u + (unsigned int)z * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFFFu) / (float)0xFFFFFF;
}

static float smoothstep01(float t)
{
    return t * t * (3.0f - 2.0f * t);
}

static float value_noise(float x, float z, unsigned int seed)
{
    int xi = (int)floorf(x);
    int zi = (int)floorf(z);
    float tx = smoothstep01(x - (float)xi);
    float tz = smoothstep01(z - (float)zi);
    float a = hash01(xi, zi, seed);
    float b = hash01(xi + 1, zi, seed);
    float c = hash01(xi, zi + 1, seed);
    float d = hash01(xi + 1, zi + 1, seed);
    float ab = a + (b - a) * tx;
    float cd = c + (d - c) * tx;
    return ab + (cd - ab) * tz;
}

static float fbm(float x, float z, unsigned int seed)
{
    float sum = 0.0f;
    float amp = 1.0f;
    float total = 0.0f;
    int o;
    for (o = 0; o < 4; ++o) {
        sum += value_noise(x, z, seed + (unsigned int)o * 7919u) * amp;
        total += amp;
        amp *= 0.5f;
        x *= 2.02f;
        z *= 2.02f;
    }
    return sum / total;
}

static int idx(const World *w, int x, int y, int z)
{
    return ((y * w->sz) + z) * w->sx + x;
}

BlkId world_get(const World *w, int x, int y, int z)
{
    if (w == NULL || w->blocks == NULL) {
        return BLK_AIR;
    }
    if (x < 0 || y < 0 || z < 0 || x >= w->sx || y >= w->sy || z >= w->sz) {
        return BLK_AIR;
    }
    return w->blocks[idx(w, x, y, z)];
}

unsigned char world_sky_get(const World *w, int x, int y, int z)
{
    if (w == NULL || w->sky == NULL) {
        return 15;
    }
    if (x < 0 || y < 0 || z < 0 || x >= w->sx || y >= w->sy || z >= w->sz) {
        return 15;
    }
    return w->sky[idx(w, x, y, z)];
}

/* Vanilla-style skylight column pass: 15 under open sky, 0 under opaque
 * blocks; leaves/water/glass reduce it by one per layer. Horizontal cave
 * propagation is not needed for the ground/canopy look, and avoids a full
 * BFS on every edit. */
static void update_light_column(World *w, int x, int z)
{
    int y;
    int level = 15;
    for (y = w->sy - 1; y >= 0; --y) {
        BlkId id = w->blocks[idx(w, x, y, z)];
        if (id == BLK_AIR) {
            w->sky[idx(w, x, y, z)] = (unsigned char)level;
            continue;
        }
        if (blk_opaque(id)) {
            w->sky[idx(w, x, y, z)] = 0;
            level = 0;
        } else {
            if (level > 0) {
                level--;
            }
            w->sky[idx(w, x, y, z)] = (unsigned char)level;
        }
    }
}

void world_update_light(World *w)
{
    int x;
    int z;
    if (w == NULL || w->blocks == NULL || w->sky == NULL) {
        return;
    }
    for (z = 0; z < w->sz; ++z) {
        for (x = 0; x < w->sx; ++x) {
            update_light_column(w, x, z);
        }
    }
}

void world_set(World *w, int x, int y, int z, BlkId id)
{
    if (x < 0 || y < 0 || z < 0 || x >= w->sx || y >= w->sy || z >= w->sz) {
        return;
    }
    w->blocks[idx(w, x, y, z)] = id;
}

bool world_solid(const World *w, int x, int y, int z)
{
    int id;
    /* invisible walls at the horizontal border: nobody walks off the world.
     * The vertical range stays open so falling out still respawns. */
    if (w != NULL && (x < 0 || z < 0 || x >= w->sx || z >= w->sz)) {
        return true;
    }
    id = world_get(w, x, y, z);
    if (id <= 0 || id >= MC_KIND_COUNT) {
        return false;
    }
    return blk_solid(id);
}

static void gen_tree(World *w, int x, int y, int z)
{
    int h = 4 + (int)(hash01(x, z, w->seed + 31u) * 3.0f);
    int i;
    int dx;
    int dz;
    int dy;

    for (i = 0; i < h; ++i) {
        world_set(w, x, y + i, z, BLK_LOG);
    }
    for (dy = h - 3; dy <= h; ++dy) {
        int r = (dy >= h - 1) ? 1 : 2;
        for (dz = -r; dz <= r; ++dz) {
            for (dx = -r; dx <= r; ++dx) {
                if (abs(dx) == r && abs(dz) == r && r == 2) {
                    continue;
                }
                if (world_get(w, x + dx, y + dy, z + dz) == BLK_AIR) {
                    world_set(w, x + dx, y + dy, z + dz, BLK_LEAVES);
                }
            }
        }
    }
    world_set(w, x, y + h, z, BLK_LEAVES);
}

void world_generate(World *w)
{
    int x;
    int z;
    int y;
    int trees = 0;

    w->blocks = (BlkId *)calloc((size_t)w->sx * w->sy * w->sz, sizeof(BlkId));
    w->sky = (unsigned char *)calloc((size_t)w->sx * w->sy * w->sz, 1);
    if (w->blocks == NULL || w->sky == NULL) {
        return;
    }
    w->solid_count = 0;

    for (z = 0; z < w->sz; ++z) {
        for (x = 0; x < w->sx; ++x) {
            float n = fbm((float)x * 0.022f, (float)z * 0.022f, w->seed);
            float ridge = fbm((float)x * 0.0075f, (float)z * 0.0075f, w->seed + 991u);
            int h = WORLD_SEA + 7 + (int)((n - 0.5f) * 30.0f + (ridge - 0.5f) * 34.0f);
            int beach;
            unsigned char top;
            unsigned char under;

            if (h < 3) {
                h = 3;
            }
            if (h > w->sy - 12) {
                h = w->sy - 12;
            }
            beach = h <= WORLD_SEA + 1;
            if (h > 62) {
                top = BLK_SNOW;
                under = BLK_STONE;
            } else if (beach) {
                top = BLK_SAND;
                under = BLK_SANDSTONE;
            } else {
                top = BLK_GRASS;
                under = BLK_DIRT;
            }
            for (y = 0; y <= h; ++y) {
                BlkId id;
                if (y == 0) {
                    id = BLK_BEDROCK;
                } else if (y == h) {
                    id = top;
                } else if (y > h - 4) {
                    id = under;
                } else {
                    float r = hash01(x * 7 + y * 13, z * 7 - y * 3, w->seed + 77u);
                    id = BLK_STONE;
                    if (y < 40 && r > 0.972f) {
                        id = BLK_GRAVEL;
                    } else if (y < 46 && r > 0.955f) {
                        id = BLK_COAL;
                    } else if (y < 30 && r > 0.976f) {
                        id = BLK_IRON;
                    }
                }
                w->blocks[idx(w, x, y, z)] = id;
            }
            for (y = h + 1; y <= WORLD_SEA; ++y) {
                w->blocks[idx(w, x, y, z)] = BLK_WATER;
            }
        }
    }

    /* trees on grass, away from the sea */
    for (z = 3; z < w->sz - 3; z += 1) {
        for (x = 3; x < w->sx - 3; x += 1) {
            float r = hash01(x, z, w->seed + 555u);
            if (r > 0.9955f && trees < 260) {
                int h = WORLD_SEA;
                while (h < w->sy - 1 && world_get(w, x, h + 1, z) != BLK_AIR) {
                    ++h;
                }
                if (world_get(w, x, h, z) == BLK_GRASS) {
                    gen_tree(w, x, h + 1, z);
                    trees++;
                }
            }
        }
    }

    /* spawn on grass near the middle, so the first view is not an ocean */
    {
        int cx = w->sx / 2;
        int cz = w->sz / 2;
        int bestx = cx;
        int bestz = cz;
        int bestd = 1 << 30;
        int h = w->sy - 1;
        int dx;
        int dz;
        for (dz = -40; dz <= 40; ++dz) {
            for (dx = -40; dx <= 40; ++dx) {
                int x = cx + dx;
                int z = cz + dz;
                int top = w->sy - 1;
                if (x < 2 || z < 2 || x >= w->sx - 2 || z >= w->sz - 2) {
                    continue;
                }
                while (top > 1 && world_get(w, x, top, z) == BLK_AIR) {
                    --top;
                }
                if (world_get(w, x, top, z) != BLK_GRASS) {
                    continue;
                }
                if (world_get(w, x, top + 1, z) != BLK_AIR ||
                    world_get(w, x, top + 2, z) != BLK_AIR) {
                    continue;
                }
                if (abs(dx) + abs(dz) < bestd) {
                    bestd = abs(dx) + abs(dz);
                    bestx = x;
                    bestz = z;
                }
            }
        }
        h = w->sy - 1;
        while (h > 1 && world_get(w, bestx, h, bestz) == BLK_AIR) {
            --h;
        }
        w->spawn = vec3((float)bestx + 0.5f, (float)h + 1.05f, (float)bestz + 0.5f);
    }
    world_update_light(w);
    mc_logf("world: generated %dx%dx%d, seed %u, trees %d", w->sx, w->sy, w->sz, w->seed, trees);
}

/* ------------------------------------------------------------------ meshing */

typedef struct {
    float x, y, z;
    float u, v;
    float layer;
    float shade; /* classic vanilla face factor, kept as a subtle cue */
    float nx, ny, nz;
    float sky;   /* 0..15, smoothed over the four cells around the corner */
    float ao;    /* baked ambient occlusion, 1 = fully open */
    float mat;   /* 0 opaque, 1 water */
} Vtx;

/* The grass/leaf/water tints are baked into the texture array at load time
 * (texture.c applies the vanilla colormap colours to the grayscale layers), so
 * the shader does not tint again. */

typedef struct {
    Vtx *v;
    int n;
    int cap;
    unsigned int *ix;
    int ni;
    int capi;
} Builder;


static void b_vert(Builder *b, const Vtx *v)
{
    if (b->n == b->cap) {
        b->cap = b->cap != 0 ? b->cap * 2 : 4096;
        b->v = (Vtx *)realloc(b->v, (size_t)b->cap * sizeof(Vtx));
    }
    b->v[b->n++] = *v;
}

static void b_tri(Builder *b, unsigned int a, unsigned int c, unsigned int d)
{
    if (b->ni + 3 > b->capi) {
        b->capi = b->capi != 0 ? b->capi * 2 : 6144;
        b->ix = (unsigned int *)realloc(b->ix, (size_t)b->capi * sizeof(unsigned int));
    }
    b->ix[b->ni++] = a;
    b->ix[b->ni++] = c;
    b->ix[b->ni++] = d;
}

/* face corners in CCW order seen from outside, plus uv and shade */
static const float FACE_POS[6][4][3] = {
    /* +Y */ {{0, 1, 0}, {0, 1, 1}, {1, 1, 1}, {1, 1, 0}},
    /* -Y */ {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}},
    /* +X */ {{1, 0, 0}, {1, 1, 0}, {1, 1, 1}, {1, 0, 1}},
    /* -X */ {{0, 0, 1}, {0, 1, 1}, {0, 1, 0}, {0, 0, 0}},
    /* +Z */ {{1, 0, 1}, {1, 1, 1}, {0, 1, 1}, {0, 0, 1}},
    /* -Z */ {{0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 0, 0}},
};

static const float FACE_SHADE[6] = {1.0f, 0.56f, 0.72f, 0.72f, 0.87f, 0.87f};
static const float FACE_NORMAL[6][3] = {
    {0, 1, 0}, {0, -1, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}};
/* The two in-plane axes of each face, used by the ambient occlusion pass. */
static const int FACE_UV_AXIS[6][2] = {{0, 2}, {0, 2}, {1, 2}, {1, 2}, {0, 1}, {0, 1}};

/* uv per corner for side faces: top of the texture at the top of the block */
static const float SIDE_UV[4][2] = {{0, 1}, {0, 0}, {1, 0}, {1, 1}};
static const float PLANE_UV[4][2] = {{0, 0}, {0, 1}, {1, 1}, {1, 0}};

static bool occludes(const World *w, int x, int y, int z)
{
    BlkId id = world_get(w, x, y, z);
    return id != BLK_AIR && blk_opaque(id);
}

/* Vertices are chunk-local (0..16); world_draw adds the chunk offset as a
 * uniform. That is what lets the 8x8 window slide without re-uploading every
 * chunk mesh: a chunk that stays in view keeps its geometry. */
static void emit_face(World *w, Builder *b, int x, int y, int z, int face, int layer, float mat,
                      int ox, int oz)
{
    int i;
    unsigned int base = (unsigned int)b->n;
    const float(*uv)[2] = (face < 2) ? PLANE_UV : SIDE_UV;
    const int *ax = FACE_UV_AXIS[face];
    const int fx = x + FACE_NORMAL[face][0];
    const int fy = y + FACE_NORMAL[face][1];
    const int fz = z + FACE_NORMAL[face][2];
    float ao[4];
    float sky[4];

    /* Vanilla-style ambient occlusion: each vertex looks at the two side
     * neighbours and the diagonal one in front of the face. Both sides solid
     * means the vertex cannot see any sky at all. The skylight of the same
     * three cells is averaged too, which is the smooth lighting that keeps
     * overhangs and tree shade from stepping. */
    for (i = 0; i < 4; ++i) {
        int off1[3] = {0, 0, 0};
        int off2[3] = {0, 0, 0};
        int offc[3] = {0, 0, 0};
        int su = FACE_POS[face][i][ax[0]] > 0.0f ? 1 : -1;
        int sv = FACE_POS[face][i][ax[1]] > 0.0f ? 1 : -1;
        bool s1;
        bool s2;
        bool sc;
        int level;
        int cnt = 1;
        float sum;

        off1[ax[0]] = su;
        off2[ax[1]] = sv;
        offc[ax[0]] = su;
        offc[ax[1]] = sv;
        s1 = occludes(w, fx + off1[0], fy + off1[1], fz + off1[2]);
        s2 = occludes(w, fx + off2[0], fy + off2[1], fz + off2[2]);
        sc = occludes(w, fx + offc[0], fy + offc[1], fz + offc[2]);
        level = (s1 && s2) ? 0 : 3 - ((int)s1 + (int)s2 + (int)sc);
        ao[i] = 0.22f + 0.78f * ((float)level / 3.0f);
        sum = (float)world_sky_get(w, fx, fy, fz);
        if (!s1) {
            sum += (float)world_sky_get(w, fx + off1[0], fy + off1[1], fz + off1[2]);
            cnt++;
        }
        if (!s2) {
            sum += (float)world_sky_get(w, fx + off2[0], fy + off2[1], fz + off2[2]);
            cnt++;
        }
        if (!sc) {
            sum += (float)world_sky_get(w, fx + offc[0], fy + offc[1], fz + offc[2]);
            cnt++;
        }
        sky[i] = sum / (float)cnt;
    }

    for (i = 0; i < 4; ++i) {
        Vtx v;
        v.x = (float)(x - ox) + FACE_POS[face][i][0];
        v.y = (float)y + FACE_POS[face][i][1];
        v.z = (float)(z - oz) + FACE_POS[face][i][2];
        v.u = uv[i][0];
        v.v = uv[i][1];
        v.layer = (float)layer;
        v.shade = FACE_SHADE[face];
        v.nx = FACE_NORMAL[face][0];
        v.ny = FACE_NORMAL[face][1];
        v.nz = FACE_NORMAL[face][2];
        v.sky = sky[i];
        v.ao = ao[i];
        v.mat = mat;
        b_vert(b, &v);
    }
    /* Split the quad along the darker diagonal, like vanilla does, so the two
     * triangles of an unevenly occluded face do not meet in a visible seam. */
    if (ao[1] + ao[3] > ao[0] + ao[2]) {
        b_tri(b, base + 1, base + 2, base + 3);
        b_tri(b, base + 1, base + 3, base);
    } else {
        b_tri(b, base, base + 1, base + 2);
        b_tri(b, base, base + 2, base + 3);
    }
}

/* Plants are drawn as two crossed quads, like the vanilla "no model" blocks. */
static void emit_cross(World *w, Builder *b, int x, int y, int z, int layer, int ox, int oz)
{
    static const float A = 0.1464466f; /* 0.5 - 0.5/sqrt(2) */
    static const float B = 0.8535534f;
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 1.0f;
    float v1 = 1.0f;
    float sky = (float)world_sky_get(w, x, y, z);
    int k;

    for (k = 0; k < 2; ++k) {
        unsigned int base = (unsigned int)b->n;
        float ax;
        float az;
        float cx2;
        float cz2;
        Vtx v;
        if (k == 0) {
            ax = A;
            az = A;
            cx2 = B;
            cz2 = B;
        } else {
            ax = A;
            az = B;
            cx2 = B;
            cz2 = A;
        }
        v.shade = 1.0f;
        v.layer = (float)layer;
        v.nx = 0.0f;
        v.ny = 1.0f;
        v.nz = 0.0f;
        v.sky = sky;
        v.ao = 1.0f;
        v.mat = 0.0f;
        v.x = (float)(x - ox) + ax;
        v.y = (float)y;
        v.z = (float)(z - oz) + az;
        v.u = u0;
        v.v = v1;
        b_vert(b, &v);
        v.x = (float)(x - ox) + cx2;
        v.z = (float)(z - oz) + cz2;
        v.u = u1;
        v.v = v1;
        b_vert(b, &v);
        v.y = (float)y + 1.0f;
        v.u = u1;
        v.v = v0;
        b_vert(b, &v);
        v.x = (float)(x - ox) + ax;
        v.z = (float)(z - oz) + az;
        v.u = u0;
        v.v = v0;
        b_vert(b, &v);
        b_tri(b, base, base + 1, base + 2);
        b_tri(b, base, base + 2, base + 3);
        /* the back side, so the plant is visible from both directions */
        b_tri(b, base + 2, base + 1, base);
        b_tri(b, base + 3, base + 2, base);
    }
}

static bool face_visible(const World *w, int x, int y, int z, int face, unsigned char self)
{
    static const int OFF[6][3] = {{0, 1, 0}, {0, -1, 0}, {1, 0, 0},
                                  {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}};
    unsigned char n = world_get(w, x + OFF[face][0], y + OFF[face][1], z + OFF[face][2]);
    if (n == BLK_AIR) {
        return true;
    }
    if (blk_nocull(self)) {
        return true; /* leaves and similar keep their inner faces */
    }
    if (self == BLK_WATER) {
        return false; /* water only shows against air */
    }
    if (n == BLK_WATER) {
        return true;
    }
    if (!blk_opaque(n)) {
        return true;
    }
    return false;
}

static void upload_mesh(Mesh *m, Builder *b)
{
    g_shadow_dirty = true;
    if (b->n == 0) {
        m->indices = 0;
        return;
    }
    if (m->vao == 0) {
        glGenVertexArrays(1, &m->vao);
        glGenBuffers(1, &m->vbo);
        glGenBuffers(1, &m->ibo);
    }
    glBindVertexArray(m->vao);
    glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
    glBufferData(GL_ARRAY_BUFFER, (long)((size_t)b->n * sizeof(Vtx)), b->v, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (long)((size_t)b->ni * sizeof(unsigned int)), b->ix,
                 GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 3));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 5));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 6));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 3, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 7));
    glEnableVertexAttribArray(5);
    glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 10));
    glEnableVertexAttribArray(6);
    glVertexAttribPointer(6, 1, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 11));
    glEnableVertexAttribArray(7);
    glVertexAttribPointer(7, 1, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 12));
    glBindVertexArray(0);
    m->indices = b->ni;
}

static void build_chunk(World *w, int cx, int cz)
{
    Builder opaque;
    Builder water;
    int x;
    int y;
    int z;
    int face;
    int ox = cx * WORLD_CHUNK;
    int oz = cz * WORLD_CHUNK;

    memset(&opaque, 0, sizeof(opaque));
    memset(&water, 0, sizeof(water));

    for (z = cz * WORLD_CHUNK; z < (cz + 1) * WORLD_CHUNK; ++z) {
        for (x = cx * WORLD_CHUNK; x < (cx + 1) * WORLD_CHUNK; ++x) {
            for (y = 0; y < w->sy; ++y) {
                BlkId id = world_get(w, x, y, z);
                const McKindDef *def;
                Builder *target;
                float mat;
                if (id == BLK_AIR || id >= MC_KIND_COUNT) {
                    continue;
                }
                def = &MC_KINDS[id];
                target = blk_water(id) ? &water : &opaque;
                mat = blk_water(id) ? 1.0f : 0.0f;
                if (blk_plant(id)) {
                    emit_cross(w, target, x, y, z, def->side, ox, oz);
                    continue;
                }
                for (face = 0; face < 6; ++face) {
                    int layer;
                    if (!face_visible(w, x, y, z, face, id)) {
                        continue;
                    }
                    if (face == 0) {
                        layer = def->top;
                    } else if (face == 1) {
                        layer = def->bottom;
                    } else {
                        layer = def->side;
                    }
                    emit_face(w, target, x, y, z, face, layer, mat, ox, oz);
                }
            }
        }
    }
    {
        Mesh *m = &w->chunk[cz * WORLD_CX + cx];
        upload_mesh(m, &opaque);
    }
    {
        Mesh *m = &w->water[cz * WORLD_CX + cx];
        upload_mesh(m, &water);
    }
    free(opaque.v);
    free(opaque.ix);
    free(water.v);
    free(water.ix);
    {
        int slot = cz * WORLD_CX + cx;
        if (w->chunk_dirty[slot]) {
            w->chunk_dirty[slot] = 0;
            if (w->dirty_count > 0) {
                w->dirty_count--;
            }
        }
    }
}

static void mark_dirty(World *w, int cx, int cz)
{
    int slot;
    if (w == NULL || cx < 0 || cz < 0 || cx >= WORLD_CX || cz >= WORLD_CZ) {
        return;
    }
    slot = cz * WORLD_CX + cx;
    if (!w->chunk_dirty[slot]) {
        w->chunk_dirty[slot] = 1;
        w->dirty_count++;
    }
}

int world_flush_meshes(World *w, float fx, float fz, int budget)
{
    int built = 0;
    if (w == NULL || w->blocks == NULL) {
        return 0;
    }
    if (budget < 0) {
        budget = 0;
    }
    while (built < budget) {
        int best = -1;
        float best_d = 1.0e30f;
        int slot;
        for (slot = 0; slot < WORLD_SLOTS; ++slot) {
            int cx;
            int cz;
            float dx;
            float dz;
            float d;
            if (!w->chunk_dirty[slot]) {
                continue;
            }
            cx = slot % WORLD_CX;
            cz = slot / WORLD_CX;
            dx = (float)(cx * WORLD_CHUNK + WORLD_CHUNK / 2) - fx;
            dz = (float)(cz * WORLD_CHUNK + WORLD_CHUNK / 2) - fz;
            d = dx * dx + dz * dz;
            if (d < best_d) {
                best_d = d;
                best = slot;
            }
        }
        if (best < 0) {
            break;
        }
        build_chunk(w, best % WORLD_CX, best / WORLD_CX);
        built++;
    }
    if (w->dirty_count == 0) {
        w->mesh_active = false;
    }
    return w->dirty_count;
}

void world_mesh_begin(World *w)
{
    if (w == NULL) {
        return;
    }
    memset(w->chunk_dirty, 1, sizeof(w->chunk_dirty));
    w->dirty_count = WORLD_SLOTS;
    w->mesh_next = 0;
    w->mesh_active = true;
}

int world_mesh_step(World *w, int max_chunks)
{
    if (w == NULL || !w->mesh_active) {
        return 0;
    }
    return world_flush_meshes(w, (float)(w->sx / 2), (float)(w->sz / 2), max_chunks);
}

void world_build_meshes(World *w)
{
    int total = 0;
    int i;
    world_mesh_begin(w);
    world_flush_meshes(w, (float)(w->sx / 2), (float)(w->sz / 2), WORLD_SLOTS);
    for (i = 0; i < WORLD_SLOTS; ++i) {
        total += w->chunk[i].indices;
    }
    mc_logf("world: meshed %d chunks, %d triangles", WORLD_SLOTS, total / 3);
}

void world_touch(World *w, int x, int y, int z)
{
    int cx = x / WORLD_CHUNK;
    int cz = z / WORLD_CHUNK;
    int dx;
    int dz;
    (void)y;
    if (x >= 0 && x < w->sx && z >= 0 && z < w->sz) {
        update_light_column(w, x, z);
    }
    /* Only the chunk that owns the edit and its eight neighbours are rebuilt.
     * Water has its own per-chunk mesh now, so this is a few milliseconds. */
    if (cx >= 0 && cz >= 0 && cx < WORLD_CX && cz < WORLD_CZ) {
        for (dz = -1; dz <= 1; ++dz) {
            for (dx = -1; dx <= 1; ++dx) {
                mark_dirty(w, cx + dx, cz + dz);
            }
        }
        world_flush_meshes(w, (float)x, (float)z, 9);
    }
}

/* ------------------------------------------------ server chunk window ----- */

void world_set_origin(World *w, int cx, int cz)
{
    if (w == NULL) {
        return;
    }
    w->origin_cx = cx;
    w->origin_cz = cz;
}

void world_clear_chunks(World *w)
{
    int i;
    if (w == NULL) {
        return;
    }
    if (w->blocks != NULL) {
        memset(w->blocks, 0, (size_t)w->sx * (size_t)w->sy * (size_t)w->sz * sizeof(BlkId));
    }
    if (w->sky != NULL) {
        memset(w->sky, 0, (size_t)w->sx * (size_t)w->sy * (size_t)w->sz);
    }
    memset(w->chunk_rev, 0, sizeof(w->chunk_rev));
    memset(w->chunk_sections, 0, sizeof(w->chunk_sections));
    memset(w->chunk_dirty, 0, sizeof(w->chunk_dirty));
    w->dirty_count = 0;
    w->mesh_active = false;
    /* Hide every mesh before the data disappears. The old code kept drawing
     * them while the world was cleared, which is exactly the "terrain from the
     * previous place flashes at the new place" bug. */
    for (i = 0; i < WORLD_SLOTS; ++i) {
        w->chunk[i].indices = 0;
        w->water[i].indices = 0;
    }
}

unsigned int world_chunk_rev(const World *w, int cx, int cz)
{
    int lx;
    int lz;
    if (w == NULL) {
        return 0;
    }
    lx = cx - w->origin_cx;
    lz = cz - w->origin_cz;
    if (lx < 0 || lz < 0 || lx >= WORLD_CX || lz >= WORLD_CZ) {
        return 0;
    }
    return w->chunk_rev[lz * WORLD_CX + lx];
}

void world_apply_chunk(World *w, int cx, int cz, const BlkId *blocks, int sections,
                       unsigned int rev)
{
    int lx = 0;
    int lz = 0;
    int slot;
    int x0;
    int z0;
    int sx;
    int sz;
    int sec;
    int old_sec;
    int clear_sec;
    int lz2;
    int y;

    if (w == NULL || w->blocks == NULL || blocks == NULL || sections <= 0) {
        return;
    }
    lx = cx - w->origin_cx;
    lz = cz - w->origin_cz;
    if (lx < 0 || lz < 0 || lx >= WORLD_CX || lz >= WORLD_CZ) {
        return;
    }
    slot = lz * WORLD_CX + lx;
    x0 = lx * WORLD_CHUNK;
    z0 = lz * WORLD_CHUNK;
    sx = w->sx;
    sz = w->sz;
    sec = sections;
    if (sec > w->sy / WORLD_CHUNK) {
        sec = w->sy / WORLD_CHUNK;
    }
    old_sec = w->chunk_sections[slot];

    /* The server owns this 16x16 column now. Clear only the height that can
     * contain old data: a brand new chunk (rev 0) sits in an area that
     * world_clear_chunks/world_shift_origin already zeroed, and an update never
     * needs more than the taller of the old/new section counts. */
    clear_sec = old_sec > sec ? old_sec : sec;
    if ((w->chunk_rev[slot] != 0 || old_sec > 0) && clear_sec > 0) {
        for (y = 0; y < clear_sec * WORLD_CHUNK && y < w->sy; ++y) {
            for (lz2 = 0; lz2 < WORLD_CHUNK; ++lz2) {
                int wz = z0 + lz2;
                memset(&w->blocks[((size_t)y * sz + wz) * sx + x0], 0,
                       WORLD_CHUNK * sizeof(BlkId));
            }
        }
    }
    /* Row copy: the chunk's section layout is (y, z, x), world layout is
     * (y, z, x) too, so every 16-block row is one 32-byte memcpy. */
    for (y = 0; y < sec * WORLD_CHUNK && y < w->sy; ++y) {
        int syi = y / WORLD_CHUNK;
        int yy = y % WORLD_CHUNK;
        for (lz2 = 0; lz2 < WORLD_CHUNK; ++lz2) {
            int wz = z0 + lz2;
            memcpy(&w->blocks[((size_t)y * sz + wz) * sx + x0],
                   &blocks[(size_t)syi * 4096 +
                           (size_t)(yy * WORLD_CHUNK + lz2) * WORLD_CHUNK],
                   WORLD_CHUNK * sizeof(BlkId));
        }
    }
    if (w->sky != NULL) {
        int lx2;
        for (lz2 = 0; lz2 < WORLD_CHUNK; ++lz2) {
            for (lx2 = 0; lx2 < WORLD_CHUNK; ++lx2) {
                update_light_column(w, x0 + lx2, z0 + lz2);
            }
        }
    }
    w->chunk_sections[slot] = (unsigned char)sec;
    w->chunk_rev[slot] = rev;
    mark_dirty(w, lx, lz);
    mark_dirty(w, lx - 1, lz);
    mark_dirty(w, lx + 1, lz);
    mark_dirty(w, lx, lz - 1);
    mark_dirty(w, lx, lz + 1);
    w->mesh_active = true;
}

static void shift_x_buf(void *buf, size_t elem, int sx, int sy, int sz, int d)
{
    int y;
    int z;
    if (buf == NULL || d == 0) {
        return;
    }
    for (y = 0; y < sy; ++y) {
        for (z = 0; z < sz; ++z) {
            unsigned char *row = (unsigned char *)buf +
                                 (((size_t)y * sz + z) * (size_t)sx * elem);
            if (d > 0) {
                memmove(row, row + (size_t)d * elem, (size_t)(sx - d) * elem);
                memset(row + (size_t)(sx - d) * elem, 0, (size_t)d * elem);
            } else {
                int ad = -d;
                memmove(row + (size_t)ad * elem, row, (size_t)(sx - ad) * elem);
                memset(row, 0, (size_t)ad * elem);
            }
        }
    }
}

static void shift_z_buf(void *buf, size_t elem, int sx, int sy, int sz, int d)
{
    int y;
    int z;
    size_t row;
    if (buf == NULL || d == 0) {
        return;
    }
    row = (size_t)sx * elem;
    for (y = 0; y < sy; ++y) {
        unsigned char *plane = (unsigned char *)buf + (size_t)y * sz * row;
        if (d > 0) {
            for (z = 0; z < sz - d; ++z) {
                memmove(plane + (size_t)z * row, plane + (size_t)(z + d) * row, row);
            }
            memset(plane + (size_t)(sz - d) * row, 0, (size_t)d * row);
        } else {
            int ad = -d;
            for (z = sz - ad - 1; z >= 0; --z) {
                memmove(plane + (size_t)(z + ad) * row, plane + (size_t)z * row, row);
            }
            memset(plane, 0, (size_t)ad * row);
        }
    }
}

static void shift_meshes(World *w, int dx, int dz)
{
    Mesh old_chunk[WORLD_SLOTS];
    Mesh old_water[WORLD_SLOTS];
    unsigned int old_rev[WORLD_SLOTS];
    unsigned char old_sections[WORLD_SLOTS];
    unsigned char old_dirty[WORLD_SLOTS];
    int ox;
    int oz;

    memcpy(old_chunk, w->chunk, sizeof(old_chunk));
    memcpy(old_water, w->water, sizeof(old_water));
    memcpy(old_rev, w->chunk_rev, sizeof(old_rev));
    memcpy(old_sections, w->chunk_sections, sizeof(old_sections));
    memcpy(old_dirty, w->chunk_dirty, sizeof(old_dirty));
    memset(w->chunk, 0, sizeof(w->chunk));
    memset(w->water, 0, sizeof(w->water));
    memset(w->chunk_rev, 0, sizeof(w->chunk_rev));
    memset(w->chunk_sections, 0, sizeof(w->chunk_sections));
    memset(w->chunk_dirty, 0, sizeof(w->chunk_dirty));
    w->dirty_count = 0;

    for (oz = 0; oz < WORLD_CZ; ++oz) {
        for (ox = 0; ox < WORLD_CX; ++ox) {
            int old_slot = oz * WORLD_CX + ox;
            int nx = ox - dx;
            int nz = oz - dz;
            if (nx >= 0 && nz >= 0 && nx < WORLD_CX && nz < WORLD_CZ) {
                int new_slot = nz * WORLD_CX + nx;
                w->chunk[new_slot] = old_chunk[old_slot];
                w->water[new_slot] = old_water[old_slot];
                w->chunk_rev[new_slot] = old_rev[old_slot];
                w->chunk_sections[new_slot] = old_sections[old_slot];
                if (old_dirty[old_slot]) {
                    w->chunk_dirty[new_slot] = 1;
                    w->dirty_count++;
                }
            } else {
                if (old_chunk[old_slot].vao != 0) {
                    glDeleteVertexArrays(1, &old_chunk[old_slot].vao);
                    glDeleteBuffers(1, &old_chunk[old_slot].vbo);
                    glDeleteBuffers(1, &old_chunk[old_slot].ibo);
                }
                if (old_water[old_slot].vao != 0) {
                    glDeleteVertexArrays(1, &old_water[old_slot].vao);
                    glDeleteBuffers(1, &old_water[old_slot].vbo);
                    glDeleteBuffers(1, &old_water[old_slot].ibo);
                }
            }
        }
    }
}

bool world_shift_origin(World *w, int cx, int cz)
{
    int dx;
    int dz;
    int adx;
    int adz;
    int lx;
    int lz;

    if (w == NULL || w->blocks == NULL) {
        return false;
    }
    dx = cx - w->origin_cx;
    dz = cz - w->origin_cz;
    if (dx == 0 && dz == 0) {
        return true;
    }
    if (dx <= -WORLD_CX || dx >= WORLD_CX || dz <= -WORLD_CZ || dz >= WORLD_CZ) {
        world_clear_chunks(w);
        w->origin_cx = cx;
        w->origin_cz = cz;
        return false;
    }
    shift_x_buf(w->blocks, sizeof(BlkId), w->sx, w->sy, w->sz, dx * WORLD_CHUNK);
    shift_z_buf(w->blocks, sizeof(BlkId), w->sx, w->sy, w->sz, dz * WORLD_CHUNK);
    if (w->sky != NULL) {
        shift_x_buf(w->sky, 1, w->sx, w->sy, w->sz, dx * WORLD_CHUNK);
        shift_z_buf(w->sky, 1, w->sx, w->sy, w->sz, dz * WORLD_CHUNK);
    }
    shift_meshes(w, dx, dz);
    w->origin_cx = cx;
    w->origin_cz = cz;
    adx = dx < 0 ? -dx : dx;
    adz = dz < 0 ? -dz : dz;
    /* Only the ring of chunks that now touches the newly exposed strip has to
     * be rebuilt: their border faces changed, everything else kept its mesh. */
    for (lz = 0; lz < WORLD_CZ; ++lz) {
        for (lx = 0; lx < WORLD_CX; ++lx) {
            bool edge = false;
            if (dx > 0 && lx >= WORLD_CX - adx - 1) {
                edge = true;
            }
            if (dx < 0 && lx <= adx) {
                edge = true;
            }
            if (dz > 0 && lz >= WORLD_CZ - adz - 1) {
                edge = true;
            }
            if (dz < 0 && lz <= adz) {
                edge = true;
            }
            if (edge) {
                mark_dirty(w, lx, lz);
            }
        }
    }
    w->mesh_active = true;
    return true;
}

void world_compute_spawn(World *w)
{
    int x;
    int z;
    int y;
    int top = -1;
    int dx;
    int dz;
    if (w == NULL || w->blocks == NULL) {
        return;
    }
    x = w->sx / 2;
    z = w->sz / 2;
    /* Use the highest column in a small neighbourhood. A single centre column
     * can sit next to a cliff/tree and drop the fallback player inside it,
     * which looks exactly like broken terrain even though rendering is fine. */
    for (dz = -2; dz <= 2; ++dz) {
        int wz = z + dz;
        if (wz < 0 || wz >= w->sz) {
            continue;
        }
        for (dx = -2; dx <= 2; ++dx) {
            int wx = x + dx;
            if (wx < 0 || wx >= w->sx) {
                continue;
            }
            for (y = w->sy - 1; y >= 0; --y) {
                if (w->blocks[((size_t)y * w->sz + wz) * w->sx + wx] != BLK_AIR) {
                    if (y > top) {
                        top = y;
                    }
                    break;
                }
            }
        }
    }
    w->spawn = vec3((float)x + 0.5f, (float)(top + 2), (float)z + 0.5f);
}

void world_draw(World *w, Mat4 view, Mat4 proj, Vec3 eye, int render_chunks, const WorldEnv *env)
{
    Mat4 vp = mat4_mul(proj, view);
    int i;
    WorldEnv fallback;

    if (env == NULL) {
        memset(&fallback, 0, sizeof(fallback));
        fallback.sun_dir = vec3(0.35f, 0.82f, 0.32f);
        fallback.sun_color = vec3(1.0f, 0.96f, 0.88f);
        fallback.sky_color = vec3(0.45f, 0.60f, 0.85f);
        fallback.ground_color = vec3(0.22f, 0.20f, 0.16f);
        fallback.fog_color = vec3(0.66f, 0.79f, 0.94f);
        fallback.sun_strength = 0.62f;
        fallback.day = 1.0f;
        fallback.fog_start = 70.0f;
        fallback.fog_end = 170.0f;
        env = &fallback;
    }

    /* Refresh the sun's depth map only when it can have changed. */
    if (g_shadow_ready && (g_shadow_dirty || vec3_dot(env->sun_dir, g_shadow_dir) < SHADOW_TURN)) {
        if (env->sun_strength > 0.02f) {
            shadow_render(w, env, render_chunks);
        }
        g_shadow_dir = env->sun_dir;
        g_shadow_dirty = false;
    }

    glUseProgram(g_prog);
    glUniformMatrix4fv(g_u_mvp, 1, GL_FALSE, vp.m);
    glUniform3f(g_u_chunk, 0.0f, 0.0f, 0.0f);
    glUniform3f(g_u_eye, eye.x, eye.y, eye.z);
    glUniform1f(g_u_fog_start, env->fog_start);
    glUniform1f(g_u_fog_end, env->fog_end);
    glUniform3f(g_u_fog_color, env->fog_color.x, env->fog_color.y, env->fog_color.z);
    glUniform1f(g_u_day, env->day);
    glUniform3f(g_u_sun_dir, env->sun_dir.x, env->sun_dir.y, env->sun_dir.z);
    glUniform3f(g_u_sun_color, env->sun_color.x, env->sun_color.y, env->sun_color.z);
    glUniform1f(g_u_sun_strength, env->sun_strength);
    glUniform3f(g_u_sky_color, env->sky_color.x, env->sky_color.y, env->sky_color.z);
    glUniform3f(g_u_ground_color, env->ground_color.x, env->ground_color.y, env->ground_color.z);
    glUniform1f(g_u_time, env->time);
    glUniform1f(g_u_exposure, g_exposure);
    glUniform1f(g_u_shade_mix, 0.22f);
    glUniform1i(g_u_tex, 0);
    glUniform1f(g_u_shadow_on, (g_shadow_ready && env->sun_strength > 0.02f) ? 1.0f : 0.0f);
    glUniform1f(g_u_shadow_texel, 1.0f / (float)SHADOW_SIZE);
    glUniform1f(g_u_debug, (float)g_debug_mode);
    glUniformMatrix4fv(g_u_light_vp, 1, GL_FALSE, g_light_vp.m);
    glUniform1i(g_u_shadow, 1);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g_shadow_tex);
    glActiveTexture(GL_TEXTURE0);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, g_tex);

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glDisable(GL_BLEND);
    {
        int pcx = (int)floorf(eye.x / 16.0f);
        int pcz = (int)floorf(eye.z / 16.0f);
        if (render_chunks < 2) {
            render_chunks = 2;
        }
        if (render_chunks > WORLD_CX) {
            render_chunks = WORLD_CX;
        }
        for (i = 0; i < WORLD_CX * WORLD_CZ; ++i) {
            int cx = i % WORLD_CX;
            int cz = i / WORLD_CX;
            int dx = cx - pcx;
            int dz = cz - pcz;
            if (dx < 0) {
                dx = -dx;
            }
            if (dz < 0) {
                dz = -dz;
            }
            if (dx > render_chunks || dz > render_chunks) {
                continue;
            }
            if (w->chunk[i].indices == 0) {
                continue;
            }
            glUniform3f(g_u_chunk, (float)(cx * WORLD_CHUNK), 0.0f,
                        (float)(cz * WORLD_CHUNK));
            glBindVertexArray(w->chunk[i].vao);
            glDrawElements(GL_TRIANGLES, w->chunk[i].indices, GL_UNSIGNED_INT, NULL);
        }
    }

    {
        int wi;
        int pcx = (int)floorf(eye.x / 16.0f);
        int pcz = (int)floorf(eye.z / 16.0f);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        for (wi = 0; wi < WORLD_SLOTS; ++wi) {
            int wcx;
            int wcz;
            int wdx;
            int wdz;
            if (w->water[wi].indices == 0) {
                continue;
            }
            wcx = wi % WORLD_CX;
            wcz = wi / WORLD_CX;
            wdx = wcx - pcx;
            wdz = wcz - pcz;
            if (wdx < 0) {
                wdx = -wdx;
            }
            if (wdz < 0) {
                wdz = -wdz;
            }
            if (wdx > render_chunks || wdz > render_chunks) {
                continue;
            }
            glUniform3f(g_u_chunk, (float)(wcx * WORLD_CHUNK), 0.0f,
                        (float)(wcz * WORLD_CHUNK));
            glBindVertexArray(w->water[wi].vao);
            glDrawElements(GL_TRIANGLES, w->water[wi].indices, GL_UNSIGNED_INT, NULL);
        }
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
}

bool world_raycast(const World *w, Vec3 origin, Vec3 dir, float reach, int *bx, int *by, int *bz,
                   int *nx, int *ny, int *nz)
{
    Vec3 d = vec3_norm(dir);
    float step = 0.02f;
    float t = 0.0f;
    int lastx = (int)floorf(origin.x);
    int lasty = (int)floorf(origin.y);
    int lastz = (int)floorf(origin.z);
    while (t < reach) {
        Vec3 p = vec3_add(origin, vec3_scale(d, t));
        int px = (int)floorf(p.x);
        int py = (int)floorf(p.y);
        int pz = (int)floorf(p.z);
        if (world_solid(w, px, py, pz)) {
            *bx = px;
            *by = py;
            *bz = pz;
            /* the face we entered through */
            if (px != lastx) {
                *nx = px > lastx ? -1 : 1;
            } else if (py != lasty) {
                *ny = py > lasty ? -1 : 1;
            } else {
                *nz = pz > lastz ? -1 : 1;
            }
            return true;
        }
        lastx = px;
        lasty = py;
        lastz = pz;
        t += step;
    }
    return false;
}

/* ------------------------------------------------------- selection outline */

static GLuint g_line_prog;
static GLint g_line_mvp;
static GLint g_line_color;
static GLuint g_line_vao;
static GLuint g_line_vbo;

static const char *LINE_VS =
    "#version 330 core\n"
    "layout(location=0) in vec3 a_pos;\n"
    "uniform mat4 u_mvp;\n"
    "void main() { gl_Position = u_mvp * vec4(a_pos, 1.0); }\n";

static const char *LINE_FS =
    "#version 330 core\n"
    "uniform vec4 u_color;\n"
    "out vec4 frag;\n"
    "void main() { frag = u_color; }\n";

static void line_init(void)
{
    GLuint vs;
    GLuint fs;
    GLint ok = 0;

    if (g_line_prog != 0) {
        return;
    }
    vs = compile(GL_VERTEX_SHADER, LINE_VS, "line-vs");
    fs = compile(GL_FRAGMENT_SHADER, LINE_FS, "line-fs");
    if (vs == 0 || fs == 0) {
        return;
    }
    g_line_prog = glCreateProgram();
    glAttachShader(g_line_prog, vs);
    glAttachShader(g_line_prog, fs);
    glLinkProgram(g_line_prog);
    glGetProgramiv(g_line_prog, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) {
        glDeleteProgram(g_line_prog);
        g_line_prog = 0;
        return;
    }
    g_line_mvp = glGetUniformLocation(g_line_prog, "u_mvp");
    g_line_color = glGetUniformLocation(g_line_prog, "u_color");
    glGenVertexArrays(1, &g_line_vao);
    glGenBuffers(1, &g_line_vbo);
    glBindVertexArray(g_line_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_line_vbo);
    glBufferData(GL_ARRAY_BUFFER, (long)(128 * 3 * sizeof(float)), NULL, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(float) * 3, (void *)0);
    glBindVertexArray(0);
}


/* 36 vertices of a unit cube, two triangles per face */
static const int BOX36[36][3] = {
    {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 0, 1}, {1, 1, 1}, {0, 1, 1},
    {1, 0, 0}, {0, 0, 0}, {0, 1, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0},
    {0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {0, 0, 0}, {0, 1, 1}, {0, 1, 0},
    {1, 0, 1}, {1, 0, 0}, {1, 1, 0}, {1, 0, 1}, {1, 1, 0}, {1, 1, 1},
    {0, 1, 1}, {1, 1, 1}, {1, 1, 0}, {0, 1, 1}, {1, 1, 0}, {0, 1, 0},
    {0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 0}, {1, 0, 1}, {0, 0, 1},
};

void world_draw_box3d(Mat4 view, Mat4 proj, Vec3 min, Vec3 max, Color col)
{
    float verts[36 * 3];
    float m[16];
    Mat4 vp = mat4_mul(proj, view);
    int i;

    line_init();
    if (g_line_prog == 0) {
        return;
    }
    for (i = 0; i < 36; ++i) {
        verts[i * 3 + 0] = BOX36[i][0] ? max.x : min.x;
        verts[i * 3 + 1] = BOX36[i][1] ? max.y : min.y;
        verts[i * 3 + 2] = BOX36[i][2] ? max.z : min.z;
    }
    for (i = 0; i < 16; ++i) {
        m[i] = vp.m[i];
    }
    glUseProgram(g_line_prog);
    glUniformMatrix4fv(g_line_mvp, 1, GL_FALSE, m);
    glUniform4f(g_line_color, 0.05f, 0.05f, 0.05f, 0.85f);
    glUniform4f(g_line_color, col.r, col.g, col.b, col.a);
    glBindVertexArray(g_line_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_line_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, (long)(36 * 3 * sizeof(float)), verts);
    glEnable(GL_DEPTH_TEST);
    glDrawArrays(GL_TRIANGLES, 0, 36);
    glBindVertexArray(0);
}

void world_draw_break(Mat4 view, Mat4 proj, int x, int y, int z, int stage)
{
    static GLuint vao;
    static GLuint vbo;
    static GLuint ibo;
    Vtx v[24];
    unsigned int idx[36];
    int layer;
    int f;
    Mat4 vp = mat4_mul(proj, view);
    const float e = 0.003f;

    if (g_prog == 0) {
        return;
    }
    if (stage < 0) {
        stage = 0;
    }
    if (stage > 9) {
        stage = 9;
    }
    {
        char name[32];
        _snprintf(name, sizeof(name), "destroy_stage_%d.png", stage);
        layer = mc_tex_layer(name);
    }
    if (getenv("MC_BREAK_DBG") != NULL) {
        static int once = 0;
        if (once < 3) {
            once++;
            mc_logf("break overlay: layer=%d stage=%d at %d %d %d", layer, stage, x, y, z);
        }
    }
    if (layer < 0) {
        return;
    }
    for (f = 0; f < 6; ++f) {
        int k;
        for (k = 0; k < 4; ++k) {
            Vtx *vv = &v[f * 4 + k];
            vv->u = (k == 0 || k == 3) ? 0.0f : 1.0f;
            vv->v = (k < 2) ? 0.0f : 1.0f;
            vv->layer = (float)layer;
            vv->shade = 1.0f;
            vv->sky = 15.0f;
            vv->ao = 1.0f;
            vv->mat = 0.0f;
            vv->nx = 0.0f;
            vv->ny = 0.0f;
            vv->nz = 0.0f;
        }
        switch (f) {
        case 0: /* +Y */
            v[f * 4 + 0].x = (float)x - e; v[f * 4 + 0].y = (float)y + 1 + e; v[f * 4 + 0].z = (float)z - e;
            v[f * 4 + 1].x = (float)x + 1 + e; v[f * 4 + 1].y = (float)y + 1 + e; v[f * 4 + 1].z = (float)z - e;
            v[f * 4 + 2].x = (float)x + 1 + e; v[f * 4 + 2].y = (float)y + 1 + e; v[f * 4 + 2].z = (float)z + 1 + e;
            v[f * 4 + 3].x = (float)x - e; v[f * 4 + 3].y = (float)y + 1 + e; v[f * 4 + 3].z = (float)z + 1 + e;
            v[f * 4 + 0].ny = v[f * 4 + 1].ny = v[f * 4 + 2].ny = v[f * 4 + 3].ny = 1.0f;
            break;
        case 1: /* -Y */
            v[f * 4 + 0].x = (float)x - e; v[f * 4 + 0].y = (float)y - e; v[f * 4 + 0].z = (float)z - e;
            v[f * 4 + 1].x = (float)x - e; v[f * 4 + 1].y = (float)y - e; v[f * 4 + 1].z = (float)z + 1 + e;
            v[f * 4 + 2].x = (float)x + 1 + e; v[f * 4 + 2].y = (float)y - e; v[f * 4 + 2].z = (float)z + 1 + e;
            v[f * 4 + 3].x = (float)x + 1 + e; v[f * 4 + 3].y = (float)y - e; v[f * 4 + 3].z = (float)z - e;
            v[f * 4 + 0].ny = v[f * 4 + 1].ny = v[f * 4 + 2].ny = v[f * 4 + 3].ny = -1.0f;
            break;
        case 2: /* +X */
            v[f * 4 + 0].x = (float)x + 1 + e; v[f * 4 + 0].y = (float)y - e; v[f * 4 + 0].z = (float)z + 1 + e;
            v[f * 4 + 1].x = (float)x + 1 + e; v[f * 4 + 1].y = (float)y - e; v[f * 4 + 1].z = (float)z - e;
            v[f * 4 + 2].x = (float)x + 1 + e; v[f * 4 + 2].y = (float)y + 1 + e; v[f * 4 + 2].z = (float)z - e;
            v[f * 4 + 3].x = (float)x + 1 + e; v[f * 4 + 3].y = (float)y + 1 + e; v[f * 4 + 3].z = (float)z + 1 + e;
            v[f * 4 + 0].nx = v[f * 4 + 1].nx = v[f * 4 + 2].nx = v[f * 4 + 3].nx = 1.0f;
            break;
        case 3: /* -X */
            v[f * 4 + 0].x = (float)x - e; v[f * 4 + 0].y = (float)y - e; v[f * 4 + 0].z = (float)z - e;
            v[f * 4 + 1].x = (float)x - e; v[f * 4 + 1].y = (float)y - e; v[f * 4 + 1].z = (float)z + 1 + e;
            v[f * 4 + 2].x = (float)x - e; v[f * 4 + 2].y = (float)y + 1 + e; v[f * 4 + 2].z = (float)z + 1 + e;
            v[f * 4 + 3].x = (float)x - e; v[f * 4 + 3].y = (float)y + 1 + e; v[f * 4 + 3].z = (float)z - e;
            v[f * 4 + 0].nx = v[f * 4 + 1].nx = v[f * 4 + 2].nx = v[f * 4 + 3].nx = -1.0f;
            break;
        case 4: /* +Z */
            v[f * 4 + 0].x = (float)x - e; v[f * 4 + 0].y = (float)y - e; v[f * 4 + 0].z = (float)z + 1 + e;
            v[f * 4 + 1].x = (float)x + 1 + e; v[f * 4 + 1].y = (float)y - e; v[f * 4 + 1].z = (float)z + 1 + e;
            v[f * 4 + 2].x = (float)x + 1 + e; v[f * 4 + 2].y = (float)y + 1 + e; v[f * 4 + 2].z = (float)z + 1 + e;
            v[f * 4 + 3].x = (float)x - e; v[f * 4 + 3].y = (float)y + 1 + e; v[f * 4 + 3].z = (float)z + 1 + e;
            v[f * 4 + 0].nz = v[f * 4 + 1].nz = v[f * 4 + 2].nz = v[f * 4 + 3].nz = 1.0f;
            break;
        default: /* -Z */
            v[f * 4 + 0].x = (float)x + 1 + e; v[f * 4 + 0].y = (float)y - e; v[f * 4 + 0].z = (float)z - e;
            v[f * 4 + 1].x = (float)x - e; v[f * 4 + 1].y = (float)y - e; v[f * 4 + 1].z = (float)z - e;
            v[f * 4 + 2].x = (float)x - e; v[f * 4 + 2].y = (float)y + 1 + e; v[f * 4 + 2].z = (float)z - e;
            v[f * 4 + 3].x = (float)x + 1 + e; v[f * 4 + 3].y = (float)y + 1 + e; v[f * 4 + 3].z = (float)z - e;
            v[f * 4 + 0].nz = v[f * 4 + 1].nz = v[f * 4 + 2].nz = v[f * 4 + 3].nz = -1.0f;
            break;
        }
        idx[f * 6 + 0] = (unsigned int)(f * 4 + 0);
        idx[f * 6 + 1] = (unsigned int)(f * 4 + 1);
        idx[f * 6 + 2] = (unsigned int)(f * 4 + 2);
        idx[f * 6 + 3] = (unsigned int)(f * 4 + 0);
        idx[f * 6 + 4] = (unsigned int)(f * 4 + 2);
        idx[f * 6 + 5] = (unsigned int)(f * 4 + 3);
    }
    if (vao == 0) {
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
        glGenBuffers(1, &ibo);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(v), NULL, GL_DYNAMIC_DRAW);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx), idx, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 3));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 5));
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 6));
        glEnableVertexAttribArray(4);
        glVertexAttribPointer(4, 3, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 7));
        glEnableVertexAttribArray(5);
        glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 10));
        glEnableVertexAttribArray(6);
        glVertexAttribPointer(6, 1, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 11));
        glEnableVertexAttribArray(7);
        glVertexAttribPointer(7, 1, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(sizeof(float) * 12));
        glBindVertexArray(0);
    }
    glUseProgram(g_prog);
    glUniformMatrix4fv(g_u_mvp, 1, GL_FALSE, vp.m);
    glUniform3f(g_u_chunk, 0.0f, 0.0f, 0.0f);
    glUniform1i(g_u_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, g_tex);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(v), v);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_INT, NULL);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
}

void world_draw_outline(Mat4 view, Mat4 proj, int x, int y, int z)
{
    static const int EDGE[24][3] = {
        {0, 0, 0}, {1, 0, 0}, {1, 0, 0}, {1, 0, 1}, {1, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 0},
        {0, 1, 0}, {1, 1, 0}, {1, 1, 0}, {1, 1, 1}, {1, 1, 1}, {0, 1, 1}, {0, 1, 1}, {0, 1, 0},
        {0, 0, 0}, {0, 1, 0}, {1, 0, 0}, {1, 1, 0}, {1, 0, 1}, {1, 1, 1}, {0, 0, 1}, {0, 1, 1},
    };
    float verts[24 * 3];
    float m[16];
    Mat4 vp = mat4_mul(proj, view);
    int i;

    line_init();
    if (g_line_prog == 0) {
        return;
    }
    for (i = 0; i < 24; ++i) {
        verts[i * 3 + 0] = (float)x + (float)EDGE[i][0] * 1.002f - 0.001f;
        verts[i * 3 + 1] = (float)y + (float)EDGE[i][1] * 1.002f - 0.001f;
        verts[i * 3 + 2] = (float)z + (float)EDGE[i][2] * 1.002f - 0.001f;
    }
    for (i = 0; i < 16; ++i) {
        m[i] = vp.m[i];
    }
    glUseProgram(g_line_prog);
    glUniformMatrix4fv(g_line_mvp, 1, GL_FALSE, m);
    glBindVertexArray(g_line_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_line_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, (long)(24 * 3 * sizeof(float)), verts);
    glDisable(GL_CULL_FACE);
    glLineWidth(2.0f);
    glDrawArrays(GL_LINES, 0, 24);
    glBindVertexArray(0);
}
