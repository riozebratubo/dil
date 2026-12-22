// dil::video's hardware route on Linux: VA-API decoding, each surface exported
// as DMABUFs, imported as EGL images and drawn into the element's texture by a
// small shader that also does the colour conversion, the rotation and, for HDR,
// the tone mapping. OpenGL only: under Vulkan there is no device here and videos
// decode on the CPU. Any step that fails makes the Player fall back to the CPU.

#include "dil/video/dil_video_player.h"

#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_log.h"
#include "dil/support/linux/dil_egl.h"

extern "C" {
#include <libavutil/hwcontext_drm.h>
}

#include <cstring>
#include <type_traits>

namespace dil {
namespace video {

namespace {

// DIL's Linux build links neither GL nor EGL and has no headers for them: what
// is used here is named by hand, as the rest of the Linux host does.
typedef unsigned GLenum;
typedef unsigned GLuint;
typedef int      GLint;
typedef int      GLsizei;
typedef unsigned char GLboolean;
typedef void*    GLeglImageOES;
typedef void*    EGLDisplay;
typedef void*    EGLContext;
typedef void*    EGLClientBuffer;
typedef void*    EGLImageKHR;
typedef int      EGLint;

const GLenum GL_TEXTURE_2D = 0x0DE1, GL_TEXTURE_MAG_FILTER = 0x2800, GL_TEXTURE_MIN_FILTER = 0x2801,
             GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803, GL_LINEAR = 0x2601, GL_CLAMP_TO_EDGE = 0x812F,
             GL_VERTEX_SHADER = 0x8B31, GL_FRAGMENT_SHADER = 0x8B30, GL_COMPILE_STATUS = 0x8B81, GL_LINK_STATUS = 0x8B82,
             GL_VERSION = 0x1F02, GL_FRAMEBUFFER = 0x8D40, GL_COLOR_ATTACHMENT0 = 0x8CE0,
             GL_FRAMEBUFFER_BINDING = 0x8CA6, GL_CURRENT_PROGRAM = 0x8B8D, GL_VERTEX_ARRAY_BINDING = 0x85B5,
             GL_ACTIVE_TEXTURE = 0x84E0, GL_VIEWPORT = 0x0BA2, GL_BLEND = 0x0BE2, GL_SCISSOR_TEST = 0x0C11,
             GL_STENCIL_TEST = 0x0B90, GL_DEPTH_TEST = 0x0B71, GL_TEXTURE0 = 0x84C0, GL_TEXTURE1 = 0x84C1,
             GL_TEXTURE_BINDING_2D = 0x8069, GL_TRIANGLE_STRIP = 5;
const GLboolean GL_FALSE_ = 0;

const EGLint EGL_NONE_ = 0x3038, EGL_WIDTH_ = 0x3057, EGL_HEIGHT_ = 0x3056, EGL_LINUX_DRM_FOURCC_EXT = 0x3271,
             EGL_DMA_BUF_PLANE0_FD_EXT = 0x3272, EGL_DMA_BUF_PLANE0_OFFSET_EXT = 0x3273,
             EGL_DMA_BUF_PLANE0_PITCH_EXT = 0x3274;
const unsigned EGL_LINUX_DMA_BUF_EXT = 0x3270;

constexpr uint32_t fourcc(char a, char b, char c, char d)
{
    return (uint32_t)(uint8_t)a | (uint32_t)(uint8_t)b << 8 | (uint32_t)(uint8_t)c << 16 | (uint32_t)(uint8_t)d << 24;
}
const uint32_t DRM_FORMAT_R8 = fourcc('R', '8', ' ', ' '), DRM_FORMAT_GR88 = fourcc('G', 'R', '8', '8'),
               DRM_FORMAT_R16 = fourcc('R', '1', '6', ' '), DRM_FORMAT_GR1616 = fourcc('G', 'R', '3', '2'),
               DRM_FORMAT_P010 = fourcc('P', '0', '1', '0');

AVBufferRef* g_device_ref = nullptr;
bool         g_tried      = false;

#define DIL_GL_FNS(F)                                                                                       \
    F(GLuint(GLenum), glCreateShader) F(void(GLuint, GLsizei, const char* const*, const GLint*), glShaderSource) \
    F(void(GLuint), glCompileShader) F(void(GLuint, GLenum, GLint*), glGetShaderiv)                          \
    F(GLuint(), glCreateProgram) F(void(GLuint, GLuint), glAttachShader)                                     \
    F(void(GLuint), glLinkProgram) F(void(GLuint, GLenum, GLint*), glGetProgramiv)                           \
    F(void(GLuint), glUseProgram) F(GLint(GLuint, const char*), glGetUniformLocation)                        \
    F(void(GLint, GLint), glUniform1i) F(void(GLint, GLsizei, GLboolean, const float*), glUniformMatrix2fv)  \
    F(void(GLsizei, GLuint*), glGenTextures) F(void(GLenum, GLuint), glBindTexture)                          \
    F(void(GLenum, GLenum, GLint), glTexParameteri) F(void(GLenum), glActiveTexture)                         \
    F(void(GLsizei, GLuint*), glGenFramebuffers) F(void(GLenum, GLuint), glBindFramebuffer)                  \
    F(void(GLenum, GLenum, GLenum, GLuint, GLint), glFramebufferTexture2D)                                   \
    F(void(GLsizei, GLuint*), glGenVertexArrays) F(void(GLuint), glBindVertexArray)                          \
    F(void(GLint, GLint, GLsizei, GLsizei), glViewport) F(void(GLenum), glDisable) F(void(GLenum), glEnable) \
    F(GLboolean(GLenum), glIsEnabled) F(void(GLenum, GLint*), glGetIntegerv)                                 \
    F(void(GLenum, GLint, GLsizei), glDrawArrays) F(const unsigned char*(GLenum), glGetString)               \
    F(void(GLenum, GLeglImageOES), glEGLImageTargetTexture2DOES)                                             \
    F(void(GLuint), glDeleteShader) F(void(GLuint), glDeleteProgram)                                         \
    F(void(GLsizei, const GLuint*), glDeleteTextures) F(void(GLsizei, const GLuint*), glDeleteFramebuffers)  \
    F(void(GLsizei, const GLuint*), glDeleteVertexArrays)

struct Gl
{
#define DIL_GL_MEMBER(sig, name) std::add_pointer_t<sig> name = nullptr;
    DIL_GL_FNS(DIL_GL_MEMBER)
#undef DIL_GL_MEMBER
    EGLImageKHR (*CreateImage)(EGLDisplay, EGLContext, unsigned, EGLClientBuffer, const EGLint*) = nullptr;
    unsigned (*DestroyImage)(EGLDisplay, EGLImageKHR) = nullptr;
    EGLDisplay (*GetDisplay)() = nullptr;
    bool ok = false;
};

const Gl& gl()
{
    static Gl g;
    static bool done = false;
    if (done)
        return g;
    done = true;
    bool all = true;
#define DIL_GL_LOAD(sig, name)                                              \
    g.name = (std::add_pointer_t<sig>)desktop::lx::egl::get_proc(#name);    \
    all    = all && g.name != nullptr;
    DIL_GL_FNS(DIL_GL_LOAD)
#undef DIL_GL_LOAD
    g.CreateImage  = (decltype(g.CreateImage))desktop::lx::egl::get_proc("eglCreateImageKHR");
    g.DestroyImage = (decltype(g.DestroyImage))desktop::lx::egl::get_proc("eglDestroyImageKHR");
    g.GetDisplay   = (decltype(g.GetDisplay))desktop::lx::egl::get_proc("eglGetCurrentDisplay");
    g.ok           = all && g.CreateImage && g.DestroyImage && g.GetDisplay;
    return g;
}

const char kFragBody[] = R"(
uniform sampler2D uY;
uniform sampler2D uUV;
uniform int uSpace;   // 0 BT.601, 1 BT.709, 2 BT.2020
uniform int uFull;
uniform int uTransfer;   // 0 SDR, 1 PQ, 2 HLG
vec3 pq(vec3 e)
{
    const float m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    vec3 p = pow(max(e, vec3(0.0)), vec3(1.0 / m2));
    return pow(max(p - c1, vec3(0.0)) / (c2 - c3 * p), vec3(1.0 / m1)) * 10000.0 / 203.0;
}
vec3 hlg(vec3 e)
{
    const float a = 0.17883277, b = 0.28466892, c = 0.55991073;
    vec3 s = mix(e * e / 3.0, (exp((e - c) / a) + b) / 12.0, step(0.5, e));
    return pow(s, vec3(1.2)) * 1000.0 / 203.0;
}
vec3 tone(vec3 c)
{
    const float peak = 1000.0 / 203.0;
    c = max(mat3(1.6605, -0.1246, -0.0182, -0.5876, 1.1329, -0.1006, -0.0728, -0.0083, 1.1187) * c, vec3(0.0));
    c = c * (1.0 + c / (peak * peak)) / (1.0 + c);
    return mix(12.92 * c, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}
void main()
{
    float y = texture(uY, vUv).r;
    vec2 uv = texture(uUV, vUv).rg - vec2(0.5);
    if (uFull == 0) { y = (y - 16.0 / 255.0) * 255.0 / 219.0; uv *= 255.0 / 224.0; }
    float kr = uSpace == 0 ? 0.299 : uSpace == 1 ? 0.2126 : 0.2627;
    float kb = uSpace == 0 ? 0.114 : uSpace == 1 ? 0.0722 : 0.0593;
    float kg = 1.0 - kr - kb;
    vec3 rgb = vec3(y + (2.0 - 2.0 * kr) * uv.y,
                    y - (kb * (2.0 - 2.0 * kb) * uv.x + kr * (2.0 - 2.0 * kr) * uv.y) / kg,
                    y + (2.0 - 2.0 * kb) * uv.x);
    if (uTransfer == 1) rgb = tone(pq(rgb));
    else if (uTransfer == 2) rgb = tone(hlg(rgb));
    fragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);
}
)";

const char kVert[] = R"(
out vec2 vUv;
uniform mat2 uTurn;
void main()
{
    vec2 p = vec2(float((gl_VertexID & 1) * 2 - 1), float((gl_VertexID & 2) - 1));
    vec2 t = uTurn * p;
    vUv = t * 0.5 + 0.5;
    gl_Position = vec4(p, 0.0, 1.0);
}
)";

struct Blit
{
    unsigned program = 0, fbo = 0, vao = 0, tex[2] = { 0, 0 };
    int      u_y = -1, u_uv = -1, u_space = -1, u_full = -1, u_transfer = -1, u_turn = -1;
    bool     failed = false;
};

unsigned compile(const Gl& g, GLenum kind, const char* header, const char* body)
{
    const unsigned s      = g.glCreateShader(kind);
    const char*    src[2] = { header, body };
    g.glShaderSource(s, 2, src, nullptr);
    g.glCompileShader(s);
    GLint ok = 0;
    g.glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok)
        g.glDeleteShader(s);
    return ok ? s : 0;
}

bool make_program(const Gl& g, Blit& b)
{
    const char* version = (const char*)g.glGetString(GL_VERSION);
    const bool  es      = version && std::strstr(version, "OpenGL ES");
    const char* vh = es ? "#version 300 es\nprecision highp float;\n" : "#version 330 core\n";
    const char* fh = es ? "#version 300 es\nprecision highp float;\nin vec2 vUv;\nout vec4 fragColor;\n"
                        : "#version 330 core\nin vec2 vUv;\nout vec4 fragColor;\n";
    const unsigned vs = compile(g, GL_VERTEX_SHADER, vh, kVert);
    const unsigned fs = compile(g, GL_FRAGMENT_SHADER, fh, kFragBody);
    if (!vs || !fs)
    {
        if (vs)
            g.glDeleteShader(vs);
        if (fs)
            g.glDeleteShader(fs);
        return false;
    }
    b.program = g.glCreateProgram();
    g.glAttachShader(b.program, vs);
    g.glAttachShader(b.program, fs);
    g.glLinkProgram(b.program);
    // The program keeps them while it lives; they go with it.
    g.glDeleteShader(vs);
    g.glDeleteShader(fs);
    GLint ok = 0;
    g.glGetProgramiv(b.program, GL_LINK_STATUS, &ok);
    if (!ok)
        return false;
    b.u_y        = g.glGetUniformLocation(b.program, "uY");
    b.u_uv       = g.glGetUniformLocation(b.program, "uUV");
    b.u_space    = g.glGetUniformLocation(b.program, "uSpace");
    b.u_full     = g.glGetUniformLocation(b.program, "uFull");
    b.u_transfer = g.glGetUniformLocation(b.program, "uTransfer");
    b.u_turn     = g.glGetUniformLocation(b.program, "uTurn");
    g.glGenFramebuffers(1, &b.fbo);
    g.glGenVertexArrays(1, &b.vao);
    g.glGenTextures(2, b.tex);
    for (int i = 0; i < 2; ++i)
    {
        g.glBindTexture(GL_TEXTURE_2D, b.tex[i]);
        g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        g.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    return true;
}

// One plane of a DRM frame as an EGL image.
EGLImageKHR import_plane(const Gl& g, EGLDisplay dpy, const AVDRMFrameDescriptor* d, int layer, int plane, uint32_t fourcc,
                         int w, int h)
{
    const AVDRMPlaneDescriptor&  p   = d->layers[layer].planes[plane];
    const AVDRMObjectDescriptor& obj = d->objects[p.object_index];
    EGLint attrs[] = {
        EGL_WIDTH_,                 w,
        EGL_HEIGHT_,                h,
        EGL_LINUX_DRM_FOURCC_EXT,   (EGLint)fourcc,
        EGL_DMA_BUF_PLANE0_FD_EXT,  obj.fd,
        EGL_DMA_BUF_PLANE0_OFFSET_EXT, (EGLint)p.offset,
        EGL_DMA_BUF_PLANE0_PITCH_EXT,  (EGLint)p.pitch,
        EGL_NONE_
    };
    return g.CreateImage(dpy, nullptr, EGL_LINUX_DMA_BUF_EXT, nullptr, attrs);
}

} // namespace

AVPixelFormat  hw_pixel_format() { return AV_PIX_FMT_VAAPI; }
AVHWDeviceType hw_device_type() { return AV_HWDEVICE_TYPE_VAAPI; }

AVBufferRef* hw_device_for_renderer()
{
    const Ff* f = ff();
    if (!f || gpu::selected() != gpu::Api::OpenGL)
        return nullptr;
    if (!g_tried)
    {
        g_tried = true;
        if (f->av_hwdevice_ctx_create(&g_device_ref, AV_HWDEVICE_TYPE_VAAPI, nullptr, nullptr, 0) < 0)
        {
            g_device_ref = nullptr;
            ::dil::log_info("video", "no VA-API device: videos decode on the CPU");
        }
    }
    return g_device_ref ? f->av_buffer_ref(g_device_ref) : nullptr;
}

// The frame thread converts each frame (hw_blit()): DMABUFs are imported into
// the renderer's own GL context, which is not shared with the decoders.
bool hw_converts() { return false; }
AVBufferRef* hw_device_for_decoder() { return nullptr; }   // hw_device_for_renderer()'s is the one
bool hw_convert(void*&, const AVFrame*, int, int, int, Frame&) { return false; }
void hw_convert_free(void*& state) { state = nullptr; }
bool hw_present_shared(void*&, const Frame&, TextureId) { return false; }

const char* hw_decoder_name(AVCodecID) { return nullptr; }

bool hw_blit(void*& state, AVFrame* frame, AVBufferRef*, TextureId target, int w, int h, int rotation)
{
    const Ff* f = ff();
    const Gl& g = gl();
    if (!f || !g.ok)
        return false;
    Blit* b = (Blit*)state;
    if (!b)
    {
        b = new Blit();
        state = b;
        if (!make_program(g, *b))
            b->failed = true;
    }
    if (b->failed)
        return false;

    AVFrame* drm = f->av_frame_alloc();
    drm->format  = AV_PIX_FMT_DRM_PRIME;
    if (f->av_hwframe_map(drm, frame, AV_HWFRAME_MAP_READ) < 0)
    {
        f->av_frame_free(&drm);
        return false;
    }
    const AVDRMFrameDescriptor* d = (const AVDRMFrameDescriptor*)drm->data[0];

    // NV12 / P010: one layer of two planes, or a layer for each.
    const bool ten   = d->layers[0].format == DRM_FORMAT_P010 || d->layers[0].format == DRM_FORMAT_R16;
    const uint32_t y_fourcc  = ten ? DRM_FORMAT_R16 : DRM_FORMAT_R8;
    const uint32_t uv_fourcc = ten ? DRM_FORMAT_GR1616 : DRM_FORMAT_GR88;
    const int uv_layer = d->nb_layers >= 2 ? 1 : 0;
    const int uv_plane = d->nb_layers >= 2 ? 0 : 1;

    EGLDisplay  dpy    = g.GetDisplay();
    EGLImageKHR images[2] = {
        import_plane(g, dpy, d, 0, 0, y_fourcc, frame->width, frame->height),
        import_plane(g, dpy, d, uv_layer, uv_plane, uv_fourcc, (frame->width + 1) / 2, (frame->height + 1) / 2),
    };
    bool ok = images[0] != nullptr && images[1] != nullptr;
    if (ok)
    {
        // Saves and restores what it touches: the renderer finds the state as it left it.
        GLint fbo = 0, program = 0, vao = 0, active = 0, tex0 = 0, tex1 = 0, viewport[4] = {};
        g.glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
        g.glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        g.glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
        g.glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
        g.glGetIntegerv(GL_VIEWPORT, viewport);
        const GLboolean blend = g.glIsEnabled(GL_BLEND), scissor = g.glIsEnabled(GL_SCISSOR_TEST),
                        stencil = g.glIsEnabled(GL_STENCIL_TEST), depth = g.glIsEnabled(GL_DEPTH_TEST);
        g.glDisable(GL_BLEND);
        g.glDisable(GL_SCISSOR_TEST);
        g.glDisable(GL_STENCIL_TEST);
        g.glDisable(GL_DEPTH_TEST);

        g.glActiveTexture(GL_TEXTURE1);
        g.glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex1);
        g.glBindTexture(GL_TEXTURE_2D, b->tex[1]);
        g.glEGLImageTargetTexture2DOES(GL_TEXTURE_2D, (GLeglImageOES)images[1]);
        g.glActiveTexture(GL_TEXTURE0);
        g.glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex0);
        g.glBindTexture(GL_TEXTURE_2D, b->tex[0]);
        g.glEGLImageTargetTexture2DOES(GL_TEXTURE_2D, (GLeglImageOES)images[0]);

        g.glBindFramebuffer(GL_FRAMEBUFFER, b->fbo);
        g.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                                 (unsigned)(uintptr_t)gpu::native_texture(target), 0);
        g.glViewport(0, 0, w, h);
        g.glUseProgram(b->program);
        g.glBindVertexArray(b->vao);
        g.glUniform1i(b->u_y, 0);
        g.glUniform1i(b->u_uv, 1);
        const int space = frame->colorspace == AVCOL_SPC_BT2020_NCL || frame->colorspace == AVCOL_SPC_BT2020_CL ? 2
                          : frame->colorspace == AVCOL_SPC_BT709                                                ? 1
                          : frame->colorspace == AVCOL_SPC_BT470BG || frame->colorspace == AVCOL_SPC_SMPTE170M  ? 0
                          : frame->height >= 720                                                                ? 1
                                                                                                                : 0;
        g.glUniform1i(b->u_space, space);
        g.glUniform1i(b->u_full, frame->color_range == AVCOL_RANGE_JPEG ? 1 : 0);
        g.glUniform1i(b->u_transfer, frame->color_trc == AVCOL_TRC_SMPTE2084 ? 1 : frame->color_trc == AVCOL_TRC_ARIB_STD_B67 ? 2 : 0);
        // From the target's position to the frame's, in [-1, 1], column by
        // column. Row 0 of both is the picture's top and sits at clip y = -1, so
        // no flip is in here; a turn is a rotation (determinant 1), and these
        // were reflections: every rotated video came out mirrored.
        float turn[4] = { 1, 0, 0, 1 };
        if (rotation == 90)       { turn[0] = 0;  turn[1] = -1; turn[2] = 1;  turn[3] = 0;  }
        else if (rotation == 180) { turn[0] = -1; turn[1] = 0;  turn[2] = 0;  turn[3] = -1; }
        else if (rotation == 270) { turn[0] = 0;  turn[1] = 1;  turn[2] = -1; turn[3] = 0;  }
        g.glUniformMatrix2fv(b->u_turn, 1, GL_FALSE_, turn);
        g.glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

        g.glBindTexture(GL_TEXTURE_2D, (GLuint)tex0);
        g.glActiveTexture(GL_TEXTURE1);
        g.glBindTexture(GL_TEXTURE_2D, (GLuint)tex1);
        g.glActiveTexture((GLenum)active);
        g.glBindVertexArray((GLuint)vao);
        g.glUseProgram((GLuint)program);
        g.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fbo);
        g.glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        if (blend)   g.glEnable(GL_BLEND);
        if (scissor) g.glEnable(GL_SCISSOR_TEST);
        if (stencil) g.glEnable(GL_STENCIL_TEST);
        if (depth)   g.glEnable(GL_DEPTH_TEST);
    }
    for (EGLImageKHR im : images)
        if (im != nullptr)
            g.DestroyImage(dpy, im);
    f->av_frame_free(&drm);
    return ok;
}

void hw_blit_free(void*& state, bool context_alive)
{
    Blit* b = (Blit*)state;
    state   = nullptr;
    if (!b)
        return;
    // Every Video made one of these: without this, each one played left a
    // program, a framebuffer, a vertex array and two textures behind, the
    // textures still holding the last frame's DMABUFs (a decoded picture's
    // worth of video memory each). After a lost context the names are no
    // longer ours to delete.
    const Gl& g = gl();
    if (context_alive && g.ok)
    {
        if (b->program)
            g.glDeleteProgram(b->program);
        if (b->fbo)
            g.glDeleteFramebuffers(1, &b->fbo);
        if (b->vao)
            g.glDeleteVertexArrays(1, &b->vao);
        if (b->tex[0] || b->tex[1])
            g.glDeleteTextures(2, b->tex);
    }
    delete b;
}

} // namespace video
} // namespace dil
