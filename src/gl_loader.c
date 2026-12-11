#include "gl_loader.h"

#include "log.h"

#include <stdio.h>
#include <string.h>

#define X(name, type) type glp_##name;
MC_GL_PROC_LIST(X)
#undef X

PFNWGLCREATECONTEXTATTRIBSARBPROC glp_wglCreateContextAttribsARB = NULL;
PFNWGLSWAPINTERVALEXTPROC glp_wglSwapIntervalEXT = NULL;

char mc_gl_err[512] = {0};

static PROC gl_get_proc(const char *name)
{
    PROC p = wglGetProcAddress((LPCSTR)name);
    HMODULE mod;

    if (p != NULL && p != (PROC)0 && p != (PROC)1 && p != (PROC)2 && p != (PROC)3 &&
        p != (PROC)-1) {
        return p;
    }
    /* wglGetProcAddress only returns 2.0+ extensions; 1.2-ish entry points live
     * in opengl32.dll itself. */
    mod = GetModuleHandleA("opengl32.dll");
    if (mod == NULL) {
        return NULL;
    }
    return (PROC)GetProcAddress(mod, name);
}

bool gl_load_procs(void)
{
    bool ok = true;

#define X(name, type)                                                        \
    glp_##name = (type)gl_get_proc("gl" #name);                              \
    if (glp_##name == NULL) {                                                \
        mc_logf("GL: missing entry point gl%s", "gl" #name);                  \
        ok = false;                                                          \
    }
    MC_GL_PROC_LIST(X)
#undef X

    glp_wglCreateContextAttribsARB =
        (PFNWGLCREATECONTEXTATTRIBSARBPROC)gl_get_proc("wglCreateContextAttribsARB");
    glp_wglSwapIntervalEXT = (PFNWGLSWAPINTERVALEXTPROC)gl_get_proc("wglSwapIntervalEXT");

    if (!ok) {
        snprintf(mc_gl_err, sizeof(mc_gl_err),
                 "This GPU/driver does not expose the OpenGL 3.3 entry points the renderer "
                 "needs (see mc.log).");
    }
    return ok;
}

/* ---------------------------------------------------------------- shaders -- */

/* One compile/link path for every program in the project: the world, the
 * shadow map, the entity models and the two UI shaders all go through here, so
 * a driver's (useless) error log always ends up in mc.log with a label. */
static GLuint mc_gl_compile(GLenum type, const char *src, const char *label)
{
    GLuint sh = glCreateShader(type);
    GLint ok = 0;

    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(sh, sizeof(log), NULL, log);
        mc_logf("%s: %s shader error: %s", label,
                type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

GLuint mc_gl_program(const char *vs_src, const char *fs_src, const char *label)
{
    GLuint vs = mc_gl_compile(GL_VERTEX_SHADER, vs_src, label);
    GLuint fs = mc_gl_compile(GL_FRAGMENT_SHADER, fs_src, label);
    GLuint p;
    GLint ok = 0;

    if (vs == 0 || fs == 0) {
        if (vs != 0) {
            glDeleteShader(vs);
        }
        if (fs != 0) {
            glDeleteShader(fs);
        }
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
        glGetProgramInfoLog(p, sizeof(log), NULL, log);
        mc_logf("%s: link error: %s", label, log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}
