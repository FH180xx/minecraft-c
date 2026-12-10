/*
 * entitymodel.c - load .mcm model files and draw them.
 *
 * See entitymodel.h for the architecture. The file format is deliberately
 * simple: little-endian header, a flat part array, then quads with four
 * vertices (x,y,z,u,v) and a normal. The loader keeps the CPU copy so a
 * reload only needs a new scan; the VBO/IBO are uploaded lazily on the GL
 * thread the first time a model is drawn.
 */
#include "entitymodel.h"

#include "gl_loader.h"
#include "log.h"
#include "texture.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#ifndef MC_PI
#define MC_PI 3.14159265358979323846f
#endif

#define MCM_MAX_PARTS 1024
#define MCM_MAX_QUADS 65536
#define MCM_MAX_MODELS 512
#define TEX_CACHE 64

typedef struct {
    char name[32];
    int parent;
    int quad_start;
    int quad_count;
    float px, py, pz;
    float rx, ry, rz;
    float sx, sy, sz;
    unsigned char visible;
    unsigned char skip;
    unsigned char role;  /* McRole */
    unsigned char side;  /* 1 left, 2 right */
    unsigned char front; /* 1 front, 2 hind */
    unsigned char seq;   /* leg index for spiders */
} McmPart;

typedef struct {
    float v[4][5];
    float n[3];
} McmQuad;

struct McEntityModel {
    char layer[80];
    int tex_w;
    int tex_h;
    int part_count;
    int quad_count;
    McmPart *parts;
    McmQuad *quads;
    float foot_y;
    GLuint vao;
    GLuint vbo;
    GLuint ibo;
    int index_count;
    bool uploaded;
};

enum {
    ROLE_OTHER = 0,
    ROLE_HEAD,
    ROLE_BODY,
    ROLE_ARM,
    ROLE_LEG,
    ROLE_WING,
    ROLE_TAIL
};

static McEntityModel *g_models[MCM_MAX_MODELS];
static int g_model_count;

static GLuint g_prog;
static GLint g_u_mvp;
static GLint g_u_tex;
static GLint g_u_light;

typedef struct {
    char path[160];
    GLuint tex;
    bool tried;
} TexSlot;
static TexSlot g_tex[TEX_CACHE];
static int g_tex_count;

/* --------------------------------------------------------------- helpers --- */

static unsigned int rd_u32(FILE *fp)
{
    unsigned char b[4];
    if (fread(b, 1, 4, fp) != 4) {
        return 0;
    }
    return (unsigned int)b[0] | ((unsigned int)b[1] << 8) | ((unsigned int)b[2] << 16) |
           ((unsigned int)b[3] << 24);
}

static unsigned int rd_u16(FILE *fp)
{
    unsigned char b[2];
    if (fread(b, 1, 2, fp) != 2) {
        return 0;
    }
    return (unsigned int)b[0] | ((unsigned int)b[1] << 8);
}

static float rd_f32(FILE *fp)
{
    unsigned int u = rd_u32(fp);
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static bool utf8_to_wide(const char *s, WCHAR *out, int cap)
{
    return s != NULL && MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap) > 0;
}

static Mat4 mat4_scale(float x, float y, float z)
{
    Mat4 r = mat4_identity();
    r.m[0] = x;
    r.m[5] = y;
    r.m[10] = z;
    return r;
}

static Mat4 mat4_rot_x(float a)
{
    Mat4 r = mat4_identity();
    float c = cosf(a);
    float s = sinf(a);
    r.m[5] = c;
    r.m[6] = s;
    r.m[9] = -s;
    r.m[10] = c;
    return r;
}

static Mat4 mat4_rot_y(float a)
{
    Mat4 r = mat4_identity();
    float c = cosf(a);
    float s = sinf(a);
    r.m[0] = c;
    r.m[2] = -s;
    r.m[8] = s;
    r.m[10] = c;
    return r;
}

static Mat4 mat4_rot_z(float a)
{
    Mat4 r = mat4_identity();
    float c = cosf(a);
    float s = sinf(a);
    r.m[0] = c;
    r.m[1] = s;
    r.m[4] = -s;
    r.m[5] = c;
    return r;
}

/* --------------------------------------------------------------- roles ----- */

static void classify(McmPart *p)
{
    char low[32];
    size_t i;
    size_t n = strlen(p->name);
    if (n >= sizeof(low)) {
        n = sizeof(low) - 1;
    }
    for (i = 0; i < n; ++i) {
        char c = p->name[i];
        low[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    low[n] = 0;
    p->role = ROLE_OTHER;
    p->side = 0;
    p->front = 0;
    p->seq = 0;

    if (strstr(low, "head") != NULL) {
        p->role = ROLE_HEAD;
        return;
    }
    if (strstr(low, "wing") != NULL) {
        p->role = ROLE_WING;
        return;
    }
    if (strstr(low, "tail") != NULL) {
        p->role = ROLE_TAIL;
        return;
    }
    if (strstr(low, "arm") != NULL || strstr(low, "hand") != NULL) {
        p->role = ROLE_ARM;
    } else if (strstr(low, "leg") != NULL || strstr(low, "thigh") != NULL ||
               strstr(low, "foot") != NULL) {
        p->role = ROLE_LEG;
    } else if (strstr(low, "body") != NULL || strstr(low, "torso") != NULL ||
               strcmp(low, "root") == 0) {
        p->role = ROLE_BODY;
        return;
    } else {
        return;
    }
    if (strstr(low, "left") != NULL || strstr(low, "l_") == low) {
        p->side = 1;
    } else if (strstr(low, "right") != NULL || strstr(low, "r_") == low) {
        p->side = 2;
    }
    if (strstr(low, "front") != NULL) {
        p->front = 1;
    } else if (strstr(low, "hind") != NULL || strstr(low, "back") != NULL) {
        p->front = 2;
    }
    {
        const char *d = low;
        while (*d != 0 && (*d < '0' || *d > '9')) {
            ++d;
        }
        if (*d >= '0' && *d <= '9') {
            p->seq = (unsigned char)(*d - '0');
        }
    }
}

/* ---------------------------------------------------------------- load ----- */

static void free_model(McEntityModel *m)
{
    if (m == NULL) {
        return;
    }
    if (m->vao != 0) {
        glDeleteVertexArrays(1, &m->vao);
        glDeleteBuffers(1, &m->vbo);
        glDeleteBuffers(1, &m->ibo);
    }
    free(m->parts);
    free(m->quads);
    free(m);
}

static bool load_model(const char *path)
{
    FILE *fp = NULL;
    WCHAR wide[1024];
    McEntityModel *m = NULL;
    char magic[4];
    unsigned int version;
    unsigned int name_len;
    int i;

    if (!utf8_to_wide(path, wide, 1024)) {
        return false;
    }
    fp = _wfopen(wide, L"rb");
    if (fp == NULL) {
        return false;
    }
    if (fread(magic, 1, 4, fp) != 4 || memcmp(magic, "MCM1", 4) != 0) {
        fclose(fp);
        return false;
    }
    version = rd_u32(fp);
    if (version != 1) {
        fclose(fp);
        return false;
    }
    m = (McEntityModel *)calloc(1, sizeof(*m));
    if (m == NULL) {
        fclose(fp);
        return false;
    }
    m->tex_w = (int)rd_u32(fp);
    m->tex_h = (int)rd_u32(fp);
    m->part_count = (int)rd_u32(fp);
    m->quad_count = (int)rd_u32(fp);
    name_len = rd_u32(fp);
    if (m->part_count <= 0 || m->part_count > MCM_MAX_PARTS || m->quad_count < 0 ||
        m->quad_count > MCM_MAX_QUADS || name_len == 0 || name_len >= sizeof(m->layer)) {
        free(m);
        fclose(fp);
        return false;
    }
    if (fread(m->layer, 1, name_len, fp) != name_len) {
        free(m);
        fclose(fp);
        return false;
    }
    m->layer[name_len] = 0;
    m->parts = (McmPart *)calloc((size_t)m->part_count, sizeof(McmPart));
    m->quads = (McmQuad *)calloc((size_t)m->quad_count, sizeof(McmQuad));
    if (m->parts == NULL || m->quads == NULL) {
        free_model(m);
        fclose(fp);
        return false;
    }
    for (i = 0; i < m->part_count; ++i) {
        McmPart *p = &m->parts[i];
        unsigned int plen = rd_u16(fp);
        if (plen >= sizeof(p->name)) {
            plen = sizeof(p->name) - 1;
        }
        if (fread(p->name, 1, plen, fp) != plen) {
            free_model(m);
            fclose(fp);
            return false;
        }
        p->name[plen] = 0;
        p->parent = (short)rd_u16(fp);
        p->quad_start = (int)rd_u32(fp);
        p->quad_count = (int)rd_u32(fp);
        p->visible = (unsigned char)(rd_u32(fp) != 0);
        p->skip = (unsigned char)(rd_u32(fp) != 0);
        p->px = rd_f32(fp);
        p->py = rd_f32(fp);
        p->pz = rd_f32(fp);
        p->rx = rd_f32(fp);
        p->ry = rd_f32(fp);
        p->rz = rd_f32(fp);
        p->sx = rd_f32(fp);
        p->sy = rd_f32(fp);
        p->sz = rd_f32(fp);
        if (p->quad_start < 0 || p->quad_count < 0 ||
            p->quad_start + p->quad_count > m->quad_count) {
            free_model(m);
            fclose(fp);
            return false;
        }
        classify(p);
    }
    for (i = 0; i < m->quad_count; ++i) {
        McmQuad *q = &m->quads[i];
        int v;
        for (v = 0; v < 4; ++v) {
            q->v[v][0] = rd_f32(fp);
            q->v[v][1] = rd_f32(fp);
            q->v[v][2] = rd_f32(fp);
            q->v[v][3] = rd_f32(fp);
            q->v[v][4] = rd_f32(fp);
        }
        q->n[0] = rd_f32(fp);
        q->n[1] = rd_f32(fp);
        q->n[2] = rd_f32(fp);
    }
    fclose(fp);

    /* Feet: highest model-space Y (Y points down), ignoring rest rotations.
     * This keeps non-humanoids (fish, squids, bats) from floating. */
    m->foot_y = 24.0f;
    {
        float best = -1e9f;
        for (i = 0; i < m->part_count; ++i) {
            McmPart *p = &m->parts[i];
            int k;
            for (k = 0; k < p->quad_count; ++k) {
                int v;
                McmQuad *q = &m->quads[p->quad_start + k];
                for (v = 0; v < 4; ++v) {
                    float y = p->py + q->v[v][1];
                    if (y > best) {
                        best = y;
                    }
                }
            }
        }
        if (best > -100.0f && best < 128.0f) {
            m->foot_y = best;
        }
    }
    if (g_model_count >= MCM_MAX_MODELS) {
        free_model(m);
        return false;
    }
    g_models[g_model_count++] = m;
    return true;
}

bool entity_models_load(const char *dir)
{
    WCHAR pattern[1024];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    char root[700];
    char glob[700];
    int loaded = 0;

    entity_models_unload();
    if (dir == NULL || dir[0] == 0) {
        return false;
    }
    _snprintf(root, sizeof(root), "%s\\实体模型", dir);
    root[sizeof(root) - 1] = 0;
    _snprintf(glob, sizeof(glob), "%s\\*.mcm", root);
    glob[sizeof(glob) - 1] = 0;
    if (!utf8_to_wide(glob, pattern, 1024)) {
        return false;
    }
    h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        mc_logf("entity: no .mcm models under %s", root);
        return false;
    }
    do {
        char path[900];
        char name[300];
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }
        if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof(name), NULL, NULL) <=
            0) {
            continue;
        }
        _snprintf(path, sizeof(path), "%s\\%s", root, name);
        path[sizeof(path) - 1] = 0;
        if (load_model(path)) {
            loaded++;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    mc_logf("entity: loaded %d .mcm models from %s", loaded, root);
    return loaded > 0;
}

void entity_models_unload(void)
{
    int i;
    for (i = 0; i < g_model_count; ++i) {
        free_model(g_models[i]);
        g_models[i] = NULL;
    }
    g_model_count = 0;
}

int entity_models_count(void)
{
    return g_model_count;
}

McEntityModel *entity_model_find(const char *layer)
{
    int i;
    if (layer == NULL) {
        return NULL;
    }
    for (i = 0; i < g_model_count; ++i) {
        if (strcmp(g_models[i]->layer, layer) == 0) {
            return g_models[i];
        }
    }
    return NULL;
}

int entity_model_parts(const McEntityModel *m)
{
    return m != NULL ? m->part_count : 0;
}

int entity_model_quads(const McEntityModel *m)
{
    return m != NULL ? m->quad_count : 0;
}

int entity_model_tex_w(const McEntityModel *m)
{
    return m != NULL ? m->tex_w : 0;
}

int entity_model_tex_h(const McEntityModel *m)
{
    return m != NULL ? m->tex_h : 0;
}

/* ------------------------------------------------------------------ GL ----- */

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
        mc_logf("entity: %s shader error: %s", label, log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static const char *VS =
    "#version 330 core\n"
    "layout(location=0) in vec3 a_pos;\n"
    "layout(location=1) in vec2 a_uv;\n"
    "layout(location=2) in vec3 a_n;\n"
    "uniform mat4 u_mvp;\n"
    "out vec2 v_uv;\n"
    "out float v_shade;\n"
    "void main() {\n"
    "  v_uv = a_uv;\n"
    "  v_shade = 0.72 + 0.28 * abs(dot(normalize(a_n), vec3(0.35, 0.80, 0.30)));\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    "}\n";

static const char *FS =
    "#version 330 core\n"
    "in vec2 v_uv;\n"
    "in float v_shade;\n"
    "uniform sampler2D u_tex;\n"
    "out vec4 frag;\n"
    "void main() {\n"
    "  vec4 t = texture(u_tex, v_uv);\n"
    "  if (t.a < 0.10) discard;\n"
    "  frag = vec4(t.rgb * v_shade, t.a);\n"
    "}\n";

bool entity_render_init(void)
{
    GLuint vs;
    GLuint fs;
    GLint ok = 0;

    if (g_prog != 0) {
        return true;
    }
    vs = compile(GL_VERTEX_SHADER, VS, "vertex");
    fs = compile(GL_FRAGMENT_SHADER, FS, "fragment");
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
        mc_logf("entity: link error: %s", log);
        glDeleteProgram(g_prog);
        g_prog = 0;
        return false;
    }
    g_u_mvp = glGetUniformLocation(g_prog, "u_mvp");
    g_u_tex = glGetUniformLocation(g_prog, "u_tex");
    g_u_light = glGetUniformLocation(g_prog, "u_light");
    return true;
}

void entity_render_shutdown(void)
{
    int i;
    if (g_prog != 0) {
        glDeleteProgram(g_prog);
        g_prog = 0;
    }
    for (i = 0; i < g_tex_count; ++i) {
        if (g_tex[i].tex != 0) {
            glDeleteTextures(1, &g_tex[i].tex);
        }
    }
    g_tex_count = 0;
}

static bool upload_model(McEntityModel *m)
{
    float *verts;
    unsigned int *idx;
    int i;
    int vcount;

    if (m->uploaded) {
        return true;
    }
    if (m->quad_count == 0) {
        m->uploaded = true;
        return true;
    }
    vcount = m->quad_count * 4;
    verts = (float *)malloc((size_t)vcount * 8 * sizeof(float));
    idx = (unsigned int *)malloc((size_t)m->quad_count * 6 * sizeof(unsigned int));
    if (verts == NULL || idx == NULL) {
        free(verts);
        free(idx);
        return false;
    }
    for (i = 0; i < m->quad_count; ++i) {
        const McmQuad *q = &m->quads[i];
        int v;
        for (v = 0; v < 4; ++v) {
            float *d = verts + ((size_t)i * 4 + (size_t)v) * 8;
            d[0] = q->v[v][0];
            d[1] = q->v[v][1];
            d[2] = q->v[v][2];
            d[3] = q->v[v][3];
            d[4] = q->v[v][4];
            d[5] = q->n[0];
            d[6] = q->n[1];
            d[7] = q->n[2];
        }
        idx[i * 6 + 0] = (unsigned int)(i * 4 + 0);
        idx[i * 6 + 1] = (unsigned int)(i * 4 + 1);
        idx[i * 6 + 2] = (unsigned int)(i * 4 + 2);
        idx[i * 6 + 3] = (unsigned int)(i * 4 + 0);
        idx[i * 6 + 4] = (unsigned int)(i * 4 + 2);
        idx[i * 6 + 5] = (unsigned int)(i * 4 + 3);
    }
    glGenVertexArrays(1, &m->vao);
    glGenBuffers(1, &m->vbo);
    glGenBuffers(1, &m->ibo);
    glBindVertexArray(m->vao);
    glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
    glBufferData(GL_ARRAY_BUFFER, (long)((size_t)vcount * 8 * sizeof(float)), verts, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (long)((size_t)m->quad_count * 6 * sizeof(unsigned int)),
                 idx, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void *)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float),
                          (void *)(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float),
                          (void *)(5 * sizeof(float)));
    glBindVertexArray(0);
    m->index_count = m->quad_count * 6;
    m->uploaded = true;
    free(verts);
    free(idx);
    return true;
}

static GLuint entity_texture(const char *path)
{
    int i;
    int w;
    int h;
    unsigned char *px = NULL;
    GLuint tex;

    if (path == NULL || path[0] == 0) {
        return 0;
    }
    for (i = 0; i < g_tex_count; ++i) {
        if (strcmp(g_tex[i].path, path) == 0) {
            return g_tex[i].tex;
        }
    }
    if (g_tex_count >= TEX_CACHE) {
        return 0;
    }
    g_tex[g_tex_count].path[0] = 0;
    _snprintf(g_tex[g_tex_count].path, sizeof(g_tex[g_tex_count].path), "%s", path);
    g_tex[g_tex_count].path[sizeof(g_tex[g_tex_count].path) - 1] = 0;
    g_tex[g_tex_count].tried = true;
    g_tex[g_tex_count].tex = 0;
    if (tex_pack_get(path, &w, &h, &px) && px != NULL) {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        free(px);
        g_tex[g_tex_count].tex = tex;
    }
    g_tex_count++;
    return g_tex[g_tex_count - 1].tex;
}

/* -------------------------------------------------------------- animation -- */

static void part_rotation(const McmPart *p, const McEntityAnim *a, float *dx, float *dy,
                          float *dz)
{
    float swing;
    *dx = 0.0f;
    *dy = 0.0f;
    *dz = 0.0f;
    swing = sinf(a->walk) * 0.55f * a->speed;
    switch (p->role) {
    case ROLE_HEAD:
        *dx = a->head_pitch * 0.55f;
        *dy = a->head_yaw * 0.75f + sinf(a->time * 0.7f) * 0.03f;
        break;
    case ROLE_ARM:
        /* arms swing opposite to the leg on the same side */
        *dx = (p->side == 2 ? -swing : swing) * 0.85f;
        break;
    case ROLE_LEG:
        if (p->front != 0) {
            /* quadruped / bird: diagonal pairs */
            float phase = (p->front == 1 ? 0.0f : (float)MC_PI);
            float side = (p->side == 1 ? 0.0f : (float)MC_PI);
            *dx = sinf(a->walk + phase + side) * 0.55f * a->speed;
        } else if (p->seq != 0) {
            *dx = sinf(a->walk + (float)(p->seq % 2) * (float)MC_PI) * 0.45f * a->speed;
        } else {
            *dx = (p->side == 2 ? swing : -swing) * 0.85f;
        }
        break;
    case ROLE_WING:
        *dz = sinf(a->time * 9.0f + (p->side == 1 ? 0.0f : (float)MC_PI)) *
              (0.25f + 0.35f * a->speed);
        break;
    case ROLE_TAIL:
        *dy = sinf(a->time * 2.1f) * 0.18f;
        break;
    case ROLE_BODY:
        *dx = sinf(a->walk * 2.0f) * 0.015f * a->speed;
        break;
    default:
        break;
    }
}

bool entity_model_draw(McEntityModel *m, Mat4 view_proj, Vec3 feet, float yaw_deg,
                       float scale, const McEntityAnim *anim, const char *texture)
{
    Mat4 part_world[MCM_MAX_PARTS];
    Mat4 base;
    Mat4 vpbase;
    GLuint tex;
    int i;
    float yaw;
    McEntityAnim zero;

    if (m == NULL || g_prog == 0 || m->quad_count == 0) {
        return false;
    }
    if (!upload_model(m)) {
        return false;
    }
    tex = entity_texture(texture);
    if (tex == 0) {
        return false;
    }
    if (anim == NULL) {
        memset(&zero, 0, sizeof(zero));
        zero.speed = 0.0f;
        anim = &zero;
    }
    if (scale <= 0.0f) {
        scale = 1.0f;
    }
    yaw = (yaw_deg + 180.0f) * (float)MC_PI / 180.0f;

    base = mat4_translate(feet.x, feet.y, feet.z);
    base = mat4_mul(base, mat4_rot_y(yaw));
    base = mat4_mul(base, mat4_translate(0.0f, m->foot_y * scale / 16.0f, 0.0f));
    base = mat4_mul(base, mat4_scale(scale / 16.0f, -scale / 16.0f, scale / 16.0f));
    vpbase = mat4_mul(view_proj, base);

    for (i = 0; i < m->part_count; ++i) {
        const McmPart *p = &m->parts[i];
        Mat4 local;
        float dx;
        float dy;
        float dz;
        Mat4 parent = p->parent >= 0 && p->parent < i ? part_world[p->parent] : mat4_identity();

        part_rotation(p, anim, &dx, &dy, &dz);
        local = mat4_translate(p->px, p->py, p->pz);
        local = mat4_mul(local, mat4_rot_z(p->rz + dz));
        local = mat4_mul(local, mat4_rot_y(p->ry + dy));
        local = mat4_mul(local, mat4_rot_x(p->rx + dx));
        local = mat4_mul(local, mat4_scale(p->sx, p->sy, p->sz));
        part_world[i] = mat4_mul(parent, local);
    }

    glUseProgram(g_prog);
    glUniform1i(g_u_tex, 0);
    if (g_u_light >= 0) {
        glUniform3f(g_u_light, 1.0f, 1.0f, 1.0f);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glBindVertexArray(m->vao);
    for (i = 0; i < m->part_count; ++i) {
        const McmPart *p = &m->parts[i];
        Mat4 mvp;
        if (p->quad_count <= 0 || !p->visible || p->skip) {
            continue;
        }
        mvp = mat4_mul(vpbase, part_world[i]);
        glUniformMatrix4fv(g_u_mvp, 1, GL_FALSE, mvp.m);
        glDrawElements(GL_TRIANGLES, p->quad_count * 6, GL_UNSIGNED_INT,
                       (void *)((size_t)p->quad_start * 6 * sizeof(unsigned int)));
    }
    glBindVertexArray(0);
    return true;
}
