/*
 * gl_loader.h - the handful of GL 2.0+/3.3 entry points this renderer needs.
 * Loaded through wglGetProcAddress at startup; everything older (GL 1.1) is
 * linked straight from opengl32.dll.
 */
#ifndef MC_GL_LOADER_H
#define MC_GL_LOADER_H

#include <windows.h>

#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>

#include <stdbool.h>

#define MC_GL_PROC_LIST(X)                                                   \
    X(GenBuffers, PFNGLGENBUFFERSPROC)                                       \
    X(DeleteBuffers, PFNGLDELETEBUFFERSPROC)                                 \
    X(BindBuffer, PFNGLBINDBUFFERPROC)                                       \
    X(BufferData, PFNGLBUFFERDATAPROC)                 \
    X(BufferSubData, PFNGLBUFFERSUBDATAPROC)                                       \
    X(GenVertexArrays, PFNGLGENVERTEXARRAYSPROC)                             \
    X(DeleteVertexArrays, PFNGLDELETEVERTEXARRAYSPROC)                       \
    X(BindVertexArray, PFNGLBINDVERTEXARRAYPROC)                             \
    X(EnableVertexAttribArray, PFNGLENABLEVERTEXATTRIBARRAYPROC)             \
    X(VertexAttribPointer, PFNGLVERTEXATTRIBPOINTERPROC)                     \
    X(VertexAttribDivisor, PFNGLVERTEXATTRIBDIVISORPROC)                     \
    X(DrawArraysInstanced, PFNGLDRAWARRAYSINSTANCEDPROC)                     \
    X(CreateShader, PFNGLCREATESHADERPROC)                                   \
    X(ShaderSource, PFNGLSHADERSOURCEPROC)                                   \
    X(CompileShader, PFNGLCOMPILESHADERPROC)                                 \
    X(GetShaderiv, PFNGLGETSHADERIVPROC)                                     \
    X(GetShaderInfoLog, PFNGLGETSHADERINFOLOGPROC)                           \
    X(DeleteShader, PFNGLDELETESHADERPROC)                                   \
    X(CreateProgram, PFNGLCREATEPROGRAMPROC)                                 \
    X(AttachShader, PFNGLATTACHSHADERPROC)                                   \
    X(LinkProgram, PFNGLLINKPROGRAMPROC)                                     \
    X(GetProgramiv, PFNGLGETPROGRAMIVPROC)                                   \
    X(GetProgramInfoLog, PFNGLGETPROGRAMINFOLOGPROC)                         \
    X(DeleteProgram, PFNGLDELETEPROGRAMPROC)                                 \
    X(UseProgram, PFNGLUSEPROGRAMPROC)                                       \
    X(GetUniformLocation, PFNGLGETUNIFORMLOCATIONPROC)                       \
    X(Uniform1i, PFNGLUNIFORM1IPROC)                                         \
    X(Uniform1f, PFNGLUNIFORM1FPROC)                                         \
    X(Uniform2f, PFNGLUNIFORM2FPROC)                                         \
    X(Uniform4f, PFNGLUNIFORM4FPROC)                                         \
    X(ActiveTexture, PFNGLACTIVETEXTUREPROC)                                       \
    X(UniformMatrix4fv, PFNGLUNIFORMMATRIX4FVPROC)                                 \
    X(Uniform3f, PFNGLUNIFORM3FPROC)                                               \
    X(TexImage3D, PFNGLTEXIMAGE3DPROC)                                             \
    X(TexSubImage3D, PFNGLTEXSUBIMAGE3DPROC)                                       \
    X(GenerateMipmap, PFNGLGENERATEMIPMAPPROC)                                     \
    X(GenFramebuffers, PFNGLGENFRAMEBUFFERSPROC)                                   \
    X(DeleteFramebuffers, PFNGLDELETEFRAMEBUFFERSPROC)                             \
    X(BindFramebuffer, PFNGLBINDFRAMEBUFFERPROC)                                   \
    X(FramebufferTexture2D, PFNGLFRAMEBUFFERTEXTURE2DPROC)                         \
    X(CheckFramebufferStatus, PFNGLCHECKFRAMEBUFFERSTATUSPROC)

#define X(name, type) extern type glp_##name;
MC_GL_PROC_LIST(X)
#undef X

extern PFNWGLCREATECONTEXTATTRIBSARBPROC glp_wglCreateContextAttribsARB;
extern PFNWGLSWAPINTERVALEXTPROC glp_wglSwapIntervalEXT;

/* Load the 3.3 entry points. Returns false (with a message in mc_gl_err). */
bool gl_load_procs(void);

/* Compile one stage / a linked program from two sources. Both log the driver's
 * error text through mc_logf with `label` in front, and return 0 on failure. */
GLuint mc_gl_compile(GLenum type, const char *src, const char *label);
GLuint mc_gl_program(const char *vs_src, const char *fs_src, const char *label);

extern char mc_gl_err[512];

#define glGenBuffers glp_GenBuffers
#define glDeleteBuffers glp_DeleteBuffers
#define glBindBuffer glp_BindBuffer
#define glBufferData glp_BufferData
#define glBufferSubData glp_BufferSubData
#define glGenVertexArrays glp_GenVertexArrays
#define glDeleteVertexArrays glp_DeleteVertexArrays
#define glBindVertexArray glp_BindVertexArray
#define glEnableVertexAttribArray glp_EnableVertexAttribArray
#define glVertexAttribPointer glp_VertexAttribPointer
#define glVertexAttribDivisor glp_VertexAttribDivisor
#define glDrawArraysInstanced glp_DrawArraysInstanced
#define glCreateShader glp_CreateShader
#define glShaderSource glp_ShaderSource
#define glCompileShader glp_CompileShader
#define glGetShaderiv glp_GetShaderiv
#define glGetShaderInfoLog glp_GetShaderInfoLog
#define glDeleteShader glp_DeleteShader
#define glCreateProgram glp_CreateProgram
#define glAttachShader glp_AttachShader
#define glLinkProgram glp_LinkProgram
#define glGetProgramiv glp_GetProgramiv
#define glGetProgramInfoLog glp_GetProgramInfoLog
#define glDeleteProgram glp_DeleteProgram
#define glUseProgram glp_UseProgram
#define glGetUniformLocation glp_GetUniformLocation
#define glUniform1i glp_Uniform1i
#define glUniform1f glp_Uniform1f
#define glUniform2f glp_Uniform2f
#define glUniform4f glp_Uniform4f
#define glActiveTexture glp_ActiveTexture
#define glUniformMatrix4fv glp_UniformMatrix4fv
#define glUniform3f glp_Uniform3f
#define glTexImage3D glp_TexImage3D
#define glTexSubImage3D glp_TexSubImage3D
#define glGenerateMipmap glp_GenerateMipmap
#define glGenFramebuffers glp_GenFramebuffers
#define glDeleteFramebuffers glp_DeleteFramebuffers
#define glBindFramebuffer glp_BindFramebuffer
#define glFramebufferTexture2D glp_FramebufferTexture2D
#define glCheckFramebufferStatus glp_CheckFramebufferStatus

#endif /* MC_GL_LOADER_H */
