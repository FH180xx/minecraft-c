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
