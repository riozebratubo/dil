// dil::video's hardware route on Android (D92 stage 4): FFmpeg's MediaCodec
// decoders (h264_mediacodec, ...: the NDK's codec), rendering into an
// AImageReader's window -- one a Player, the device's native_window -- whose images
// are AHardwareBuffers, imported as EGL images and drawn into the element's texture
// through an external sampler, which converts the colours itself. A small shader
// turns the picture and keeps the crop. OpenGL ES only, and Android 8 (API 26: the
// reader's hardware buffers) and later: elsewhere videos decode on the CPU. Any step
// that fails makes the Player fall back to the CPU.
//
// rdil: rdil-video's gpu_mediacodec.rs.

#include "dil/video/dil_video_player.h"

#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_log.h"

extern "C" {
#include <libavcodec/mediacodec.h>
#include <libavutil/hwcontext_mediacodec.h>
}

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>   // after gl3.h: its types
#include <android/hardware_buffer.h>
#include <android/native_window.h>
#include <dlfcn.h>
#include <time.h>

#include <map>
#include <mutex>

namespace dil {
namespace video {

namespace {

// The NDK's image reader, API 26: looked up at run time (DIL's floor is 24).
typedef struct AImageReader AImageReader;
typedef struct AImage       AImage;
struct ReaderApi
{
    int (*newWithUsage)(int32_t, int32_t, int32_t, uint64_t, int32_t, AImageReader**) = nullptr;
    void (*del)(AImageReader*)                                                          = nullptr;
    int (*getWindow)(AImageReader*, ANativeWindow**)                                    = nullptr;
    int (*acquireLatest)(AImageReader*, AImage**)                                       = nullptr;
    void (*imageDelete)(AImage*)                                                        = nullptr;
    int (*getHardwareBuffer)(const AImage*, AHardwareBuffer**)                          = nullptr;
    int (*getCropRect)(const AImage*, struct ACropRect*)                                = nullptr;
    int (*getWidth)(const AImage*, int32_t*)                                            = nullptr;
    int (*getHeight)(const AImage*, int32_t*)                                           = nullptr;
    EGLClientBuffer (*nativeClientBuffer)(const AHardwareBuffer*)                       = nullptr;
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC imageTarget                                     = nullptr;
    PFNEGLCREATEIMAGEKHRPROC            createImage                                     = nullptr;
    PFNEGLDESTROYIMAGEKHRPROC           destroyImage                                    = nullptr;
    bool ok = false;
};

struct ACropRect
{
    int32_t left, top, right, bottom;
};

const ReaderApi& api()
{
    static const ReaderApi a = [] {
        ReaderApi r;
        void*     lib = dlopen("libmediandk.so", RTLD_NOW);
        if (!lib)
            return r;
        r.newWithUsage      = (decltype(r.newWithUsage))dlsym(lib, "AImageReader_newWithUsage");
        r.del               = (decltype(r.del))dlsym(lib, "AImageReader_delete");
        r.getWindow         = (decltype(r.getWindow))dlsym(lib, "AImageReader_getWindow");
        r.acquireLatest     = (decltype(r.acquireLatest))dlsym(lib, "AImageReader_acquireLatestImage");
        r.imageDelete       = (decltype(r.imageDelete))dlsym(lib, "AImage_delete");
        r.getHardwareBuffer = (decltype(r.getHardwareBuffer))dlsym(lib, "AImage_getHardwareBuffer");
        r.getCropRect       = (decltype(r.getCropRect))dlsym(lib, "AImage_getCropRect");
        r.getWidth          = (decltype(r.getWidth))dlsym(lib, "AImage_getWidth");
        r.getHeight         = (decltype(r.getHeight))dlsym(lib, "AImage_getHeight");
        r.nativeClientBuffer =
            (decltype(r.nativeClientBuffer))eglGetProcAddress("eglGetNativeClientBufferANDROID");
        r.imageTarget  = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
        r.createImage  = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
        r.destroyImage = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
        r.ok = r.createImage && r.destroyImage && r.newWithUsage && r.del && r.getWindow && r.acquireLatest && r.imageDelete && r.getHardwareBuffer &&
               r.getCropRect && r.getWidth && r.getHeight && r.nativeClientBuffer && r.imageTarget;
        return r;
    }();
    return a;
}

const int32_t  kPrivateFormat = 0x22;   // AIMAGE_FORMAT_PRIVATE: the decoder's own layout
const uint64_t kGpuSampled    = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;
const int32_t  kMaxImages     = 4;

// The readers by their window: the frame thread finds a Player's from its device.
std::mutex                             g_lock;
std::map<ANativeWindow*, AImageReader*> g_readers;

void free_device(AVHWDeviceContext* dc)
{
    AVMediaCodecDeviceContext* mc = (AVMediaCodecDeviceContext*)dc->hwctx;
    AImageReader*              r  = nullptr;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        auto it = g_readers.find((ANativeWindow*)mc->native_window);
        if (it != g_readers.end())
        {
            r = it->second;
            g_readers.erase(it);
        }
    }
    if (r)
        api().del(r);
}

const char kVert[] = R"(#version 300 es
out vec2 vUv;
uniform mat2 uTurn;
uniform vec4 uCrop;   // the picture's part of the buffer: x0, y0, x1, y1 in [0, 1]
void main()
{
    vec2 p = vec2(float((gl_VertexID & 1) * 2 - 1), float((gl_VertexID & 2) - 1));
    vec2 t = uTurn * p * 0.5 + 0.5;
    vUv = mix(uCrop.xy, uCrop.zw, t);
    gl_Position = vec4(p, 0.0, 1.0);
}
)";

const char kFrag[] = R"(#version 300 es
#extension GL_OES_EGL_image_external_essl3 : require
precision mediump float;
in vec2 vUv;
out vec4 fragColor;
uniform samplerExternalOES uTex;
void main() { fragColor = vec4(texture(uTex, vUv).rgb, 1.0); }
)";

struct Blit
{
    GLuint  program = 0, fbo = 0, vao = 0, tex = 0;
    GLint   u_turn = -1, u_crop = -1;
    AImage* held    = nullptr;   // the last frame's image: let go at the next, when the GPU is past it
    bool    failed  = false;
};

GLuint compile(GLenum kind, const char* src)
{
    GLuint s = glCreateShader(kind);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[512] = {};
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        ::dil::log_error("video", "the MediaCodec shader did not compile: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

bool make(Blit& b)
{
    const GLuint vs = compile(GL_VERTEX_SHADER, kVert), fs = vs ? compile(GL_FRAGMENT_SHADER, kFrag) : 0;
    if (!vs || !fs)
        return false;
    b.program = glCreateProgram();
    glAttachShader(b.program, vs);
    glAttachShader(b.program, fs);
    glLinkProgram(b.program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(b.program, GL_LINK_STATUS, &ok);
    if (!ok)
        return false;
    b.u_turn = glGetUniformLocation(b.program, "uTurn");
    b.u_crop = glGetUniformLocation(b.program, "uCrop");
    glGenFramebuffers(1, &b.fbo);
    glGenVertexArrays(1, &b.vao);
    glGenTextures(1, &b.tex);
    GLint bound = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_EXTERNAL_OES, &bound);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, b.tex);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, (GLuint)bound);
    return true;
}

int64_t now_ms()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

} // namespace

AVPixelFormat  hw_pixel_format() { return AV_PIX_FMT_MEDIACODEC; }
AVHWDeviceType hw_device_type() { return AV_HWDEVICE_TYPE_MEDIACODEC; }

const char* hw_decoder_name(AVCodecID id)
{
    switch (id)
    {
    case AV_CODEC_ID_H264: return "h264_mediacodec";
    case AV_CODEC_ID_HEVC: return "hevc_mediacodec";
    case AV_CODEC_ID_VP9: return "vp9_mediacodec";
    case AV_CODEC_ID_AV1: return "av1_mediacodec";
    case AV_CODEC_ID_MPEG2VIDEO: return "mpeg2_mediacodec";
    case AV_CODEC_ID_MPEG4: return "mpeg4_mediacodec";
    default: return nullptr;
    }
}

// A device a Player: each decoder renders into a window of its own, its reader's.
AVBufferRef* hw_device_for_renderer()
{
    const Ff* f = ff();
    if (!f || !api().ok)
        return nullptr;
#ifdef DIL_GPU_DISPATCH
    if (gpu::selected() != gpu::Api::OpenGL)
        return nullptr;
#endif
    AImageReader* reader = nullptr;
    ANativeWindow* win   = nullptr;
    // The size is a hint: the decoder's buffers have their own.
    if (api().newWithUsage(16, 16, kPrivateFormat, kGpuSampled, kMaxImages, &reader) != 0 || !reader ||
        api().getWindow(reader, &win) != 0 || !win)
    {
        if (reader)
            api().del(reader);
        ::dil::log_info("video", "no image reader: videos decode on the CPU");
        return nullptr;
    }
    AVBufferRef* ref = f->av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_MEDIACODEC);
    if (!ref)
    {
        api().del(reader);
        return nullptr;
    }
    AVHWDeviceContext* dc = (AVHWDeviceContext*)ref->data;
    ((AVMediaCodecDeviceContext*)dc->hwctx)->native_window = win;
    dc->free = &free_device;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        g_readers[win] = reader;
    }
    if (f->av_hwdevice_ctx_init(ref) < 0)
        f->av_buffer_unref(&ref);   // free_device lets the reader go
    return ref;
}

// The frame thread draws each frame (hw_blit()), in the renderer's own context.
bool hw_converts() { return false; }
AVBufferRef* hw_device_for_decoder() { return nullptr; }   // hw_device_for_renderer()'s is the one
bool hw_convert(void*&, const AVFrame*, int, int, int, Frame&) { return false; }
void hw_convert_free(void*& state) { state = nullptr; }
bool hw_present_shared(void*&, const Frame&, TextureId) { return false; }

bool hw_blit(void*& state, AVFrame* frame, AVBufferRef* device, TextureId target, int w, int h, int rotation)
{
    const ReaderApi& a = api();
    if (!device || !frame->data[3] || !a.ok)
        return false;
    AImageReader* reader = nullptr;
    {
        AVMediaCodecDeviceContext*  mc = (AVMediaCodecDeviceContext*)((AVHWDeviceContext*)device->data)->hwctx;
        std::lock_guard<std::mutex> hold(g_lock);
        auto it = g_readers.find((ANativeWindow*)mc->native_window);
        if (it != g_readers.end())
            reader = it->second;
    }
    if (!reader)
        return false;
    Blit* b = (Blit*)state;
    if (!b)
    {
        b     = new Blit();
        state = b;
        if (!make(*b))
            b->failed = true;
    }
    if (b->failed)
        return false;

    // The decoder's buffer to its window; the image comes to the reader a moment later.
    const Ff* f = ff();
    if (!f || f->av_mediacodec_release_buffer((AVMediaCodecBuffer*)frame->data[3], 1) < 0)
        return false;
    AImage*       img = nullptr;
    const int64_t until = now_ms() + 100;
    while (a.acquireLatest(reader, &img) != 0 || !img)
    {
        img = nullptr;
        if (now_ms() > until)
            return false;
        timespec nap = { 0, 1000000 };
        nanosleep(&nap, nullptr);
    }
    AHardwareBuffer* hb = nullptr;
    int32_t          bw = 0, bh = 0;
    ACropRect        crop = { 0, 0, 0, 0 };
    a.getHardwareBuffer(img, &hb);
    a.getWidth(img, &bw);
    a.getHeight(img, &bh);
    a.getCropRect(img, &crop);
    EGLDisplay  dpy   = eglGetCurrentDisplay();
    EGLint      attrs[] = { EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE };
    EGLImageKHR image = hb && bw > 0 && bh > 0 ? a.createImage(dpy, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID,
                                                                    a.nativeClientBuffer(hb), attrs)
                                               : EGL_NO_IMAGE_KHR;
    if (image == EGL_NO_IMAGE_KHR)
    {
        a.imageDelete(img);
        return false;
    }

    // Saves and restores what it touches: the renderer finds the state as it left it.
    GLint fbo = 0, program = 0, vao = 0, active = 0, ext = 0, viewport[4] = {};
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    glGetIntegerv(GL_VIEWPORT, viewport);
    const GLboolean blend = glIsEnabled(GL_BLEND), scissor = glIsEnabled(GL_SCISSOR_TEST),
                    stencil = glIsEnabled(GL_STENCIL_TEST), depth = glIsEnabled(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_DEPTH_TEST);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_EXTERNAL_OES, &ext);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, b->tex);
    a.imageTarget(GL_TEXTURE_EXTERNAL_OES, (GLeglImageOES)image);

    glBindFramebuffer(GL_FRAMEBUFFER, b->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           (GLuint)(uintptr_t)gpu::native_texture(target), 0);
    const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (ok)
    {
        glViewport(0, 0, w, h);
        glUseProgram(b->program);
        glBindVertexArray(b->vao);
        glUniform1i(glGetUniformLocation(b->program, "uTex"), 0);
        // From the target's position to the frame's, as dil_video_vaapi.cpp's: row 0 of both
        // is the picture's top.
        float turn[4] = { 1, 0, 0, 1 };
        if (rotation == 90)       { turn[0] = 0;  turn[1] = -1; turn[2] = 1;  turn[3] = 0;  }
        else if (rotation == 180) { turn[0] = -1; turn[1] = 0;  turn[2] = 0;  turn[3] = -1; }
        else if (rotation == 270) { turn[0] = 0;  turn[1] = 1;  turn[2] = -1; turn[3] = 0;  }
        glUniformMatrix2fv(b->u_turn, 1, GL_FALSE, turn);
        const bool has_crop = crop.right > crop.left && crop.bottom > crop.top;
        glUniform4f(b->u_crop, has_crop ? (float)crop.left / (float)bw : 0.0f,
                    has_crop ? (float)crop.top / (float)bh : 0.0f, has_crop ? (float)crop.right / (float)bw : 1.0f,
                    has_crop ? (float)crop.bottom / (float)bh : 1.0f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    glBindTexture(GL_TEXTURE_EXTERNAL_OES, (GLuint)ext);
    glActiveTexture((GLenum)active);
    glBindVertexArray((GLuint)vao);
    glUseProgram((GLuint)program);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fbo);
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    if (blend)   glEnable(GL_BLEND);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    if (stencil) glEnable(GL_STENCIL_TEST);
    if (depth)   glEnable(GL_DEPTH_TEST);
    a.destroyImage(dpy, image);   // the texture keeps what it was given
    // The previous image back to the reader: the GPU is past it now. This one stays until the next.
    if (b->held)
        a.imageDelete(b->held);
    b->held = img;
    return ok;
}

void hw_blit_free(void*& state, bool context_alive)
{
    Blit* b = (Blit*)state;
    state   = nullptr;
    if (!b)
        return;
    if (b->held)
        api().imageDelete(b->held);
    if (context_alive)
    {
        if (b->program)
            glDeleteProgram(b->program);
        if (b->fbo)
            glDeleteFramebuffers(1, &b->fbo);
        if (b->vao)
            glDeleteVertexArrays(1, &b->vao);
        if (b->tex)
            glDeleteTextures(1, &b->tex);
    }
    delete b;
}

} // namespace video
} // namespace dil
