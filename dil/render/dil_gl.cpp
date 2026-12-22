// DIL - the graphics backend. See dil_gpu.h.
//
// One program, one vertex format, one index buffer, one texture unit. GLES 3 on
// the device and desktop GL 3.3 in the preview: the only difference is the
// shader preamble and, on Windows, that everything past OpenGL 1.1 has to be
// fetched through wglGetProcAddress because that is all opengl32.dll declares.
//
// The font atlas is a single-channel texture sampled as white with the byte as
// its alpha, which the swizzle below arranges -- core in both GLES 3.0 and
// GL 3.3. That is what lets glyphs and solid geometry share one draw call.
//
// Anything else may render either side of this in the same frame,
// so render() saves and restores every piece of state it touches.

#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_log.h"

#include <string>
#include <utility>
#include <vector>

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#if defined(__ANDROID__)
#include <GLES3/gl3.h>
#include <android/log.h>
#define DIL_GLES 1
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <GL/gl.h>
#define DIL_GLES 0
#elif defined(__linux__)
// Linux: GL and GLES both come through EGL (or GLX), and neither library is linked --
// every entry point is fetched at run time (the dlopen design),
// so a machine with no GL still starts the app. The GL/gl.h in the sysroot supplies
// the prototypes the loaded pointers are checked against.
#include <GL/gl.h>
#include <dlfcn.h>
#define DIL_GLES 0
#define DIL_GL_LOADER 1
#elif defined(__APPLE__)
// The Mac: an OpenGL 4.1 core context from NSOpenGLContext, which takes the
// same `#version 330 core` shaders. The entry points come through the loader as on Linux --
// dlsym on the OpenGL framework, which the host hands over -- so the backend changes only in
// how it is loaded. OpenGL is deprecated on the Mac and still shipped: the bring-up path and
// the fallback (decision 7).
#define GL_SILENCE_DEPRECATION 1
#if defined(DIL_IOS)
// iOS: OpenGL ES 3.0 through EAGL, the bring-up path and the fallback where there is no
// Metal device (the simulator on a Mac with no GPU). Loaded through the same table as the Mac's GL, and the same
// run-time check (`g_gles`) picks the `#version 300 es` preamble.
#include <OpenGLES/ES3/gl.h>
#include <OpenGLES/ES3/glext.h>
#else
#include <OpenGL/gl3.h>
#endif
#include <dlfcn.h>
#define DIL_GLES 0
#define DIL_GL_LOADER 1
#else
#include <GL/gl.h>
#define DIL_GLES 0
#endif

//-----------------------------------------------------------------------------
// What Windows does not declare
//-----------------------------------------------------------------------------

#if defined(_WIN32)
typedef char      GLchar;
typedef ptrdiff_t GLsizeiptr;
typedef ptrdiff_t GLintptr;
#elif defined(DIL_GL_LOADER)
// glext.h declares these when GL/gl.h pulls it in; a repeated typedef of the
// same type is fine either way.
typedef char      GLchar;
typedef ptrdiff_t GLsizeiptr;
typedef ptrdiff_t GLintptr;
#ifndef APIENTRY
#define APIENTRY
#endif
#endif

#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER                 0x8892
#define GL_ELEMENT_ARRAY_BUFFER         0x8893
#define GL_STREAM_DRAW                  0x88E0
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER              0x8B30
#define GL_VERTEX_SHADER                0x8B31
#define GL_COMPILE_STATUS               0x8B81
#define GL_LINK_STATUS                  0x8B82
#define GL_INFO_LOG_LENGTH              0x8B84
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0                     0x84C0
#endif
#ifndef GL_FUNC_ADD
#define GL_FUNC_ADD                     0x8006
#endif
#ifndef GL_MAX
#define GL_MAX                          0x8008
#endif
#ifndef GL_R8
#define GL_R8                           0x8229
#endif
#ifndef GL_RED
#define GL_RED                          0x1903
#endif
#ifndef GL_TEXTURE_SWIZZLE_R
#define GL_TEXTURE_SWIZZLE_R            0x8E42
#define GL_TEXTURE_SWIZZLE_G            0x8E43
#define GL_TEXTURE_SWIZZLE_B            0x8E44
#define GL_TEXTURE_SWIZZLE_A            0x8E45
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE                0x812F
#endif
// Framebuffer objects, for layers. Windows' GL/gl.h is OpenGL 1.1
// and declares none of this; the GLES 3 headers on the device declare all of
// it, which is what the guards are for.
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER                  0x8D40
#endif
#ifndef GL_FRAMEBUFFER_BINDING
#define GL_FRAMEBUFFER_BINDING          0x8CA6
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0            0x8CE0
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE         0x8CD5
#endif
#ifndef GL_FRAMEBUFFER_ATTACHMENT_ALPHA_SIZE
#define GL_FRAMEBUFFER_ATTACHMENT_ALPHA_SIZE 0x2215
#endif
#ifndef GL_ARRAY_BUFFER_BINDING
#define GL_ARRAY_BUFFER_BINDING         0x8894
#endif
#ifndef GL_VERTEX_ARRAY_BINDING
#define GL_VERTEX_ARRAY_BINDING         0x85B5
#endif
#ifndef GL_CURRENT_PROGRAM
#define GL_CURRENT_PROGRAM              0x8B8D
#endif
#ifndef GL_ACTIVE_TEXTURE
#define GL_ACTIVE_TEXTURE               0x84E0
#endif
#ifndef GL_BLEND_SRC_RGB
#define GL_BLEND_SRC_RGB                0x80C9
#define GL_BLEND_DST_RGB                0x80C8
#define GL_BLEND_SRC_ALPHA              0x80CB
#define GL_BLEND_DST_ALPHA              0x80CA
#define GL_BLEND_EQUATION_RGB           0x8009
#define GL_BLEND_EQUATION_ALPHA         0x883D
#endif
#ifndef GL_UNPACK_ROW_LENGTH
#define GL_UNPACK_ROW_LENGTH            0x0CF2
#endif
// A layer's stencil, for stencil-then-cover fills (dil_path_stencil.cpp).
#ifndef GL_RENDERBUFFER
#define GL_RENDERBUFFER                 0x8D41
#endif
#ifndef GL_DEPTH24_STENCIL8
#define GL_DEPTH24_STENCIL8             0x88F0
#endif
#ifndef GL_DEPTH_STENCIL_ATTACHMENT
#define GL_DEPTH_STENCIL_ATTACHMENT     0x821A
#endif
#ifndef GL_INCR_WRAP
#define GL_INCR_WRAP                    0x8507
#define GL_DECR_WRAP                    0x8508
#endif
// What render() puts back of a host's stencil state (gl_keep_host_state).
#ifndef GL_STENCIL_BACK_FUNC
#define GL_STENCIL_BACK_FUNC            0x8800
#define GL_STENCIL_BACK_FAIL            0x8801
#define GL_STENCIL_BACK_PASS_DEPTH_FAIL 0x8802
#define GL_STENCIL_BACK_PASS_DEPTH_PASS 0x8803
#endif
#ifndef GL_STENCIL_BACK_REF
#define GL_STENCIL_BACK_REF             0x8CA3
#define GL_STENCIL_BACK_VALUE_MASK      0x8CA4
#define GL_STENCIL_BACK_WRITEMASK       0x8CA5
#endif

//-----------------------------------------------------------------------------
// The entry points past OpenGL 1.1, on Windows
//-----------------------------------------------------------------------------

#if defined(_WIN32) || defined(DIL_GL_LOADER)
namespace {

typedef void   (APIENTRY* P_ActiveTexture)(GLenum);
typedef void   (APIENTRY* P_BlendEquation)(GLenum);
typedef void   (APIENTRY* P_BlendEquationSeparate)(GLenum, GLenum);
typedef void   (APIENTRY* P_BlendFuncSeparate)(GLenum, GLenum, GLenum, GLenum);
typedef void   (APIENTRY* P_GenBuffers)(GLsizei, GLuint*);
typedef void   (APIENTRY* P_BindBuffer)(GLenum, GLuint);
typedef void   (APIENTRY* P_BufferData)(GLenum, GLsizeiptr, const void*, GLenum);
typedef void   (APIENTRY* P_DeleteBuffers)(GLsizei, const GLuint*);
typedef void   (APIENTRY* P_GenVertexArrays)(GLsizei, GLuint*);
typedef void   (APIENTRY* P_BindVertexArray)(GLuint);
typedef void   (APIENTRY* P_DeleteVertexArrays)(GLsizei, const GLuint*);
typedef GLuint (APIENTRY* P_CreateShader)(GLenum);
typedef void   (APIENTRY* P_ShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*);
typedef void   (APIENTRY* P_CompileShader)(GLuint);
typedef void   (APIENTRY* P_GetShaderiv)(GLuint, GLenum, GLint*);
typedef void   (APIENTRY* P_GetShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);
typedef void   (APIENTRY* P_DeleteShader)(GLuint);
typedef GLuint (APIENTRY* P_CreateProgram)(void);
typedef void   (APIENTRY* P_AttachShader)(GLuint, GLuint);
typedef void   (APIENTRY* P_LinkProgram)(GLuint);
typedef void   (APIENTRY* P_GetProgramiv)(GLuint, GLenum, GLint*);
typedef void   (APIENTRY* P_GetProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);
typedef void   (APIENTRY* P_DeleteProgram)(GLuint);
typedef void   (APIENTRY* P_UseProgram)(GLuint);
typedef GLint  (APIENTRY* P_GetUniformLocation)(GLuint, const GLchar*);
typedef void   (APIENTRY* P_UniformMatrix4fv)(GLint, GLsizei, GLboolean, const GLfloat*);
typedef void   (APIENTRY* P_Uniform1i)(GLint, GLint);
typedef void   (APIENTRY* P_EnableVertexAttribArray)(GLuint);
typedef void   (APIENTRY* P_DisableVertexAttribArray)(GLuint);
typedef void   (APIENTRY* P_VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
// Framebuffers for layers, and the uniforms an effect sets.
typedef void   (APIENTRY* P_GenFramebuffers)(GLsizei, GLuint*);
typedef void   (APIENTRY* P_BindFramebuffer)(GLenum, GLuint);
typedef void   (APIENTRY* P_DeleteFramebuffers)(GLsizei, const GLuint*);
typedef void   (APIENTRY* P_FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef GLenum (APIENTRY* P_CheckFramebufferStatus)(GLenum);
typedef void   (APIENTRY* P_GetFramebufferAttachmentParameteriv)(GLenum, GLenum, GLenum, GLint*);
typedef void   (APIENTRY* P_Uniform1f)(GLint, GLfloat);
typedef void   (APIENTRY* P_Uniform2f)(GLint, GLfloat, GLfloat);
typedef void   (APIENTRY* P_Uniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void   (APIENTRY* P_Uniform1fv)(GLint, GLsizei, const GLfloat*);
typedef void   (APIENTRY* P_Uniform4fv)(GLint, GLsizei, const GLfloat*);
// Sampler objects and mipmaps, loaded with the rest; used only
// by a screen that asks for `smooth: false`, `mipmap` or a layer of either.
typedef void   (APIENTRY* P_GenSamplers)(GLsizei, GLuint*);
typedef void   (APIENTRY* P_DeleteSamplers)(GLsizei, const GLuint*);
typedef void   (APIENTRY* P_BindSampler)(GLuint, GLuint);
typedef void   (APIENTRY* P_SamplerParameteri)(GLuint, GLenum, GLint);
typedef void   (APIENTRY* P_GenerateMipmap)(GLenum);
typedef void   (APIENTRY* P_VertexAttrib4f)(GLuint, GLfloat, GLfloat, GLfloat, GLfloat);
// A layer's stencil (stencil-then-cover fills).
typedef void   (APIENTRY* P_GenRenderbuffers)(GLsizei, GLuint*);
typedef void   (APIENTRY* P_BindRenderbuffer)(GLenum, GLuint);
typedef void   (APIENTRY* P_RenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei);
typedef void   (APIENTRY* P_FramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint);
typedef void   (APIENTRY* P_DeleteRenderbuffers)(GLsizei, const GLuint*);
typedef void   (APIENTRY* P_StencilOpSeparate)(GLenum, GLenum, GLenum, GLenum);
typedef void   (APIENTRY* P_StencilFuncSeparate)(GLenum, GLenum, GLint, GLuint);
typedef void   (APIENTRY* P_StencilMaskSeparate)(GLenum, GLuint);

struct Entries
{
    P_ActiveTexture             ActiveTexture             = nullptr;
    P_BlendEquation             BlendEquation             = nullptr;
    P_BlendEquationSeparate     BlendEquationSeparate     = nullptr;
    P_BlendFuncSeparate         BlendFuncSeparate         = nullptr;
    P_GenBuffers                GenBuffers                = nullptr;
    P_BindBuffer                BindBuffer                = nullptr;
    P_BufferData                BufferData                = nullptr;
    P_DeleteBuffers             DeleteBuffers             = nullptr;
    P_GenVertexArrays           GenVertexArrays           = nullptr;
    P_BindVertexArray           BindVertexArray           = nullptr;
    P_DeleteVertexArrays        DeleteVertexArrays        = nullptr;
    P_CreateShader              CreateShader              = nullptr;
    P_ShaderSource              ShaderSource              = nullptr;
    P_CompileShader             CompileShader             = nullptr;
    P_GetShaderiv               GetShaderiv               = nullptr;
    P_GetShaderInfoLog          GetShaderInfoLog          = nullptr;
    P_DeleteShader              DeleteShader              = nullptr;
    P_CreateProgram             CreateProgram             = nullptr;
    P_AttachShader              AttachShader              = nullptr;
    P_LinkProgram               LinkProgram               = nullptr;
    P_GetProgramiv              GetProgramiv              = nullptr;
    P_GetProgramInfoLog         GetProgramInfoLog         = nullptr;
    P_DeleteProgram             DeleteProgram             = nullptr;
    P_UseProgram                UseProgram                = nullptr;
    P_GetUniformLocation        GetUniformLocation        = nullptr;
    P_UniformMatrix4fv          UniformMatrix4fv          = nullptr;
    P_Uniform1i                 Uniform1i                 = nullptr;
    P_EnableVertexAttribArray   EnableVertexAttribArray   = nullptr;
    P_DisableVertexAttribArray  DisableVertexAttribArray  = nullptr;
    P_VertexAttribPointer       VertexAttribPointer       = nullptr;
    P_GenFramebuffers           GenFramebuffers           = nullptr;
    P_BindFramebuffer           BindFramebuffer           = nullptr;
    P_DeleteFramebuffers        DeleteFramebuffers        = nullptr;
    P_FramebufferTexture2D      FramebufferTexture2D      = nullptr;
    P_CheckFramebufferStatus    CheckFramebufferStatus    = nullptr;
    P_GetFramebufferAttachmentParameteriv GetFramebufferAttachmentParameteriv = nullptr;
    P_Uniform1f                 Uniform1f                 = nullptr;
    P_Uniform2f                 Uniform2f                 = nullptr;
    P_Uniform4f                 Uniform4f                 = nullptr;
    P_Uniform1fv                Uniform1fv                = nullptr;
    P_Uniform4fv                Uniform4fv                = nullptr;
    P_GenSamplers               GenSamplers               = nullptr;
    P_DeleteSamplers            DeleteSamplers            = nullptr;
    P_BindSampler               BindSampler               = nullptr;
    P_SamplerParameteri         SamplerParameteri         = nullptr;
    P_GenerateMipmap            GenerateMipmap            = nullptr;
    P_VertexAttrib4f            VertexAttrib4f            = nullptr;
    P_GenRenderbuffers          GenRenderbuffers          = nullptr;
    P_BindRenderbuffer          BindRenderbuffer          = nullptr;
    P_RenderbufferStorage       RenderbufferStorage       = nullptr;
    P_FramebufferRenderbuffer   FramebufferRenderbuffer   = nullptr;
    P_DeleteRenderbuffers       DeleteRenderbuffers       = nullptr;
    P_StencilOpSeparate         StencilOpSeparate         = nullptr;
    P_StencilFuncSeparate       StencilFuncSeparate       = nullptr;
    P_StencilMaskSeparate       StencilMaskSeparate       = nullptr;
#if defined(DIL_GL_LOADER)
    // OpenGL 1.1's own functions, which Windows' opengl32.dll exports and Linux's
    // libGL / libGLESv2 do too -- but here neither is linked. Typed from the
    // prototypes in GL/gl.h, so a typo or a changed signature fails the build.
#define DIL_BASE(fn) decltype(&::gl##fn) b_##fn = nullptr;
    DIL_BASE(BindTexture) DIL_BASE(Clear) DIL_BASE(ClearColor) DIL_BASE(DeleteTextures)
    DIL_BASE(Disable) DIL_BASE(DrawArrays) DIL_BASE(DrawElements) DIL_BASE(Enable)
    DIL_BASE(GenTextures) DIL_BASE(GetIntegerv) DIL_BASE(IsEnabled) DIL_BASE(PixelStorei)
    DIL_BASE(ReadPixels) DIL_BASE(Scissor) DIL_BASE(TexImage2D) DIL_BASE(TexParameteri)
    DIL_BASE(TexSubImage2D) DIL_BASE(Viewport) DIL_BASE(GetString)
    DIL_BASE(StencilFunc) DIL_BASE(StencilOp) DIL_BASE(StencilMask) DIL_BASE(ColorMask)
    DIL_BASE(ClearStencil) DIL_BASE(CopyTexImage2D) DIL_BASE(CopyTexSubImage2D)
#undef DIL_BASE
#endif
    bool loaded = false;
};

Entries& gl_entries()
{
    static Entries e;
    return e;
}

#if defined(DIL_GL_LOADER)
void* (*g_get_proc)(const char*) = nullptr;
bool g_gles = false;   // the context is OpenGL ES, whatever the build; set by load_entries()

void* gl_proc(const char* name)
{
    void* p = nullptr;
    if (g_get_proc)
        p = g_get_proc(name);
    if (p)
        return p;
    // The host did not give a loader (or it does not know this name, as eglGetProcAddress
    // does not for 1.1 functions before EGL 1.5): look in the libraries themselves.
    static void* libs[3] = { nullptr, nullptr, nullptr };
    static bool  tried = false;
    if (!tried)
    {
        tried = true;
#if defined(__APPLE__) && defined(DIL_IOS)
        libs[0] = ::dlopen("/System/Library/Frameworks/OpenGLES.framework/OpenGLES", RTLD_LAZY | RTLD_LOCAL);
#elif defined(__APPLE__)
        libs[0] = ::dlopen("/System/Library/Frameworks/OpenGL.framework/OpenGL", RTLD_LAZY | RTLD_LOCAL);
#else
        libs[0] = ::dlopen("libGL.so.1", RTLD_LAZY | RTLD_LOCAL);
        libs[1] = ::dlopen("libGLESv2.so.2", RTLD_LAZY | RTLD_LOCAL);
        libs[2] = ::dlopen("libOpenGL.so.0", RTLD_LAZY | RTLD_LOCAL);
#endif
    }
    for (void* l : libs)
        if (l && (p = ::dlsym(l, name)))
            return p;
    return nullptr;
}
#else
void* gl_proc(const char* name)
{
    void* p = (void*)::wglGetProcAddress(name);
    if (p == nullptr || p == (void*)1 || p == (void*)2 || p == (void*)3 ||
        p == (void*)-1)
    {
        // The 1.1 entry points live in the DLL rather than behind the ICD.
        static HMODULE dll = ::LoadLibraryA("opengl32.dll");
        p = dll ? (void*)::GetProcAddress(dll, name) : nullptr;
    }
    return p;
}
#endif

bool load_entries()
{
    Entries& e = gl_entries();
    if (e.loaded)
        return true;

#define DIL_LOAD(fn)                                                    \
    e.fn = (P_##fn)gl_proc("gl" #fn);                                   \
    if (!e.fn) { ::dil::log_error("dil", "no gl" #fn); return false; }

    DIL_LOAD(ActiveTexture)
    DIL_LOAD(BlendEquation)
    DIL_LOAD(BlendEquationSeparate)
    DIL_LOAD(BlendFuncSeparate)
    DIL_LOAD(GenBuffers)
    DIL_LOAD(BindBuffer)
    DIL_LOAD(BufferData)
    DIL_LOAD(DeleteBuffers)
    DIL_LOAD(GenVertexArrays)
    DIL_LOAD(BindVertexArray)
    DIL_LOAD(DeleteVertexArrays)
    DIL_LOAD(CreateShader)
    DIL_LOAD(ShaderSource)
    DIL_LOAD(CompileShader)
    DIL_LOAD(GetShaderiv)
    DIL_LOAD(GetShaderInfoLog)
    DIL_LOAD(DeleteShader)
    DIL_LOAD(CreateProgram)
    DIL_LOAD(AttachShader)
    DIL_LOAD(LinkProgram)
    DIL_LOAD(GetProgramiv)
    DIL_LOAD(GetProgramInfoLog)
    DIL_LOAD(DeleteProgram)
    DIL_LOAD(UseProgram)
    DIL_LOAD(GetUniformLocation)
    DIL_LOAD(UniformMatrix4fv)
    DIL_LOAD(Uniform1i)
    DIL_LOAD(EnableVertexAttribArray)
    DIL_LOAD(DisableVertexAttribArray)
    DIL_LOAD(VertexAttribPointer)
    DIL_LOAD(GenFramebuffers)
    DIL_LOAD(BindFramebuffer)
    DIL_LOAD(DeleteFramebuffers)
    DIL_LOAD(FramebufferTexture2D)
    DIL_LOAD(CheckFramebufferStatus)
    DIL_LOAD(GetFramebufferAttachmentParameteriv)
    DIL_LOAD(Uniform1f)
    DIL_LOAD(Uniform2f)
    DIL_LOAD(Uniform4f)
    DIL_LOAD(Uniform1fv)
    DIL_LOAD(Uniform4fv)
    DIL_LOAD(GenSamplers)
    DIL_LOAD(DeleteSamplers)
    DIL_LOAD(BindSampler)
    DIL_LOAD(SamplerParameteri)
    DIL_LOAD(GenerateMipmap)
    DIL_LOAD(VertexAttrib4f)
    DIL_LOAD(GenRenderbuffers)
    DIL_LOAD(BindRenderbuffer)
    DIL_LOAD(RenderbufferStorage)
    DIL_LOAD(FramebufferRenderbuffer)
    DIL_LOAD(DeleteRenderbuffers)
    DIL_LOAD(StencilOpSeparate)
    DIL_LOAD(StencilFuncSeparate)
    DIL_LOAD(StencilMaskSeparate)
#undef DIL_LOAD

#if defined(DIL_GL_LOADER)
#define DIL_LOAD_BASE(fn)                                               \
    e.b_##fn = (decltype(e.b_##fn))gl_proc("gl" #fn);                   \
    if (!e.b_##fn) { ::dil::log_error("dil", "no gl" #fn); return false; }
    DIL_LOAD_BASE(BindTexture) DIL_LOAD_BASE(Clear) DIL_LOAD_BASE(ClearColor)
    DIL_LOAD_BASE(DeleteTextures) DIL_LOAD_BASE(Disable) DIL_LOAD_BASE(DrawArrays)
    DIL_LOAD_BASE(DrawElements) DIL_LOAD_BASE(Enable) DIL_LOAD_BASE(GenTextures)
    DIL_LOAD_BASE(GetIntegerv) DIL_LOAD_BASE(IsEnabled) DIL_LOAD_BASE(PixelStorei)
    DIL_LOAD_BASE(ReadPixels) DIL_LOAD_BASE(Scissor) DIL_LOAD_BASE(TexImage2D)
    DIL_LOAD_BASE(TexParameteri) DIL_LOAD_BASE(TexSubImage2D) DIL_LOAD_BASE(Viewport)
    DIL_LOAD_BASE(GetString)
    DIL_LOAD_BASE(StencilFunc) DIL_LOAD_BASE(StencilOp) DIL_LOAD_BASE(StencilMask)
    DIL_LOAD_BASE(ColorMask) DIL_LOAD_BASE(ClearStencil)
    DIL_LOAD_BASE(CopyTexImage2D) DIL_LOAD_BASE(CopyTexSubImage2D)
#undef DIL_LOAD_BASE
    {
        const char* v = (const char*)e.b_GetString(GL_VERSION);
        g_gles = v && strncmp(v, "OpenGL ES", 9) == 0;
    }
#endif

    e.loaded = true;
    return true;
}

} // namespace

#define GLX(fn) gl_entries().fn
#if defined(DIL_GL_LOADER)
// From here on the 1.1 calls go through the table.
#define glBindTexture(...)    gl_entries().b_BindTexture(__VA_ARGS__)
#define glClear(...)          gl_entries().b_Clear(__VA_ARGS__)
#define glClearColor(...)     gl_entries().b_ClearColor(__VA_ARGS__)
#define glDeleteTextures(...) gl_entries().b_DeleteTextures(__VA_ARGS__)
#define glDisable(...)        gl_entries().b_Disable(__VA_ARGS__)
#define glDrawArrays(...)     gl_entries().b_DrawArrays(__VA_ARGS__)
#define glDrawElements(...)   gl_entries().b_DrawElements(__VA_ARGS__)
#define glEnable(...)         gl_entries().b_Enable(__VA_ARGS__)
#define glGenTextures(...)    gl_entries().b_GenTextures(__VA_ARGS__)
#define glGetIntegerv(...)    gl_entries().b_GetIntegerv(__VA_ARGS__)
#define glIsEnabled(...)      gl_entries().b_IsEnabled(__VA_ARGS__)
#define glPixelStorei(...)    gl_entries().b_PixelStorei(__VA_ARGS__)
#define glReadPixels(...)     gl_entries().b_ReadPixels(__VA_ARGS__)
#define glScissor(...)        gl_entries().b_Scissor(__VA_ARGS__)
#define glTexImage2D(...)     gl_entries().b_TexImage2D(__VA_ARGS__)
#define glTexParameteri(...)  gl_entries().b_TexParameteri(__VA_ARGS__)
#define glTexSubImage2D(...)  gl_entries().b_TexSubImage2D(__VA_ARGS__)
#define glCopyTexImage2D(...) gl_entries().b_CopyTexImage2D(__VA_ARGS__)
#define glCopyTexSubImage2D(...) gl_entries().b_CopyTexSubImage2D(__VA_ARGS__)
#define glViewport(...)       gl_entries().b_Viewport(__VA_ARGS__)
#define glStencilFunc(...)    gl_entries().b_StencilFunc(__VA_ARGS__)
#define glStencilOp(...)      gl_entries().b_StencilOp(__VA_ARGS__)
#define glStencilMask(...)    gl_entries().b_StencilMask(__VA_ARGS__)
#define glColorMask(...)      gl_entries().b_ColorMask(__VA_ARGS__)
#define glClearStencil(...)   gl_entries().b_ClearStencil(__VA_ARGS__)
#endif
#else
#define GLX(fn) gl##fn
inline bool load_entries() { return true; }
#endif

#if defined(DIL_GL_LOADER)
namespace dil {
namespace gpu {
// The window system's eglGetProcAddress (or glXGetProcAddress): the host hands it over
// once the context is current, before init().
void set_gl_loader(void* (*get_proc)(const char*)) { g_get_proc = get_proc; }

// What the host does around render(): the viewport and the clear before it, the read-back after it
// (the Windows host does these in dil_win32_surface.cpp with the GL it links).
bool gl_begin(int w, int h, float r, float g, float b, float a)
{
    if (!load_entries())
        return false;
    glViewport(0, 0, w, h);
    glClearColor(r, g, b, a);
    glClear(GL_COLOR_BUFFER_BIT);
    return true;
}

bool gl_begin_partial(int w, int h, float r, float g, float b, float a, int x, int y, int cw, int ch)
{
    if (!load_entries())
        return false;
    glViewport(0, 0, w, h);
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, y, cw, ch);
    glClearColor(r, g, b, a);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    return true;
}

// The framebuffer's w x h at (x, y) from the top-left, as RGB rows top to bottom.
bool gl_read_rgb(int fb_h, int x, int y, int w, int h, std::vector<uint8_t>& rgb)
{
    if (!load_entries() || w <= 0 || h <= 0)
        return false;
    std::vector<uint8_t> bottom_up((size_t)w * (size_t)h * 3);
    GLint pack = 4;   // the host's, put back afterwards
    glGetIntegerv(GL_PACK_ALIGNMENT, &pack);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    if (g_gles)
    {
        // OpenGL ES only guarantees RGBA / UNSIGNED_BYTE for glReadPixels (iOS's EAGL gives nothing for RGB): read that and drop
        // the alpha.
        std::vector<uint8_t> rgba((size_t)w * (size_t)h * 4);
        glReadPixels(x, fb_h - y - h, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        for (size_t i = 0, n = (size_t)w * (size_t)h; i < n; ++i)
        {
            bottom_up[i * 3 + 0] = rgba[i * 4 + 0];
            bottom_up[i * 3 + 1] = rgba[i * 4 + 1];
            bottom_up[i * 3 + 2] = rgba[i * 4 + 2];
        }
    }
    else
        glReadPixels(x, fb_h - y - h, w, h, GL_RGB, GL_UNSIGNED_BYTE, bottom_up.data());
    glPixelStorei(GL_PACK_ALIGNMENT, pack);
    rgb.resize(bottom_up.size());
    for (int r = 0; r < h; ++r)
        memcpy(&rgb[(size_t)r * (size_t)w * 3], &bottom_up[(size_t)(h - 1 - r) * (size_t)w * 3], (size_t)w * 3);
    return true;
}
} // namespace gpu
} // namespace dil
#endif

namespace dil {
namespace gpu {

namespace {

void complain(const char* what, const char* detail)
{
    ::dil::log_error("dil", "%s: %s", what, detail);
}

// One compiled effect: the program and where its uniforms are.
struct Program
{
    GLuint prog     = 0;
    GLint  u_proj   = -1;
    GLint  u_tex    = -1;
    GLint  u_step   = -1;
    GLint  u_radius = -1;
    GLint  u_amount = -1;
    GLint  u_color  = -1;
    GLint  u_offset = -1;
    GLint  u_u      = -1;   // the custom shader's eight numbers
    GLint  u_p      = -1;   // a variant's uP[4]
    GLint  u_tex1   = -1;   // a variant's second texture (the backdrop, G4b); a ShaderEffect's first own
    GLint  u_tex2   = -1;   // a ShaderEffect's own samplers 2 and 3
    GLint  u_tex3   = -1;
    GLint  u_mat    = -1;   // a ShaderEffect's vertex stage's dil_Matrix
};

// A texture a layer was drawn into. Kept between frames and handed out by size:
// a screen's layers are the same size every frame, so after the first one this
// allocates nothing.
struct Target
{
    GLuint tex = 0;
    GLuint fbo = 0;
    GLuint stencil = 0;    // a renderbuffer, attached the first time a pass needs one (DrawPass::stencil)
    int    w = 0, h = 0;
    bool   busy = false;   // taken by a pass this frame
    bool   held = false;   // holds a cached layer between frames
    int    idle = 0;       // frames since it was last either
};

// What a layer came to last frame. Keyed by the pass's place in the frame --
// the n-th layer drawn -- which stays put while the tree does, and carries a
// hash of everything that decides the result: the vertices drawn into it, the
// layers drawn into those, and the effect applied on the way back. The same
// hash two frames running means the same pixels, so the texture is reused and
// neither the layer nor its effect is drawn again.
// What is kept of a layer between frames, matched by what drew it
// (dil_draw.h's match_layers(), P11).
using CachedLayer = CachedLayerSlot;

struct Backend
{
    GLuint program = 0;
    GLint  u_proj  = -1;
    GLint  u_tex   = -1;
    GLuint vbo     = 0;
    GLuint ibo     = 0;
    GLuint vao     = 0;
    GLuint white   = 0;    // what a command with no texture samples

    // The built-in effects, indexed by EffectKind, and whatever
    // ShaderEffects the frame asked for, keyed by their source.
    Program                                effects[7];
    std::vector<std::pair<std::string, Program>> custom;
    // ShaderEffects with a vertex stage of their own, keyed by
    // both texts.
    std::vector<std::pair<std::string, Program>> custom_vs;

    // The backdrop copy a blend mode reads: grown, never shrunk.
    // The screen's is a texture of its own, made at each copy in whatever
    // format the window has -- GL ES copies only between matching formats.
    GLuint backdrop = 0;
    int    backdrop_w = 0, backdrop_h = 0;
    GLuint backdrop_screen = 0;

    // Sampler objects for Sampler::Nearest and Sampler::Mipmap,
    // made the first time a command asks; Linear is the textures' own.
    GLuint samplers[3] = { 0, 0, 0 };

    // The shader variants, compiled the first time a command asks
    // for one: `tried` so a variant that will not compile is not retried.
    Program variants[(int)Variant::Count];
    bool    variant_tried[(int)Variant::Count] = {};

    std::vector<Target>      targets;
    std::vector<CachedLayer> cache;   // indexed by pass number
    GLuint              fx_vbo = 0;   // the quad an effect pass is drawn with
    GLuint              fx_vao = 0;

    int  gen   = 1;
    bool ready = false;
};

Backend& be()
{
    static Backend b;
    return b;
}

const char* kVertexBody =
    "uniform mat4 uProj;\n"
    "layout(location = 0) in vec2 aPos;\n"
    "layout(location = 1) in vec2 aUV;\n"
    "layout(location = 2) in vec4 aCol;\n"
    "out highp vec2 vUV;\n"
    "out lowp  vec4 vCol;\n"
    "void main()\n"
    "{\n"
    "    vUV = aUV;\n"
    "    vCol = aCol;\n"
    "    gl_Position = uProj * vec4(aPos, 0.0, 1.0);\n"
    "}\n";

// Every colour leaves the fragment shader premultiplied, and blending is
// ONE, ONE_MINUS_SRC_ALPHA. It matters for layers: a layer drawn onto
// transparent black ends up premultiplied whatever the blend says, so drawing
// it back, blurring it and sampling it between texels are only right if
// everything treats it that way. That is usual, and a ShaderEffect's
// `source` is premultiplied there too.
//
// The vertex colour arrives premultiplied (DrawList::prim_vtx):
// interpolated that way, a gradient to transparent fades rather than greys.
// So does every texture -- a picture premultiplied as it is uploaded, the
// atlas read as (r, r, r, r), a layer as it was drawn -- because one filtered
// straight and premultiplied afterwards greys every edge of a picture that
// meets transparent black.
const char* kFragmentBody =
    "uniform sampler2D uTex;\n"
    "in highp vec2 vUV;\n"
    "in lowp  vec4 vCol;\n"
    "out lowp vec4 fColor;\n"
    "void main()\n"
    "{\n"
    "    fColor = vCol * texture(uTex, vUV);\n"
    "}\n";

//-- the effects -------------------------------------------------------------
//
// Every one is a fragment shader over a layer's texture, sharing the vertex
// shader above and the uniforms below. Input and output are premultiplied: a
// blur is then a plain weighted average with no dark fringe at the edges, and
// the colour effects undo the premultiplication, work, and redo it.
//
//   uTex      the layer
//   uStep     one step of a blur, as a fraction of the texture it reads
//   uRadius   how many steps the blur reaches
//   uAmount   brightness, contrast, or how much of the colorize hue
//   uColor    the shadow's or the colorize's colour, straight
//   uOffset   where the shadow falls, as a fraction of the texture

const char* kEffectUniforms =
    "uniform sampler2D uTex;\n"
    "uniform highp vec2  uStep;\n"
    "uniform highp float uRadius;\n"
    "uniform highp float uAmount;\n"
    "uniform lowp  vec4  uColor;\n"
    "uniform highp vec2  uOffset;\n"
    "in highp vec2 vUV;\n"
    "in lowp  vec4 vCol;\n"
    "out lowp vec4 fColor;\n"
    "lowp vec3 straight(lowp vec4 p) { return p.a > 0.0001 ? p.rgb / p.a : vec3(0.0); }\n";

// A Gaussian along one axis, walked outwards from the centre in pairs and
// stopped at three sigma (kBlurReach radii). Bounded, so it compiles
// everywhere; the backend runs wide blurs at half resolution, which keeps them
// under the bound.
const char* kBlurBody =
    "const int kMax = 24;\n"
    "void main()\n"
    "{\n"
    "    highp float r   = max(uRadius, 0.0);\n"
    "    highp float s   = max(r * 0.5, 0.5);\n"
    "    highp float inv = 1.0 / (2.0 * s * s);\n"
    "    highp vec4  sum  = texture(uTex, vUV);\n"
    "    highp float wsum = 1.0;\n"
    "    for (int i = 1; i <= kMax; ++i)\n"
    "    {\n"
    "        highp float d = float(i);\n"
    "        if (d > r * 1.5) break;\n"
    "        highp float w = exp(-d * d * inv);\n"
    "        sum  += (texture(uTex, vUV + uStep * d) + texture(uTex, vUV - uStep * d)) * w;\n"
    "        wsum += 2.0 * w;\n"
    "    }\n"
    "    fColor = vCol * (sum / wsum);\n"
    "}\n";

// The shadow alone: the blurred alpha, shifted to where the shadow falls, in
// the shadow's colour. The layer itself is composited over it afterwards.
const char* kShadowBody =
    "void main()\n"
    "{\n"
    "    highp float a = texture(uTex, vUV - uOffset).a * uColor.a;\n"
    "    fColor = vCol * vec4(uColor.rgb * a, a);\n"
    "}\n";

// What a ShaderEffect's own source is wrapped in. Its fragment source names
// `source` for the layer and `dil_TexCoord0` for the coordinate,
// and `u0` to `u7` for its numbers. What it reads is premultiplied
// and what it writes is expected to be.
// Sixteen floats as four vec4s: u0..u7 are the first eight, and
// a shader's own uniforms are laid out after them. dilc's regenerated text
// (glsl::glsl_to_gles) names all of it by what is DECLARED here -- vUV, uTex,
// uTex1..3, uU[k].x -- so the #defines below only serve a text dilc did not
// write; nothing in a regenerated one spells a #defined name except
// dil_Opacity (dilc review 2026-10-19).
const char* kCustomPrelude =
    "uniform sampler2D uTex;\n"
    "uniform sampler2D uTex1;\n"
    "uniform sampler2D uTex2;\n"
    "uniform sampler2D uTex3;\n"
    "uniform highp vec4 uU[4];\n"
    "in highp vec2 vUV;\n"
    "in lowp  vec4 vCol;\n"
    "out lowp vec4 fColor;\n"
    "#define source uTex\n"
    "#define dil_TexCoord0 vUV\n"
    // The effect pass draws at full strength; the item's opacity is applied
    // where the layer is drawn back, as on every other backend.
    "#define dil_Opacity (1.0)\n"
    "#define u0 (uU[0].x)\n"
    "#define u1 (uU[0].y)\n"
    "#define u2 (uU[0].z)\n"
    "#define u3 (uU[0].w)\n"
    "#define u4 (uU[1].x)\n"
    "#define u5 (uU[1].y)\n"
    "#define u6 (uU[1].z)\n"
    "#define u7 (uU[1].w)\n";

// What a variant's body (VariantShader::glsl) is compiled after: the main
// shader's interface and the variant's 64 bytes of parameters. A body names
// them uP0 to uP3: the GLSL subset dilc translates for the other backends has
// no arrays, and there they are four vec4s in a row, the same bytes.
const char* kVariantPrelude =
    "uniform sampler2D uTex;\n"
    "uniform highp vec4 uP[4];\n"
    "#define uP0 uP[0]\n"
    "#define uP1 uP[1]\n"
    "#define uP2 uP[2]\n"
    "#define uP3 uP[3]\n"
    "uniform sampler2D uTex1;\n"
    "in highp vec2 vUV;\n"
    "in lowp  vec4 vCol;\n"
    "out lowp vec4 fColor;\n";

#if DIL_GLES
const char* kPreamble = "#version 300 es\nprecision highp float;\n";
#elif defined(DIL_GL_LOADER)
// Desktop GL 3.3 core or GLES 3, whichever the host's context turned out to be.
const char* kPreambleGL   = "#version 330 core\n";
const char* kPreambleGLES = "#version 300 es\nprecision highp float;\n";
const char* preamble() { return g_gles ? kPreambleGLES : kPreambleGL; }
#define kPreamble preamble()
#else
// GLSL 3.30 accepts the ES precision qualifiers and ignores them, so one pair
// of shader bodies serves both.
const char* kPreamble = "#version 330 core\n";
#endif

GLuint compile(GLenum kind, const char* body)
{
    const GLchar* src[2] = { kPreamble, body };
    const GLuint  sh     = GLX(CreateShader)(kind);
    GLX(ShaderSource)(sh, 2, src, nullptr);
    GLX(CompileShader)(sh);

    GLint ok = 0;
    GLX(GetShaderiv)(sh, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[1024] = { 0 };
        GLX(GetShaderInfoLog)(sh, (GLsizei)sizeof(log) - 1, nullptr, log);
        complain(kind == GL_VERTEX_SHADER ? "vertex shader" : "fragment shader", log);
        GLX(DeleteShader)(sh);
        return 0;
    }
    return sh;
}

// Links the shared vertex shader with a fragment body and finds the uniforms.
// A failure is reported once and leaves the program at 0, which the renderer
// reads as "draw it without the effect" rather than "draw nothing".
bool build_program(Program& out, const char* fragment_body, const char* what, const char* vertex_body = nullptr)
{
    const GLuint vs = compile(GL_VERTEX_SHADER, vertex_body ? vertex_body : kVertexBody);
    const GLuint fs = vs ? compile(GL_FRAGMENT_SHADER, fragment_body) : 0;
    if (!vs || !fs)
    {
        if (vs) GLX(DeleteShader)(vs);
        if (fs) GLX(DeleteShader)(fs);
        return false;
    }

    const GLuint p = GLX(CreateProgram)();
    GLX(AttachShader)(p, vs);
    GLX(AttachShader)(p, fs);
    GLX(LinkProgram)(p);
    GLX(DeleteShader)(vs);
    GLX(DeleteShader)(fs);

    GLint ok = 0;
    GLX(GetProgramiv)(p, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        char log[1024] = { 0 };
        GLX(GetProgramInfoLog)(p, (GLsizei)sizeof(log) - 1, nullptr, log);
        complain(what, log);
        GLX(DeleteProgram)(p);
        return false;
    }

    out.prog     = p;
    out.u_proj   = GLX(GetUniformLocation)(p, "uProj");
    out.u_tex    = GLX(GetUniformLocation)(p, "uTex");
    out.u_step   = GLX(GetUniformLocation)(p, "uStep");
    out.u_radius = GLX(GetUniformLocation)(p, "uRadius");
    out.u_amount = GLX(GetUniformLocation)(p, "uAmount");
    out.u_color  = GLX(GetUniformLocation)(p, "uColor");
    out.u_offset = GLX(GetUniformLocation)(p, "uOffset");
    out.u_u      = GLX(GetUniformLocation)(p, "uU");
    out.u_p      = GLX(GetUniformLocation)(p, "uP");
    out.u_tex1   = GLX(GetUniformLocation)(p, "uTex1");
    out.u_tex2   = GLX(GetUniformLocation)(p, "uTex2");
    out.u_tex3   = GLX(GetUniformLocation)(p, "uTex3");
    out.u_mat    = GLX(GetUniformLocation)(p, "dil_Matrix");
    return true;
}

std::string with_uniforms(const char* body)
{
    return std::string(kEffectUniforms) + body;
}

// The built-in effects, compiled the first time one is asked for rather than at
// startup: a screen with no effect on it pays for none of them.
Program* effect_program(EffectKind k)
{
    Backend& b = be();
    const int i = (int)k;
    if (i <= 0 || i >= 7)
        return nullptr;
    Program& p = b.effects[i];
    if (p.prog)
        return &p;
    if (p.u_proj == -2)
        return nullptr;   // tried, and it would not compile: not again this context

    const char* body = nullptr;
    const char* what = "effect";
    switch (k)
    {
    case EffectKind::Blur:       body = kBlurBody;       what = "blur";       break;
    case EffectKind::Shadow:     body = kShadowBody;     what = "shadow";     break;
    default: return nullptr;   // Custom goes through custom_program()
    }

    const std::string src = with_uniforms(body);
    if (!build_program(p, src.c_str(), what))
    {
        p.prog = 0;
        // Marked as tried: a shader that will not compile must not be
        // recompiled every frame.
        p.u_proj = -2;
        return nullptr;
    }
    return &p;
}

// What a ShaderEffect's vertex stage is compiled inside: the
// vertex as the main program takes it, dil_Vertex and dil_MultiTexCoord0 filled
// in before the stage's own main() -- renamed, and run from ours -- and its
// numbers on the same four vec4s as the fragment's.
const char* kCustomVertexPrelude =
    "uniform highp mat4 dil_Matrix;\n"
    "uniform highp vec4 uU[4];\n"
    "layout(location = 0) in vec2 aPos;\n"
    "layout(location = 1) in vec2 aUV;\n"
    "layout(location = 2) in vec4 aCol;\n"
    "out highp vec2 vUV;\n"
    "out lowp  vec4 vCol;\n"
    "#define dil_TexCoord0 vUV\n"
    "#define dil_Opacity (1.0)\n"
    "#define u0 (uU[0].x)\n"
    "#define u1 (uU[0].y)\n"
    "#define u2 (uU[0].z)\n"
    "#define u3 (uU[0].w)\n"
    "#define u4 (uU[1].x)\n"
    "#define u5 (uU[1].y)\n"
    "#define u6 (uU[1].z)\n"
    "#define u7 (uU[1].w)\n"
    "highp vec4 dil_Vertex;\n"
    "highp vec2 dil_MultiTexCoord0;\n"
    "#define main dil_user_main\n";
const char* kCustomVertexTail =
    "\n#undef main\n"
    "void main()\n"
    "{\n"
    "    dil_Vertex = vec4(aPos, 0.0, 1.0);\n"
    "    dil_MultiTexCoord0 = aUV;\n"
    // Zero, as the HLSL, SPIR-V and MSL wrappers preset it: a stage that
    // forgets dil_TexCoord0 must not pass the UVs through on GL alone (dilc
    // review 2026-10-19).
    "    vUV = vec2(0.0);\n"
    "    vCol = aCol;\n"
    "    dil_user_main();\n"
    "}\n";

Program* custom_program(const char* source);

// A ShaderEffect's program with its own vertex stage.
Program* custom_vs_program(const char* vertex, const char* fragment)
{
    if (!vertex || !*vertex || !fragment || !*fragment)
        return nullptr;
    Backend& b = be();
    const std::string key = std::string(vertex) + '\x01' + fragment;
    for (auto& e : b.custom_vs)
        if (e.first == key)
            return e.second.prog ? &e.second : nullptr;
    const std::string vs = std::string(kCustomVertexPrelude) + vertex + kCustomVertexTail;
    const std::string fs = std::string(kCustomPrelude) + fragment;
    Program p;
    const bool ok = build_program(p, fs.c_str(), "ShaderEffect vertex", vs.c_str());
    b.custom_vs.push_back({ key, p });
    return ok ? &b.custom_vs.back().second : nullptr;
}

Program* custom_program(const char* source)
{
    if (!source || !*source)
        return nullptr;
    Backend& b = be();
    for (auto& e : b.custom)
        if (e.first == source)
            return e.second.prog ? &e.second : nullptr;

    const std::string src = std::string(kCustomPrelude) + source;
    Program p;
    const bool ok = build_program(p, src.c_str(), "ShaderEffect");
    b.custom.push_back({ std::string(source), p });
    return ok ? &b.custom.back().second : nullptr;
}

// A shader variant's program, or null when nothing registered one (the command
// is then drawn with the main shader) or it would not compile.
Program* variant_program(Variant v)
{
    Backend& b = be();
    const int i = (int)v;
    if (i <= 0 || i >= (int)Variant::Count)
        return nullptr;
    if (b.variants[i].prog)
        return &b.variants[i];
    if (b.variant_tried[i])
        return nullptr;
    const VariantShader* s = variant_shader(v);
    if (!s || !s->glsl)
        return nullptr;
    b.variant_tried[i] = true;
    const std::string src = std::string(kVariantPrelude) + s->glsl;
    if (!build_program(b.variants[i], src.c_str(), "shader variant"))
        return nullptr;
    return &b.variants[i];
}

// A fixed-function blend mode as GL's blend state, for one
// command; Normal puts back the premultiplied source-over everything else uses.
void set_blend(BlendMode m)
{
    switch (m)
    {
    case BlendMode::Add:
        GLX(BlendEquation)(GL_FUNC_ADD);
        GLX(BlendFuncSeparate)(GL_ONE, GL_ONE, GL_ONE, GL_ONE);
        break;
    case BlendMode::Multiply:
        // S*D + D*(1 - Sa): exact over an opaque backdrop.
        GLX(BlendEquation)(GL_FUNC_ADD);
        GLX(BlendFuncSeparate)(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    case BlendMode::Screen:
        GLX(BlendEquation)(GL_FUNC_ADD);
        GLX(BlendFuncSeparate)(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    case BlendMode::Lighten:
        GLX(BlendEquationSeparate)(GL_MAX, GL_FUNC_ADD);
        GLX(BlendFuncSeparate)(GL_ONE, GL_ONE, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    default:
    {
        // The Porter-Duff modes, or source-over.
        BlendFactor s, d;
        GLX(BlendEquation)(GL_FUNC_ADD);
        if (porter_duff(m, s, d))
        {
            auto f = [](BlendFactor k) -> GLenum {
                switch (k)
                {
                case BlendFactor::Zero:             return GL_ZERO;
                case BlendFactor::One:              return GL_ONE;
                case BlendFactor::SrcAlpha:         return GL_SRC_ALPHA;
                case BlendFactor::OneMinusSrcAlpha: return GL_ONE_MINUS_SRC_ALPHA;
                case BlendFactor::DstAlpha:         return GL_DST_ALPHA;
                default:                            return GL_ONE_MINUS_DST_ALPHA;
                }
            };
            GLX(BlendFuncSeparate)(f(s), f(d), f(s), f(d));
        }
        else
            GLX(BlendFuncSeparate)(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    }
    }
}

// Copies `r` (rows from the top of a target `th` tall) of the framebuffer
// being drawn into, into the backdrop texture; its size, for the map.
// `screen_alpha`: the screen is a target with an alpha channel of its own (a
// texture render_to_rgba() draws into), whose alpha the blend has to read --
// copied as RGB it read as opaque, and a layer blended over a transparent
// part of a grab came out solid. A window's own framebuffer is copied as RGB:
// GL ES copies only what the window's format has.
bool copy_backdrop(const BackdropRegion& r, bool screen, bool screen_alpha, int th, int& cw, int& ch, GLuint& tex)
{
    Backend& b = be();
    if (screen)
    {
        // Rows from the bottom; the copy is exactly the region.
        if (!b.backdrop_screen)
        {
            glGenTextures(1, &b.backdrop_screen);
            glBindTexture(GL_TEXTURE_2D, b.backdrop_screen);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        glBindTexture(GL_TEXTURE_2D, b.backdrop_screen);
        glCopyTexImage2D(GL_TEXTURE_2D, 0, screen_alpha ? GL_RGBA : GL_RGB, r.x, th - (r.y + r.h), r.w, r.h, 0);
        cw  = r.w;
        ch  = r.h;
        tex = b.backdrop_screen;
        return true;
    }
    tex = b.backdrop;
    if (!b.backdrop || b.backdrop_w < r.w || b.backdrop_h < r.h)
    {
        int w = b.backdrop_w > r.w ? b.backdrop_w : r.w, h = b.backdrop_h > r.h ? b.backdrop_h : r.h;
        w = (w + 63) & ~63;
        h = (h + 63) & ~63;
        if (!b.backdrop)
            glGenTextures(1, &b.backdrop);
        glBindTexture(GL_TEXTURE_2D, b.backdrop);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        b.backdrop_w = w;
        b.backdrop_h = h;
    }
    glBindTexture(GL_TEXTURE_2D, b.backdrop);
    tex = b.backdrop;
    // A layer's rows count from the top.
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, r.x, r.y, r.w, r.h);
    cw = b.backdrop_w;
    ch = b.backdrop_h;
    return true;
}

// The sampler object a command's Sampler binds to unit 0; 0 for Linear, which
// is every texture's own filtering.
GLuint sampler_object(Sampler s)
{
    Backend& b = be();
    const int i = (int)s;
    if (i <= 0 || i > 2)
        return 0;
    if (!b.samplers[i])
    {
        GLX(GenSamplers)(1, &b.samplers[i]);
        const bool mip = s == Sampler::Mipmap;
        GLX(SamplerParameteri)(b.samplers[i], GL_TEXTURE_MIN_FILTER,
                               mip ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST);
        GLX(SamplerParameteri)(b.samplers[i], GL_TEXTURE_MAG_FILTER, mip ? GL_LINEAR : GL_NEAREST);
        GLX(SamplerParameteri)(b.samplers[i], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        GLX(SamplerParameteri)(b.samplers[i], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    return b.samplers[i];
}

// A texture to draw a pass into. Handed out by size and kept, so a screen whose
// layers are the same size every frame allocates on its first frame only.
//
// An index rather than a pointer, because taking another one can grow the
// vector and move everything in it.
int take_target(int w, int h)
{
    Backend& b = be();
    if (w <= 0 || h <= 0)
        return -1;
    // A layer larger than this is a mistake somewhere; the memory is real.
    if (w > 4096) w = 4096;
    if (h > 4096) h = 4096;

    for (size_t i = 0; i < b.targets.size(); ++i)
        if (!b.targets[i].busy && !b.targets[i].held &&
            b.targets[i].w == w && b.targets[i].h == h)
        {
            b.targets[i].busy = true;
            b.targets[i].idle = 0;
            return (int)i;
        }

    Target t;
    t.w = w;
    t.h = h;
    glGenTextures(1, &t.tex);
    glBindTexture(GL_TEXTURE_2D, t.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

    GLX(GenFramebuffers)(1, &t.fbo);
    GLint prev_fbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo);
    GLX(BindFramebuffer)(GL_FRAMEBUFFER, t.fbo);
    GLX(FramebufferTexture2D)(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
    const GLenum st = GLX(CheckFramebufferStatus)(GL_FRAMEBUFFER);
    GLX(BindFramebuffer)(GL_FRAMEBUFFER, (GLuint)prev_fbo);

    if (st != GL_FRAMEBUFFER_COMPLETE)
    {
        complain("layer framebuffer", "incomplete");
        glDeleteTextures(1, &t.tex);
        GLX(DeleteFramebuffers)(1, &t.fbo);
        return -1;
    }

    t.busy = true;
    b.targets.push_back(t);
    return (int)b.targets.size() - 1;
}

void free_targets()
{
    for (Target& t : be().targets)
        t.busy = false;
}

// A stencil for target `ti`, bound as its framebuffer is: made and attached the
// first time a pass drawn into it asks for one, and kept with it. False when
// it cannot be had; the pass's stencil commands are then not drawn.
bool attach_stencil(Target& t)
{
    if (t.stencil)
        return true;
    GLX(GenRenderbuffers)(1, &t.stencil);
    GLX(BindRenderbuffer)(GL_RENDERBUFFER, t.stencil);
    GLX(RenderbufferStorage)(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, t.w, t.h);
    GLX(BindRenderbuffer)(GL_RENDERBUFFER, 0);
    GLX(FramebufferRenderbuffer)(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, t.stencil);
    if (GLX(CheckFramebufferStatus)(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
        return true;
    complain("layer stencil", "incomplete");
    GLX(FramebufferRenderbuffer)(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 0);
    GLX(DeleteRenderbuffers)(1, &t.stencil);
    t.stencil = 0;
    return false;
}

// What a command does with the stencil (StencilMode): its test, what it writes,
// and whether it writes colour. None puts everything back.
void set_stencil(StencilMode m)
{
    if (m == StencilMode::None)
    {
        glDisable(GL_STENCIL_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glStencilMask(0xFF);
        return;
    }
    glEnable(GL_STENCIL_TEST);
    switch (m)
    {
    case StencilMode::FillNonZero:
        // Which way a triangle faces is which way it winds; a layer is drawn
        // upside down, which turns every one over and leaves the count's
        // being 0 or not as it was.
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glStencilMask(0xFF);
        glStencilFunc(GL_ALWAYS, 0, 0xFF);
        GLX(StencilOpSeparate)(GL_FRONT, GL_KEEP, GL_KEEP, GL_INCR_WRAP);
        GLX(StencilOpSeparate)(GL_BACK, GL_KEEP, GL_KEEP, GL_DECR_WRAP);
        break;
    case StencilMode::FillEvenOdd:
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glStencilMask(0x01);
        glStencilFunc(GL_ALWAYS, 0, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_INVERT);
        break;
    case StencilMode::Fringe:
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glStencilMask(0x00);
        glStencilFunc(GL_EQUAL, 0, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        break;
    case StencilMode::CoverNonZero:
    case StencilMode::CoverEvenOdd:
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glStencilMask(0xFF);
        glStencilFunc(GL_NOTEQUAL, 0, m == StencilMode::CoverNonZero ? 0xFF : 0x01);
        glStencilOp(GL_ZERO, GL_ZERO, GL_ZERO);
        break;
    default:
        break;
    }
}

// What set_stencil() and a layer's stencil clear change of a host's state, for
// render() to put back when it keeps the host's state: both faces' test and
// operations, the masks, the clear value and the colour mask.
struct HostStencil
{
    GLint front[7] = {}, back[7] = {}, clear = 0, colour[4] = { 1, 1, 1, 1 };

    void save()
    {
        static const GLenum f[7] = { GL_STENCIL_FUNC, GL_STENCIL_REF, GL_STENCIL_VALUE_MASK, GL_STENCIL_FAIL,
                                     GL_STENCIL_PASS_DEPTH_FAIL, GL_STENCIL_PASS_DEPTH_PASS, GL_STENCIL_WRITEMASK };
        static const GLenum b[7] = { GL_STENCIL_BACK_FUNC, GL_STENCIL_BACK_REF, GL_STENCIL_BACK_VALUE_MASK,
                                     GL_STENCIL_BACK_FAIL, GL_STENCIL_BACK_PASS_DEPTH_FAIL,
                                     GL_STENCIL_BACK_PASS_DEPTH_PASS, GL_STENCIL_BACK_WRITEMASK };
        for (int i = 0; i < 7; ++i)
        {
            glGetIntegerv(f[i], &front[i]);
            glGetIntegerv(b[i], &back[i]);
        }
        glGetIntegerv(GL_STENCIL_CLEAR_VALUE, &clear);
        glGetIntegerv(GL_COLOR_WRITEMASK, colour);
    }

    void restore() const
    {
        GLX(StencilFuncSeparate)(GL_FRONT, (GLenum)front[0], front[1], (GLuint)front[2]);
        GLX(StencilFuncSeparate)(GL_BACK, (GLenum)back[0], back[1], (GLuint)back[2]);
        GLX(StencilOpSeparate)(GL_FRONT, (GLenum)front[3], (GLenum)front[4], (GLenum)front[5]);
        GLX(StencilOpSeparate)(GL_BACK, (GLenum)back[3], (GLenum)back[4], (GLenum)back[5]);
        GLX(StencilMaskSeparate)(GL_FRONT, (GLuint)front[6]);
        GLX(StencilMaskSeparate)(GL_BACK, (GLuint)back[6]);
        glClearStencil(clear);
        glColorMask(colour[0] ? GL_TRUE : GL_FALSE, colour[1] ? GL_TRUE : GL_FALSE, colour[2] ? GL_TRUE : GL_FALSE,
                    colour[3] ? GL_TRUE : GL_FALSE);
    }
};

// Drops the textures nothing has held or used for a second. Called at the end
// of a frame, so a pool that grew for an animation shrinks back once it stops,
// and a layer whose size keeps changing does not leave a texture behind at
// every size it passed through. A second rather than at once, so a blur that
// changes now and then does not reallocate its scratch textures every time.
void trim_targets()
{
    Backend& b = be();
    std::vector<int> remap(b.targets.size(), -1);
    std::vector<Target> kept;
    kept.reserve(b.targets.size());
    for (size_t i = 0; i < b.targets.size(); ++i)
    {
        Target& t = b.targets[i];
        if (t.held || t.busy)
            t.idle = 0;
        else
            ++t.idle;
        if (t.idle <= 60)
        {
            remap[i] = (int)kept.size();
            kept.push_back(t);
            continue;
        }
        if (t.tex) glDeleteTextures(1, &t.tex);
        if (t.fbo) GLX(DeleteFramebuffers)(1, &t.fbo);
        if (t.stencil) GLX(DeleteRenderbuffers)(1, &t.stencil);
    }
    b.targets.swap(kept);
    for (CachedLayer& c : b.cache)
        c.target = c.target >= 0 ? remap[(size_t)c.target] : -1;
}

} // namespace

// With DIL_GPU_DISPATCH the public functions live in dil::gpu::gl and
// dil_gpu.cpp forwards to them; otherwise they are dil::gpu's own.
#ifdef DIL_GPU_DISPATCH
namespace gl {
#endif

int  generation() { return be().gen; }
bool ready()      { return be().ready; }

namespace {
FrameStats g_stats;
}

const FrameStats& last_stats() { return g_stats; }

bool init()
{
    Backend& b = be();
    if (b.ready)
        return true;
    if (!load_entries())
        return false;

    const GLuint vs = compile(GL_VERTEX_SHADER, kVertexBody);
    const GLuint fs = vs ? compile(GL_FRAGMENT_SHADER, kFragmentBody) : 0;
    if (!vs || !fs)
        return false;

    b.program = GLX(CreateProgram)();
    GLX(AttachShader)(b.program, vs);
    GLX(AttachShader)(b.program, fs);
    GLX(LinkProgram)(b.program);

    GLint ok = 0;
    GLX(GetProgramiv)(b.program, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        char log[1024] = { 0 };
        GLX(GetProgramInfoLog)(b.program, (GLsizei)sizeof(log) - 1, nullptr, log);
        complain("link", log);
        GLX(DeleteProgram)(b.program);
        b.program = 0;
        GLX(DeleteShader)(vs);
        GLX(DeleteShader)(fs);
        return false;
    }
    GLX(DeleteShader)(vs);
    GLX(DeleteShader)(fs);

    b.u_proj = GLX(GetUniformLocation)(b.program, "uProj");
    b.u_tex  = GLX(GetUniformLocation)(b.program, "uTex");

    GLX(GenBuffers)(1, &b.vbo);
    GLX(GenBuffers)(1, &b.ibo);
    GLX(GenVertexArrays)(1, &b.vao);

    // The quad an effect pass is drawn with: its own buffer, so binding it does
    // not disturb the frame's own vertices, which are uploaded once.
    GLX(GenBuffers)(1, &b.fx_vbo);
    GLX(GenVertexArrays)(1, &b.fx_vao);

    // Something to sample when a command has no texture, which happens only
    // before a font has been loaded.
    const uint32_t one = 0xFFFFFFFFu;
    glGenTextures(1, &b.white);
    GLint prev = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
    glBindTexture(GL_TEXTURE_2D, b.white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &one);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prev);

    b.ready = true;
    draw_shared().screen_rows_up = true;
    return true;
}

void shutdown()
{
    Backend& b = be();
    if (!b.ready)
        return;
    if (b.vbo)     GLX(DeleteBuffers)(1, &b.vbo);
    if (b.ibo)     GLX(DeleteBuffers)(1, &b.ibo);
    if (b.vao)     GLX(DeleteVertexArrays)(1, &b.vao);
    if (b.fx_vbo)  GLX(DeleteBuffers)(1, &b.fx_vbo);
    if (b.fx_vao)  GLX(DeleteVertexArrays)(1, &b.fx_vao);
    if (b.program) GLX(DeleteProgram)(b.program);
    if (b.white)   glDeleteTextures(1, &b.white);

    // The layers' textures and framebuffers, and the effect programs.
    for (Target& t : b.targets)
    {
        if (t.tex) glDeleteTextures(1, &t.tex);
        if (t.fbo) GLX(DeleteFramebuffers)(1, &t.fbo);
        if (t.stencil) GLX(DeleteRenderbuffers)(1, &t.stencil);
    }
    for (Program& p : b.effects)
        if (p.prog) GLX(DeleteProgram)(p.prog);
    for (auto& e : b.custom)
        if (e.second.prog) GLX(DeleteProgram)(e.second.prog);
    for (auto& e : b.custom_vs)
        if (e.second.prog) GLX(DeleteProgram)(e.second.prog);
    for (Program& p : b.variants)
        if (p.prog) GLX(DeleteProgram)(p.prog);
    for (GLuint& s : b.samplers)
        if (s) GLX(DeleteSamplers)(1, &s);
    if (b.backdrop) glDeleteTextures(1, &b.backdrop);
    if (b.backdrop_screen) glDeleteTextures(1, &b.backdrop_screen);
    const int gen = b.gen;
    b = Backend{};
    b.gen = gen;
}

void lost()
{
    Backend& b = be();
    const int gen = b.gen + 1;
    // No GL calls: there is no context to make them on. Everything that was
    // uploaded is simply forgotten, and whoever kept the pixels uploads again.
    b = Backend{};
    b.gen = gen;
}

//-----------------------------------------------------------------------------
// Textures
//-----------------------------------------------------------------------------

TextureId create_texture(int w, int h, Format fmt, const void* pixels)
{
    if (!be().ready || w <= 0 || h <= 0)
        return 0;

    GLint prev = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);

    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    if (fmt == Format::R8)
    {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, pixels);
        // One channel, read as white with that channel as the alpha --
        // premultiplied, (r, r, r, r) -- so a glyph and a filled rectangle
        // can be in the same draw call.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_RED);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_G, GL_RED);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_RED);
    }
    else
    {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

    glBindTexture(GL_TEXTURE_2D, (GLuint)prev);
    return (TextureId)id;
}

void update_texture(TextureId tex, int x, int y, int w, int h, Format fmt, const void* pixels)
{
    note_texture(tex);   // a layer that drew it is stale (B2)
    if (!be().ready || tex == 0 || w <= 0 || h <= 0)
        return;

    GLint prev = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
    glBindTexture(GL_TEXTURE_2D, (GLuint)tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h,
                    fmt == Format::R8 ? GL_RED : GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prev);
}

bool make_mipmapped(TextureId tex)
{
    if (!be().ready || !tex)
        return false;
    GLint prev = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
    glBindTexture(GL_TEXTURE_2D, (GLuint)tex);
    GLX(GenerateMipmap)(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prev);
    return true;
}

void destroy_texture(TextureId tex)
{
    note_texture(tex);   // a layer that drew it is stale (B2)
    if (be().ready && tex)
    {
        GLuint id = (GLuint)tex;
        glDeleteTextures(1, &id);
    }
}

//-----------------------------------------------------------------------------
// Drawing a frame
//-----------------------------------------------------------------------------

namespace {

// An orthographic projection over a rectangle of framebuffer pixels, with the
// origin at its top-left corner. Drawing into a layer's texture uses the layer's
// box, so the vertices need no adjusting: they are already in these coordinates.
void ortho(float x0, float y0, float x1, float y1, bool flip_y, float out[16])
{
    const float L = x0, R = x1;
    const float T = flip_y ? y1 : y0;
    const float B = flip_y ? y0 : y1;
    const float m[16] = {
        2.0f / (R - L), 0.0f,           0.0f, 0.0f,
        0.0f,           2.0f / (T - B), 0.0f, 0.0f,
        0.0f,           0.0f,          -1.0f, 0.0f,
        (R + L) / (L - R), (T + B) / (B - T), 0.0f, 1.0f,
    };
    for (int k = 0; k < 16; ++k)
        out[k] = m[k];
}

// The quad an effect pass is drawn with: the whole of a target, in its own
// coordinates, sampling the whole of another.
struct FxVert
{
    float x, y, u, v;
};

void draw_fx_quad(Backend& b, int w, int h)
{
    const FxVert q[6] = {
        { 0.0f,      0.0f,      0.0f, 0.0f },
        { (float)w,  0.0f,      1.0f, 0.0f },
        { (float)w,  (float)h,  1.0f, 1.0f },
        { (float)w,  (float)h,  1.0f, 1.0f },
        { 0.0f,      (float)h,  0.0f, 1.0f },
        { 0.0f,      0.0f,      0.0f, 0.0f },
    };

    GLX(BindVertexArray)(b.fx_vao);
    GLX(BindBuffer)(GL_ARRAY_BUFFER, b.fx_vbo);
    GLX(BufferData)(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof(q), q, GL_STREAM_DRAW);
    GLX(EnableVertexAttribArray)(0);
    GLX(EnableVertexAttribArray)(1);
    GLX(DisableVertexAttribArray)(2);
    GLX(VertexAttribPointer)(0, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(FxVert),
                             (const void*)0);
    GLX(VertexAttribPointer)(1, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(FxVert),
                             (const void*)(sizeof(float) * 2));
    // No colour attribute: the effect passes are not tinted, and a disabled
    // attribute reads as the constant below.
    GLX(VertexAttrib4f)(2, 1.0f, 1.0f, 1.0f, 1.0f);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

void set_effect_uniforms(const Program& pr, const EffectParams& fx, int w, int h,
                         float step_x, float step_y, const CustomEffect* ce = nullptr)
{
    if (pr.u_tex >= 0)    GLX(Uniform1i)(pr.u_tex, 0);
    if (pr.u_tex1 >= 0)   GLX(Uniform1i)(pr.u_tex1, 1);
    if (pr.u_tex2 >= 0)   GLX(Uniform1i)(pr.u_tex2, 2);
    if (pr.u_tex3 >= 0)   GLX(Uniform1i)(pr.u_tex3, 3);
    if (pr.u_step >= 0)   GLX(Uniform2f)(pr.u_step, step_x, step_y);
    if (pr.u_radius >= 0) GLX(Uniform1f)(pr.u_radius, fx.radius);
    if (pr.u_amount >= 0) GLX(Uniform1f)(pr.u_amount, fx.amount);
    if (pr.u_color >= 0)
    {
        const float r = (float)(fx.color        & 0xFFu) / 255.0f;
        const float g = (float)((fx.color >> 8) & 0xFFu) / 255.0f;
        const float bl= (float)((fx.color >> 16)& 0xFFu) / 255.0f;
        const float a = (float)((fx.color >> 24)& 0xFFu) / 255.0f;
        GLX(Uniform4f)(pr.u_color, r, g, bl, a);
    }
    if (pr.u_offset >= 0)
        GLX(Uniform2f)(pr.u_offset,
                       w > 0 ? fx.offset_x / (float)w : 0.0f,
                       h > 0 ? fx.offset_y / (float)h : 0.0f);
    if (pr.u_u >= 0)
    {
        float u[16] = {};
        if (ce)
            memcpy(u, ce->u, sizeof u);
        GLX(Uniform4fv)(pr.u_u, 4, u);
    }
}

} // namespace

bool render_to_rgba(const DrawList& dl, int w, int h, std::vector<uint8_t>& rgba)
{
    run_before_render();   // the atlas's pending rows (font::flush_uploads)
    Backend& b = be();
    rgba.clear();
    if (!b.ready || w <= 0 || h <= 0)
        return false;

    GLint prev_fbo = 0, prev_tex = 0, prev_viewport[4] = { 0, 0, 0, 0 };
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);
    glGetIntegerv(GL_VIEWPORT, prev_viewport);
    GLint max_size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
    if (max_size > 0 && (w > max_size || h > max_size))
        return false;

    GLuint tex = 0, fbo = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    GLX(GenFramebuffers)(1, &fbo);
    GLX(BindFramebuffer)(GL_FRAMEBUFFER, fbo);
    GLX(FramebufferTexture2D)(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    const bool ok = GLX(CheckFramebufferStatus)(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (ok)
    {
        glViewport(0, 0, w, h);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        // This target is the "screen" render() draws to and restores.
        render(dl, w, h);
        GLX(BindFramebuffer)(GL_FRAMEBUFFER, fbo);
        std::vector<uint8_t> px((size_t)w * (size_t)h * 4);
        GLint pack = 4;   // the host's, put back afterwards
        glGetIntegerv(GL_PACK_ALIGNMENT, &pack);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        glPixelStorei(GL_PACK_ALIGNMENT, pack);
        // GL's rows run bottom up, and DIL draws premultiplied.
        rgba.resize(px.size());
        const size_t stride = (size_t)w * 4;
        for (int y = 0; y < h; ++y)
        {
            const uint8_t* src = &px[(size_t)(h - 1 - y) * stride];
            uint8_t*       dst = &rgba[(size_t)y * stride];
            for (int x = 0; x < w; ++x)
            {
                const uint8_t a = src[x * 4 + 3];
                if (a == 0)
                {
                    dst[x * 4] = dst[x * 4 + 1] = dst[x * 4 + 2] = dst[x * 4 + 3] = 0;
                    continue;
                }
                for (int c = 0; c < 3; ++c)
                {
                    const int v    = (src[x * 4 + c] * 255 + a / 2) / a;
                    dst[x * 4 + c] = (uint8_t)(v > 255 ? 255 : v);
                }
                dst[x * 4 + 3] = a;
            }
        }
    }
    GLX(BindFramebuffer)(GL_FRAMEBUFFER, (GLuint)prev_fbo);
    GLX(DeleteFramebuffers)(1, &fbo);
    glDeleteTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex);
    glViewport(prev_viewport[0], prev_viewport[1], prev_viewport[2], prev_viewport[3]);
    return ok;
}

void render(const DrawList& dl, int fb_w, int fb_h)
{
    run_before_render();   // the atlas's pending rows (font::flush_uploads)
    Backend& b = be();
    if (!b.ready || fb_w <= 0 || fb_h <= 0)
        return;
    if (dl.indices().empty())
    {
        // Nothing drawn is still a frame: what was in the damage has gone, as
        // the D3D11, Vulkan and Metal backends clear it.
        const DrawShared& sh = draw_shared();
        if (sh.partial && sh.partial_clear && !sh.damage.empty())
        {
            const GLboolean was_scissor = glIsEnabled(GL_SCISSOR_TEST);
            const GLint dx0 = (GLint)floorf(sh.damage.x0), dx1 = (GLint)ceilf(sh.damage.x1);
            const GLint dy0 = (GLint)floorf(sh.damage.y0), dy1 = (GLint)ceilf(sh.damage.y1);
            glEnable(GL_SCISSOR_TEST);
            glScissor(dx0, fb_h - dy1, dx1 - dx0, dy1 - dy0);
            glClearColor(sh.clear[0], sh.clear[1], sh.clear[2], sh.clear[3]);
            glClear(GL_COLOR_BUFFER_BIT);
            if (!was_scissor)
                glDisable(GL_SCISSOR_TEST);
        }
        return;
    }

    //-- what whoever drew before will expect to find again -------------------
    //
    // Only for a host that draws more into this context itself; one that owns
    // it (every app host) says so, and then only the framebuffer is asked --
    // a glGet can make a threaded driver wait for its command thread.
    const bool keep = draw_shared().gl_keep_host_state;
    GLint last_program = 0, last_texture = 0, last_active = 0, last_units[3] = { 0, 0, 0 };
    GLint last_array_buffer = 0, last_vao = 0, last_fbo = 0;
    GLint last_viewport[4] = { 0, 0, 0, 0 }, last_scissor[4] = { 0, 0, 0, 0 };
    GLint last_blend_src_rgb = 0, last_blend_dst_rgb = 0;
    GLint last_blend_src_alpha = 0, last_blend_dst_alpha = 0;
    GLint last_blend_eq_rgb = 0, last_blend_eq_alpha = 0;
    GLboolean was_blend = GL_FALSE, was_cull = GL_FALSE, was_depth = GL_FALSE, was_stencil = GL_FALSE,
              was_scissor = GL_FALSE;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &last_fbo);
    // Whether the screen's target keeps alpha (copy_backdrop()): asked only of
    // a framebuffer object, and only in a frame that blends through a shader.
    bool screen_alpha = false;
    if (last_fbo != 0)
        for (const DrawCmd& c : dl.commands())
            if (c.pass == 0 && c.tex_pass >= 0 && blend_needs_shader(c.blend))
            {
                GLint bits = 0;
                GLX(GetFramebufferAttachmentParameteriv)(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                                         GL_FRAMEBUFFER_ATTACHMENT_ALPHA_SIZE, &bits);
                screen_alpha = bits > 0;
                break;
            }
    if (keep)
    {
    glGetIntegerv(GL_ACTIVE_TEXTURE, &last_active);
    glGetIntegerv(GL_CURRENT_PROGRAM, &last_program);
    // Unit 0's texture and units 1..3's -- an effect's second texture, a
    // ShaderEffect's own -- each read on its unit: GL_TEXTURE_BINDING_2D is
    // the active unit's, which need not be 0.
    for (int u = 0; u < 4; ++u)
    {
        GLX(ActiveTexture)(GL_TEXTURE0 + (GLenum)u);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, u == 0 ? &last_texture : &last_units[u - 1]);
    }
    GLX(ActiveTexture)(GL_TEXTURE0);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &last_array_buffer);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &last_vao);
    glGetIntegerv(GL_VIEWPORT, last_viewport);
    glGetIntegerv(GL_SCISSOR_BOX, last_scissor);
    glGetIntegerv(GL_BLEND_SRC_RGB, &last_blend_src_rgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &last_blend_dst_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &last_blend_src_alpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &last_blend_dst_alpha);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &last_blend_eq_rgb);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &last_blend_eq_alpha);
    was_blend   = glIsEnabled(GL_BLEND);
    was_cull    = glIsEnabled(GL_CULL_FACE);
    was_depth   = glIsEnabled(GL_DEPTH_TEST);
    was_stencil = glIsEnabled(GL_STENCIL_TEST);
    was_scissor = glIsEnabled(GL_SCISSOR_TEST);
    }
    // Only a frame with a stencil-then-cover fill touches the stencil state.
    bool stencils = false;
    for (const DrawPass& p : dl.passes())
        stencils = stencils || p.stencil;
    HostStencil host_stencil;
    if (keep && stencils)
        host_stencil.save();

    //-- state ---------------------------------------------------------------
    glEnable(GL_BLEND);
    GLX(BlendEquation)(GL_FUNC_ADD);
    // Premultiplied: see kFragmentBody.
    GLX(BlendFuncSeparate)(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE,
                           GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_SCISSOR_TEST);

    GLX(UseProgram)(b.program);
    GLX(Uniform1i)(b.u_tex, 0);
    GLX(ActiveTexture)(GL_TEXTURE0);

    GLX(BindVertexArray)(b.vao);
    GLX(BindBuffer)(GL_ARRAY_BUFFER, b.vbo);
    GLX(BindBuffer)(GL_ELEMENT_ARRAY_BUFFER, b.ibo);
    GLX(EnableVertexAttribArray)(0);
    GLX(EnableVertexAttribArray)(1);
    GLX(EnableVertexAttribArray)(2);
    GLX(VertexAttribPointer)(0, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(DrawVert),
                             (const void*)offsetof(DrawVert, pos));
    GLX(VertexAttribPointer)(1, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(DrawVert),
                             (const void*)offsetof(DrawVert, uv));
    GLX(VertexAttribPointer)(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, (GLsizei)sizeof(DrawVert),
                             (const void*)offsetof(DrawVert, col));

    GLX(BufferData)(GL_ARRAY_BUFFER,
                    (GLsizeiptr)(dl.vertices().size() * sizeof(DrawVert)),
                    dl.vertices().data(), GL_STREAM_DRAW);
    GLX(BufferData)(GL_ELEMENT_ARRAY_BUFFER,
                    (GLsizeiptr)(dl.indices().size() * sizeof(DrawIdx)),
                    dl.indices().data(), GL_STREAM_DRAW);

    //-- the passes ----------------------------------------------------------
    //
    // A layer has to be drawn before the command that draws it back, and that
    // command is in the pass above it: deepest first does it, and passes at the
    // same depth cannot see each other.
    const std::vector<DrawPass>& passes = dl.passes();
    free_targets();
    g_stats = FrameStats{};

    // Which target each pass ended up in, as an index into b.targets: taking
    // another target can move the vector, so nothing holds a pointer across
    // one. -1 is "the screen", or "there was no room".
    // The frame thread's, kept between frames so a frame allocates nothing.
    static std::vector<int> made;
    made.assign(passes.size(), -1);
    // The depths there are, deepest first (pass_levels()): not every number
    // down from the deepest, which is past 1000 with a detached layer.
    static std::vector<int> levels;
    pass_levels(passes, levels);

    //-- which layers are the same as last frame -----------------------------
    //
    // A layer's key covers its box, every vertex drawn into it, the keys of the
    // layers drawn into it, and the effect it goes through on the way back --
    // everything its result depends on, and nothing else. Worked out deepest
    // first, since a layer's key includes the keys of those inside it.
    const std::vector<DrawCmd>&  cmds = dl.commands();
    const std::vector<DrawVert>& vtx  = dl.vertices();
    const std::vector<DrawIdx>&  idx  = dl.indices();

    static std::vector<std::vector<int>> of_pass;
    static std::vector<int>              back_by;
    if (of_pass.size() < passes.size())
        of_pass.resize(passes.size());
    for (size_t pi = 0; pi < passes.size(); ++pi)
        of_pass[pi].clear();
    back_by.assign(passes.size(), -1);
    for (size_t ci = 0; ci < cmds.size(); ++ci)
    {
        const DrawCmd& c = cmds[ci];
        if (c.pass >= 0 && (size_t)c.pass < passes.size())
            of_pass[(size_t)c.pass].push_back((int)ci);
        if (c.tex_pass > 0 && (size_t)c.tex_pass < passes.size())
            back_by[(size_t)c.tex_pass] = (int)ci;
    }

    static std::vector<uint64_t> key;
    static std::vector<char>     hit;
    key.assign(passes.size(), 0);
    hit.assign(passes.size(), 0);
    layer_keys(dl, of_pass, back_by, key);
    // Last frame's texture for every layer whose key holds, found by
    // what drew it rather than by its number this frame.
    match_layers(dl, key, b.cache, b.targets, hit, made);

    for (const int level : levels)
    {
        for (size_t pi = 0; pi < passes.size(); ++pi)
        {
            const DrawPass& p = passes[pi];
            if (p.depth != level)
                continue;
            if (hit[pi])
            {
                ++g_stats.layers_cached;
                continue;   // last frame's texture is this frame's
            }
            if (pi > 0)
                ++g_stats.layers_drawn;

            int   vw = fb_w, vh = fb_h;
            float proj[16];
            bool  stencil_ok = false;   // this pass's target has a stencil

            if (pi == 0)
            {
                GLX(BindFramebuffer)(GL_FRAMEBUFFER, (GLuint)last_fbo);
                ortho(0.0f, 0.0f, (float)fb_w, (float)fb_h, false, proj);
                // P14: only the damage is drawn; the rest of the target is
                // last frame's. Cleared first, as the host would have cleared
                // the whole of it.
                const DrawShared& sh = draw_shared();
                if (sh.partial && sh.partial_clear)
                {
                    const GLint dx0 = (GLint)floorf(sh.damage.x0), dx1 = (GLint)ceilf(sh.damage.x1);
                    const GLint dy0 = (GLint)floorf(sh.damage.y0), dy1 = (GLint)ceilf(sh.damage.y1);
                    glViewport(0, 0, (GLsizei)fb_w, (GLsizei)fb_h);
                    glEnable(GL_SCISSOR_TEST);
                    glScissor(dx0, fb_h - dy1, dx1 - dx0, dy1 - dy0);
                    glClearColor(sh.clear[0], sh.clear[1], sh.clear[2], sh.clear[3]);
                    glClear(GL_COLOR_BUFFER_BIT);
                }
            }
            else
            {
                // layer.textureSize: a texture of its own size, the box drawn
                // scaled to fill it.
                vw = p.tex_w > 0 ? p.tex_w : (int)(p.box.x1 - p.box.x0 + 0.5f);
                vh = p.tex_h > 0 ? p.tex_h : (int)(p.box.y1 - p.box.y0 + 0.5f);
                const int ti = take_target(vw, vh);
                made[pi] = ti;
                if (ti < 0)
                    continue;   // out of memory; the layer simply is not drawn
                GLX(BindFramebuffer)(GL_FRAMEBUFFER, b.targets[(size_t)ti].fbo);
                // Stencil-then-cover fills count in a stencil of the layer's
                // own, from 0.
                stencil_ok = p.stencil && attach_stencil(b.targets[(size_t)ti]);
                // Into the texture with y the other way up: the item's top
                // lands in row 0, which is where v = 0 samples. Every effect
                // pass keeps that, and drawing the layer back reads it so.
                ortho(p.box.x0, p.box.y0, p.box.x1, p.box.y1, true, proj);
                glViewport(0, 0, (GLsizei)b.targets[(size_t)ti].w,
                           (GLsizei)b.targets[(size_t)ti].h);
                glDisable(GL_SCISSOR_TEST);
                glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                if (stencil_ok)
                {
                    glStencilMask(0xFF);
                    glClearStencil(0);
                    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
                }
                else
                    glClear(GL_COLOR_BUFFER_BIT);
                glEnable(GL_SCISSOR_TEST);
            }

            glViewport(0, 0, (GLsizei)vw, (GLsizei)vh);
            GLX(UseProgram)(b.program);
            GLX(Uniform1i)(b.u_tex, 0);
            GLX(UniformMatrix4fv)(b.u_proj, 1, GL_FALSE, proj);
            Sampler bound_sampler = Sampler::Linear;
            // Box pixels to target pixels: 1 unless the layer has a texture
            // size of its own.
            const float kx = pi == 0 ? 1.0f : (float)vw / (p.box.x1 - p.box.x0);
            const float ky = pi == 0 ? 1.0f : (float)vh / (p.box.y1 - p.box.y0);
            GLX(BindVertexArray)(b.vao);
            GLX(BindBuffer)(GL_ARRAY_BUFFER, b.vbo);
            GLX(BindBuffer)(GL_ELEMENT_ARRAY_BUFFER, b.ibo);
            GLX(EnableVertexAttribArray)(2);

            // Bound already, so a run of commands on one texture and one
            // scissor -- most of a screen -- sets neither again.
            GLuint bound_tex = 0;
            GLint  last_sc[4] = { -1, -1, -1, -1 };

            for (int ci : of_pass[pi])
            {
                const DrawCmd& cmd = cmds[(size_t)ci];
                if (cmd.elem_count == 0 || cmd.clip.empty())
                    continue;
                // A fill by stencil and cover where there is no stencil would
                // cover its whole box: not drawn at all instead.
                if (cmd.stencil != StencilMode::None && !stencil_ok)
                    continue;

                // The scissor is in the target's pixels. The screen counts its
                // rows from the bottom; a layer is drawn the other way up, with
                // the item's top in row 0, so its rows count from the top.
                const float ox = (pi == 0) ? 0.0f : p.box.x0;
                const float oy = (pi == 0) ? 0.0f : p.box.y0;
                // Whole pixels, rounded outward: truncating the width lost up
                // to a pixel at the far edges, which is where a hairline drawn
                // along a clipped item's edge sits -- a TextField's one-dp
                // outline vanished under its layout's clip.
                float fx0 = floorf((cmd.clip.x0 - ox) * kx);
                float fx1 = ceilf((cmd.clip.x1 - ox) * kx);
                float fy0 = (pi == 0) ? floorf((float)vh - (cmd.clip.y1 - oy))
                                      : floorf((cmd.clip.y0 - oy) * ky);
                float fy1 = (pi == 0) ? ceilf((float)vh - (cmd.clip.y0 - oy))
                                      : ceilf((cmd.clip.y1 - oy) * ky);
                // P14: the screen's commands only inside the damage.
                if (pi == 0 && draw_shared().partial)
                {
                    const DrawShared& sh = draw_shared();
                    fx0 = fmaxf(fx0, floorf(sh.damage.x0));
                    fx1 = fminf(fx1, ceilf(sh.damage.x1));
                    fy0 = fmaxf(fy0, (float)vh - ceilf(sh.damage.y1));
                    fy1 = fminf(fy1, (float)vh - floorf(sh.damage.y0));
                }
                GLint x = (GLint)fx0;
                GLint y = (GLint)fy0;
                GLint w = (GLint)(fx1 - fx0);
                GLint h = (GLint)(fy1 - fy0);
                if (w <= 0 || h <= 0)
                    continue;
                if (x != last_sc[0] || y != last_sc[1] || w != last_sc[2] || h != last_sc[3])
                {
                    glScissor(x, y, w, h);
                    last_sc[0] = x; last_sc[1] = y; last_sc[2] = w; last_sc[3] = h;
                }

                if (cmd.tex_pass >= 0)
                {
                    // A layer being drawn back. Whatever effect it carries has
                    // already turned its texture into what is wanted, in the
                    // loop below; here it is an ordinary textured quad.
                    const int ti = (size_t)cmd.tex_pass < made.size()
                                       ? made[(size_t)cmd.tex_pass] : -1;
                    if (ti < 0)
                        continue;
                    if (bound_tex != b.targets[(size_t)ti].tex)
                    {
                        bound_tex = b.targets[(size_t)ti].tex;
                        glBindTexture(GL_TEXTURE_2D, bound_tex);
                    }
                }
                else
                {
                    const GLuint t = (GLuint)(cmd.tex ? cmd.tex : b.white);
                    if (bound_tex != t)
                    {
                        bound_tex = t;
                        glBindTexture(GL_TEXTURE_2D, t);
                    }
                }

                // How the texture is sampled: a sampler object
                // only while a command asks for one.
                if (cmd.sampler != bound_sampler)
                {
                    GLX(BindSampler)(0, sampler_object(cmd.sampler));
                    bound_sampler = cmd.sampler;
                }

                // A layer drawn back with a blend mode that reads the backdrop:
                // the target under it copied, bound second,
                // and the BlendShader drawing the finished pixels, blending off.
                if (cmd.tex_pass >= 0 && blend_needs_shader(cmd.blend))
                {
                    const Program* bp = variant_program(Variant::BlendShader);
                    const DrawIdx  q  = idx[cmd.idx_offset];
                    // Corners in the target's pixels, rows from the top.
                    auto corner = [&](DrawIdx i) {
                        const Vec2 v = vtx[i].pos;
                        return Vec2((v.x - ox) * kx, (v.y - oy) * ky);
                    };
                    const int sy_top = pi == 0 ? vh - (y + h) : y;   // the scissor, rows from the top
                    BackdropRegion br;
                    int    cw = 0, ch = 0;
                    GLuint bt = 0;
                    if (bp && backdrop_region(corner(q), corner(q + 1), corner(q + 3), x, sy_top, x + w,
                                              sy_top + h, vw, vh, br) &&
                        copy_backdrop(br, pi == 0, screen_alpha, vh, cw, ch, bt))
                    {
                        VariantParams bvp;
                        backdrop_params(cmd.blend, corner(q), corner(q + 1), corner(q + 3), br, cw, ch, pi == 0,
                                        bvp);
                        GLX(ActiveTexture)(GL_TEXTURE0 + 1);
                        glBindTexture(GL_TEXTURE_2D, bt);
                        GLX(ActiveTexture)(GL_TEXTURE0);
                        GLX(UseProgram)(bp->prog);
                        if (bp->u_proj >= 0)
                            GLX(UniformMatrix4fv)(bp->u_proj, 1, GL_FALSE, proj);
                        if (bp->u_tex >= 0)
                            GLX(Uniform1i)(bp->u_tex, 0);
                        if (bp->u_tex1 >= 0)
                            GLX(Uniform1i)(bp->u_tex1, 1);
                        if (bp->u_p >= 0)
                            GLX(Uniform4fv)(bp->u_p, 4, bvp.p);
                        const int ti = made[(size_t)cmd.tex_pass];
                        glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)ti].tex);
                        glDisable(GL_BLEND);
                        glDrawElements(GL_TRIANGLES, (GLsizei)cmd.elem_count, GL_UNSIGNED_INT,
                                       (const void*)(intptr_t)(cmd.idx_offset * sizeof(DrawIdx)));
                        glEnable(GL_BLEND);
                        GLX(UseProgram)(b.program);
                        bound_tex = b.targets[(size_t)ti].tex;
                        continue;
                    }
                    // No copy after all: whatever copy_backdrop() bound on its
                    // way out, the layer is what this command samples.
                    glBindTexture(GL_TEXTURE_2D, bound_tex);
                }

                // A shader variant: its own program for this one command, with
                // its parameters, then back to the main one.
                const Program* vp = cmd.variant != Variant::None ? variant_program(cmd.variant) : nullptr;
                if (vp)
                {
                    GLX(UseProgram)(vp->prog);
                    if (vp->u_proj >= 0)
                        GLX(UniformMatrix4fv)(vp->u_proj, 1, GL_FALSE, proj);
                    if (vp->u_tex >= 0)
                        GLX(Uniform1i)(vp->u_tex, 0);
                    if (vp->u_p >= 0 && cmd.vparams >= 0 &&
                        (size_t)cmd.vparams < dl.variant_params().size())
                        GLX(Uniform4fv)(vp->u_p, 4, dl.variant_params()[(size_t)cmd.vparams].p);
                    // Its second texture: the layer tagged
                    // tex1, on unit 1; white where there is none.
                    if (vp->u_tex1 >= 0)
                    {
                        GLuint t1 = b.white;
                        const int sp = cmd.tex1 ? dl.pass_of(cmd.tex1) : -1;
                        if (sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0)
                            t1 = b.targets[(size_t)made[(size_t)sp]].tex;
                        GLX(Uniform1i)(vp->u_tex1, 1);
                        GLX(ActiveTexture)(GL_TEXTURE0 + 1);
                        glBindTexture(GL_TEXTURE_2D, t1);
                        GLX(ActiveTexture)(GL_TEXTURE0);
                    }
                }

                // layer.blendMode: a blend state for this one
                // command. The modes that read the backdrop are G4b's.
                const bool blended = cmd.blend != BlendMode::Normal && !blend_needs_shader(cmd.blend);
                if (blended)
                    set_blend(cmd.blend);
                if (cmd.stencil != StencilMode::None)
                    set_stencil(cmd.stencil);

                glDrawElements(GL_TRIANGLES, (GLsizei)cmd.elem_count, GL_UNSIGNED_INT,
                               (const void*)(intptr_t)(cmd.idx_offset * sizeof(DrawIdx)));

                if (cmd.stencil != StencilMode::None)
                    set_stencil(StencilMode::None);
                if (blended)
                    set_blend(BlendMode::Normal);
                if (vp)
                    GLX(UseProgram)(b.program);
            }
            if (bound_sampler != Sampler::Linear)
                GLX(BindSampler)(0, 0);
        }

        // The effects on the layers just finished, applied before the level
        // above draws them back. Every target is named by its index: taking
        // another can move the vector they live in.
        if (level == 0)
            continue;
        for (size_t lp = 1; lp < passes.size(); ++lp)
        {
            if (passes[lp].depth != level || back_by[lp] < 0)
                continue;
            const DrawCmd& cmd = cmds[(size_t)back_by[lp]];
            if (cmd.tex_pass < 0 || !cmd.effect.any())
                continue;
            if ((size_t)cmd.tex_pass >= passes.size() ||
                passes[(size_t)cmd.tex_pass].depth != level)
                continue;
            if (hit[(size_t)cmd.tex_pass])
                continue;   // the cached texture already has its effect
            const int si = made[(size_t)cmd.tex_pass];
            if (si < 0)
                continue;

            const EffectParams& fx = cmd.effect;
            const Program* pr = fx.kind == EffectKind::Custom
                                    ? custom_program(dl.shader(fx.program))
                                    : effect_program(fx.kind);
            if (!pr || !pr->prog)
                continue;

            const int tw = b.targets[(size_t)si].w;
            const int th = b.targets[(size_t)si].h;

            // Each pass replaces its target, so nothing blends and nothing is
            // scissored until the effect is done.
            glDisable(GL_SCISSOR_TEST);
            glDisable(GL_BLEND);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);

            // Flipped, like the layer pass: the quad's top, where v = 0 is
            // sampled, is written into row 0. A pass that did not flip would
            // turn the picture over.
            auto into = [&](int ti, const Program& prog) {
                const int w = b.targets[(size_t)ti].w;
                const int h = b.targets[(size_t)ti].h;
                float m[16];
                ortho(0.0f, 0.0f, (float)w, (float)h, true, m);
                GLX(BindFramebuffer)(GL_FRAMEBUFFER, b.targets[(size_t)ti].fbo);
                glViewport(0, 0, (GLsizei)w, (GLsizei)h);
                glClear(GL_COLOR_BUFFER_BIT);
                GLX(UseProgram)(prog.prog);
                if (prog.u_proj >= 0)
                    GLX(UniformMatrix4fv)(prog.u_proj, 1, GL_FALSE, m);
            };

            int result = -1;

            if (fx.kind == EffectKind::Blur || fx.kind == EffectKind::Shadow)
            {
                const Program* blur = effect_program(EffectKind::Blur);
                if (!blur || !blur->prog)
                {
                    glEnable(GL_BLEND);
                    glEnable(GL_SCISSOR_TEST);
                    continue;
                }

                // Wider than a few pixels, a blur is run at half resolution:
                // a quarter of the pixels and half the taps, and nothing a
                // Gaussian that wide would show. The first pass reads the
                // full-size layer between texels, which averages each 2 x 2
                // block on the way down -- correct, because it is
                // premultiplied.
                // Wider still, it runs on a smaller copy: the
                // layer halved, and halved again, each step a 2 x 2 average
                // through the linear filter (a blur of radius 0 is a copy),
                // until the blur fits its 24 taps -- down to a sixteenth, so
                // 384 pixels. The first blur pass halves once more itself.
                int want = fx.radius >= 8.0f ? 2 : 1;   // under it, a half-size copy is levels off
                while (want < 16 && fx.radius * kBlurReach / (float)want > 24.0f)
                    want *= 2;
                int src = si, sw = tw, sh = th, got = 1;
                while (got * 2 < want)
                {
                    const int dw = (sw + 1) / 2, dh = (sh + 1) / 2;
                    const int d  = take_target(dw, dh);
                    if (d < 0)
                        break;
                    EffectParams copy;
                    copy.kind = EffectKind::Blur;
                    into(d, *blur);
                    glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)src].tex);
                    set_effect_uniforms(*blur, copy, dw, dh, 0.0f, 0.0f);
                    draw_fx_quad(b, dw, dh);
                    src = d;
                    sw  = dw;
                    sh  = dh;
                    got *= 2;
                }
                const bool  half = want > 1;
                const int   bw   = half ? (sw + 1) / 2 : sw;
                const int   bh   = half ? (sh + 1) / 2 : sh;
                const float k    = (float)(half ? got * 2 : 1);

                const int across = take_target(bw, bh);
                const int down   = across >= 0 ? take_target(bw, bh) : -1;
                if (down < 0)
                {
                    glEnable(GL_BLEND);
                    glEnable(GL_SCISSOR_TEST);
                    continue;
                }

                EffectParams b1 = fx;
                b1.kind   = EffectKind::Blur;
                b1.radius = fx.radius / k;

                into(across, *blur);
                glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)src].tex);
                set_effect_uniforms(*blur, b1, bw, bh, (half ? 2.0f : 1.0f) / (float)sw, 0.0f);
                draw_fx_quad(b, bw, bh);

                into(down, *blur);
                glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)across].tex);
                set_effect_uniforms(*blur, b1, bw, bh, 0.0f, 1.0f / (float)bh);
                draw_fx_quad(b, bw, bh);

                if (fx.kind == EffectKind::Blur)
                {
                    // Drawn back as it is: the linear filter scales a half-size
                    // blur up smoothly.
                    result = down;
                }
                else
                {
                    // The shadow, full size, from the blurred alpha; then the
                    // layer itself over it, premultiplied onto premultiplied.
                    const int out = take_target(tw, th);
                    if (out < 0)
                    {
                        glEnable(GL_BLEND);
                        glEnable(GL_SCISSOR_TEST);
                        continue;
                    }
                    into(out, *pr);
                    glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)down].tex);
                    set_effect_uniforms(*pr, fx, tw, th, 0.0f, 0.0f);
                    draw_fx_quad(b, tw, th);

                    glEnable(GL_BLEND);
                    float m[16];
                    ortho(0.0f, 0.0f, (float)tw, (float)th, true, m);
                    GLX(UseProgram)(b.program);
                    GLX(Uniform1i)(b.u_tex, 0);
                    GLX(UniformMatrix4fv)(b.u_proj, 1, GL_FALSE, m);
                    glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)si].tex);
                    draw_fx_quad(b, tw, th);
                    glDisable(GL_BLEND);

                    result = out;
                }
            }
            else
            {
                const int out = take_target(tw, th);
                if (out < 0)
                {
                    glEnable(GL_BLEND);
                    glEnable(GL_SCISSOR_TEST);
                    continue;
                }
                // A ShaderEffect's numbers and its own textures (the graphics work
                // C5): an Image's picture, or the layer its item was drawn
                // into, on units 1..3; white where there is none.
                const CustomEffect* ce = fx.kind == EffectKind::Custom && fx.custom >= 0 &&
                                                 (size_t)fx.custom < dl.customs().size()
                                             ? &dl.customs()[(size_t)fx.custom] : nullptr;
                // ...and its vertex stage over its mesh (C6), when it has one
                // that compiles: drawn instead of the one quad.
                const Program* vpr = ce && ce->vertex >= 0
                                         ? custom_vs_program(dl.shader(ce->vertex), dl.shader(fx.program))
                                         : nullptr;
                into(out, vpr ? *vpr : *pr);
                if (ce)
                    for (int k = 0; k < 3; ++k)
                    {
                        GLuint t = b.white;
                        if (ce->tex[k])
                            t = (GLuint)ce->tex[k];
                        else if (ce->key[k])
                        {
                            const int sp = dl.pass_of(ce->key[k]);
                            if (sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0)
                                t = b.targets[(size_t)made[(size_t)sp]].tex;
                        }
                        GLX(ActiveTexture)(GL_TEXTURE0 + 1 + k);
                        glBindTexture(GL_TEXTURE_2D, t);
                    }
                GLX(ActiveTexture)(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)si].tex);
                set_effect_uniforms(vpr ? *vpr : *pr, fx, tw, th, 0.0f, 0.0f, ce);
                if (vpr)
                {
                    float m[16];
                    ortho(0.0f, 0.0f, (float)tw, (float)th, true, m);
                    scale_columns_dp(m, ce->dp);
                    if (vpr->u_mat >= 0)
                        GLX(UniformMatrix4fv)(vpr->u_mat, 1, GL_FALSE, m);
                    std::vector<float> mesh;
                    effect_mesh(*ce, tw, th, mesh);
                    GLX(BindVertexArray)(b.fx_vao);
                    GLX(BindBuffer)(GL_ARRAY_BUFFER, b.fx_vbo);
                    GLX(BufferData)(GL_ARRAY_BUFFER, (GLsizeiptr)(mesh.size() * sizeof(float)), mesh.data(),
                                    GL_STREAM_DRAW);
                    GLX(EnableVertexAttribArray)(0);
                    GLX(EnableVertexAttribArray)(1);
                    GLX(DisableVertexAttribArray)(2);
                    GLX(VertexAttribPointer)(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (const void*)0);
                    GLX(VertexAttribPointer)(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                                             (const void*)(sizeof(float) * 2));
                    GLX(VertexAttrib4f)(2, 1.0f, 1.0f, 1.0f, 1.0f);
                    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(mesh.size() / 4));
                }
                else
                    draw_fx_quad(b, tw, th);
                result = out;
            }

            made[(size_t)cmd.tex_pass] = result;
            ++g_stats.effect_passes;
            glEnable(GL_BLEND);
            glEnable(GL_SCISSOR_TEST);
        }

        // layer.mipmap: the finished texture's mipmaps, before
        // the level above draws it back. A cached one has them already.
        for (size_t pi = 1; pi < passes.size(); ++pi)
        {
            if (passes[pi].depth != level || !passes[pi].mipmap || hit[pi] || made[pi] < 0)
                continue;
            glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)made[pi]].tex);
            GLX(GenerateMipmap)(GL_TEXTURE_2D);
        }
    }

    //-- keep what was drawn for next frame --------------------------------
    for (size_t pi = 1; pi < passes.size(); ++pi)
    {
        if (hit[pi] || made[pi] < 0)
            continue;
        b.cache[pi].key    = key[pi];
        b.cache[pi].target = made[pi];
        b.targets[(size_t)made[pi]].held = true;
    }
    trim_targets();

    //-- put it back ---------------------------------------------------------
    GLX(BindFramebuffer)(GL_FRAMEBUFFER, (GLuint)last_fbo);
    if (!keep)
    {
        // What a host's next glClear relies on even when it keeps nothing
        // else: no scissor, the whole framebuffer.
        glDisable(GL_SCISSOR_TEST);
        glViewport(0, 0, (GLsizei)fb_w, (GLsizei)fb_h);
        return;
    }
    GLX(UseProgram)((GLuint)last_program);
    for (int u = 3; u >= 0; --u)
    {
        GLX(ActiveTexture)(GL_TEXTURE0 + (GLenum)u);
        glBindTexture(GL_TEXTURE_2D, (GLuint)(u == 0 ? last_texture : last_units[u - 1]));
    }
    GLX(ActiveTexture)((GLenum)last_active);
    GLX(BindVertexArray)((GLuint)last_vao);
    GLX(BindBuffer)(GL_ARRAY_BUFFER, (GLuint)last_array_buffer);
    GLX(BlendEquationSeparate)((GLenum)last_blend_eq_rgb, (GLenum)last_blend_eq_alpha);
    GLX(BlendFuncSeparate)((GLenum)last_blend_src_rgb, (GLenum)last_blend_dst_rgb,
                           (GLenum)last_blend_src_alpha, (GLenum)last_blend_dst_alpha);
    if (was_blend)   glEnable(GL_BLEND);        else glDisable(GL_BLEND);
    if (was_cull)    glEnable(GL_CULL_FACE);    else glDisable(GL_CULL_FACE);
    if (was_depth)   glEnable(GL_DEPTH_TEST);   else glDisable(GL_DEPTH_TEST);
    if (was_stencil) glEnable(GL_STENCIL_TEST); else glDisable(GL_STENCIL_TEST);
    if (stencils)
        host_stencil.restore();
    if (was_scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    glViewport(last_viewport[0], last_viewport[1],
               (GLsizei)last_viewport[2], (GLsizei)last_viewport[3]);
    glScissor(last_scissor[0], last_scissor[1],
              (GLsizei)last_scissor[2], (GLsizei)last_scissor[3]);
}
#ifdef DIL_GPU_DISPATCH
} // namespace gl
#else
// For dil::video (D92 stage 4) where GL is the one backend (Android): dil_gpu.cpp's
// forwarders, GL's answers.
TextureId create_target_texture(int w, int h) { return create_texture(w, h, Format::RGBA8, nullptr); }
void*     native_device() { return nullptr; }
void*     native_texture(TextureId tex) { return (void*)(uintptr_t)tex; }
void*     command_buffer_before_frame() { return nullptr; }
#endif
} // namespace gpu
} // namespace dil
