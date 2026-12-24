// dil::gpu when a build carries more than one backend (DIL_GPU_DISPATCH): the
// Windows, Linux and Mac hosts and the preview. The public functions forward to OpenGL
// (dil_gl.cpp, dil::gpu::gl) or Direct3D 11 (dil_d3d11.cpp, dil::gpu::d3d11),
// whichever select() named. A build without the define never compiles this:
// dil_gl.cpp defines dil::gpu's functions itself and there is nothing to choose.

#ifdef DIL_GPU_DISPATCH

#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil.h"
#ifdef DIL_HAVE_D3D11
#include "dil/render/dil_d3d11.h"
#endif

namespace dil {
namespace gpu {

namespace gl {
bool init();
void shutdown();
void lost();
int  generation();
bool ready();
TextureId create_texture(int w, int h, Format fmt, const void* pixels);
void      update_texture(TextureId tex, int x, int y, int w, int h, Format fmt, const void* pixels);
void      destroy_texture(TextureId tex);
bool      make_mipmapped(TextureId tex);
void      render(const DrawList& dl, int fb_w, int fb_h);
bool      render_to_rgba(const DrawList& dl, int w, int h, std::vector<uint8_t>& rgba);
const FrameStats& last_stats();
} // namespace gl

#ifdef DIL_HAVE_D3D11
namespace d3d11 {
bool init();
void shutdown();
void lost();
int  generation();
bool ready();
TextureId create_texture(int w, int h, Format fmt, const void* pixels);
void      update_texture(TextureId tex, int x, int y, int w, int h, Format fmt, const void* pixels);
void      destroy_texture(TextureId tex);
bool      make_mipmapped(TextureId tex);
void      render(const DrawList& dl, int fb_w, int fb_h);
bool      render_to_rgba(const DrawList& dl, int w, int h, std::vector<uint8_t>& rgba);
const FrameStats& last_stats();
} // namespace d3d11
#endif

#ifdef DIL_HAVE_VULKAN
namespace vulkan {
bool init();
void shutdown();
void lost();
int  generation();
bool ready();
TextureId create_texture(int w, int h, Format fmt, const void* pixels);
void      update_texture(TextureId tex, int x, int y, int w, int h, Format fmt, const void* pixels);
void      destroy_texture(TextureId tex);
bool      make_mipmapped(TextureId tex);
void      render(const DrawList& dl, int fb_w, int fb_h);
bool      render_to_rgba(const DrawList& dl, int w, int h, std::vector<uint8_t>& rgba);
const FrameStats& last_stats();
void set_native_window(const NativeWindow& w);
bool frame_begin(int w, int h, float r, float g, float b, float a);
bool frame_end();
bool frame_read_rgb(int fb_h, int x, int y, int w, int h, std::vector<uint8_t>& rgb);
void simulate_loss();
void set_before_present_hook(void (*hook)());
void register_shader(const char* glsl, const unsigned* words, unsigned bytes);
void set_retained(bool on);
int  retained_age();
} // namespace vulkan
#endif

#ifdef DIL_HAVE_METAL
namespace metal {
bool init();
void shutdown();
void lost();
int  generation();
bool ready();
TextureId create_texture(int w, int h, Format fmt, const void* pixels);
void      update_texture(TextureId tex, int x, int y, int w, int h, Format fmt, const void* pixels);
void      destroy_texture(TextureId tex);
bool      make_mipmapped(TextureId tex);
void      render(const DrawList& dl, int fb_w, int fb_h);
bool      render_to_rgba(const DrawList& dl, int w, int h, std::vector<uint8_t>& rgba);
const FrameStats& last_stats();
void set_native_window(const NativeWindow& w);
bool frame_begin(int w, int h, float r, float g, float b, float a);
bool frame_end();
bool frame_read_rgb(int fb_h, int x, int y, int w, int h, std::vector<uint8_t>& rgb);
void simulate_loss();
void register_shader(const char* glsl, const char* msl);
void set_retained(bool on);
int  retained_age();
} // namespace metal
#endif

namespace {

// DIL_NO_GL (a Windows app that did not ask for OPENGL_FALLBACK,
// dil/cmake/dil_windows_optin.cmake): Direct3D 11 is the only backend, and
// nothing here names the OpenGL one, so the linker leaves it out.
#if defined(DIL_HAVE_D3D11) && defined(DIL_NO_GL)
Api g_api = Api::D3D11;
#else
Api g_api = Api::OpenGL;
#endif

#if defined(DIL_HAVE_METAL)
#define DIL_GPU_CALL(fn, ...) (g_api == Api::Metal ? metal::fn(__VA_ARGS__) : gl::fn(__VA_ARGS__))
#elif defined(DIL_HAVE_D3D11) && defined(DIL_NO_GL)
#define DIL_GPU_CALL(fn, ...) d3d11::fn(__VA_ARGS__)
#elif defined(DIL_HAVE_D3D11)
#define DIL_GPU_CALL(fn, ...) (g_api == Api::D3D11 ? d3d11::fn(__VA_ARGS__) : gl::fn(__VA_ARGS__))
#elif defined(DIL_HAVE_VULKAN)
#define DIL_GPU_CALL(fn, ...) (g_api == Api::Vulkan ? vulkan::fn(__VA_ARGS__) : gl::fn(__VA_ARGS__))
#else
#define DIL_GPU_CALL(fn, ...) gl::fn(__VA_ARGS__)
#endif

} // namespace

#ifdef DIL_HAVE_D3D11
namespace d3d11 {
TextureId create_target_texture(int w, int h);
void*     native_device();
void*     native_texture(TextureId tex);
} // namespace d3d11
#endif
#ifdef DIL_HAVE_METAL
namespace metal {
TextureId create_target_texture(int w, int h);
void*     native_device();
void*     native_texture(TextureId tex);
void*     command_buffer_before_frame();
} // namespace metal
#endif

TextureId create_target_texture(int w, int h)
{
#ifdef DIL_HAVE_D3D11
    if (g_api == Api::D3D11)
        return d3d11::create_target_texture(w, h);
#endif
#ifdef DIL_HAVE_METAL
    if (g_api == Api::Metal)
        return metal::create_target_texture(w, h);
#endif
#if defined(DIL_HAVE_D3D11) && defined(DIL_NO_GL)
    return 0;
#else
    return g_api == Api::OpenGL ? gl::create_texture(w, h, Format::RGBA8, nullptr) : 0;
#endif
}

void* native_device()
{
#ifdef DIL_HAVE_D3D11
    if (g_api == Api::D3D11)
        return d3d11::native_device();
#endif
#ifdef DIL_HAVE_METAL
    if (g_api == Api::Metal)
        return metal::native_device();
#endif
    return nullptr;
}

void* command_buffer_before_frame()
{
#ifdef DIL_HAVE_METAL
    if (g_api == Api::Metal)
        return metal::command_buffer_before_frame();
#endif
    return nullptr;
}

void* native_texture(TextureId tex)
{
#ifdef DIL_HAVE_D3D11
    if (g_api == Api::D3D11)
        return d3d11::native_texture(tex);
#endif
#ifdef DIL_HAVE_METAL
    if (g_api == Api::Metal)
        return metal::native_texture(tex);
#endif
    return g_api == Api::OpenGL ? (void*)(uintptr_t)tex : nullptr;
}

#if defined(DIL_HAVE_D3D11) && defined(DIL_NO_GL)
void select(Api) { g_api = Api::D3D11; }   // the one there is
#else
void select(Api api) { g_api = api; }
#endif
Api  selected() { return g_api; }

bool init() { return DIL_GPU_CALL(init); }
void shutdown() { DIL_GPU_CALL(shutdown); }
void lost() { DIL_GPU_CALL(lost); }
int  generation() { return DIL_GPU_CALL(generation); }
bool ready() { return DIL_GPU_CALL(ready); }

TextureId create_texture(int w, int h, Format fmt, const void* pixels)
{
    return DIL_GPU_CALL(create_texture, w, h, fmt, pixels);
}

void update_texture(TextureId tex, int x, int y, int w, int h, Format fmt, const void* pixels)
{
    DIL_GPU_CALL(update_texture, tex, x, y, w, h, fmt, pixels);
}

void destroy_texture(TextureId tex) { DIL_GPU_CALL(destroy_texture, tex); }
bool make_mipmapped(TextureId tex) { return DIL_GPU_CALL(make_mipmapped, tex); }
void render(const DrawList& dl, int fb_w, int fb_h) { DIL_GPU_CALL(render, dl, fb_w, fb_h); }

bool render_to_rgba(const DrawList& dl, int w, int h, std::vector<uint8_t>& rgba)
{
    return DIL_GPU_CALL(render_to_rgba, dl, w, h, rgba);
}

const FrameStats& last_stats() { return DIL_GPU_CALL(last_stats); }

#if (defined(__linux__) && !defined(__ANDROID__)) || defined(__APPLE__)
void set_native_window(const NativeWindow& w)
{
#if defined(DIL_HAVE_VULKAN)
    vulkan::set_native_window(w);
#elif defined(DIL_HAVE_METAL)
    metal::set_native_window(w);
#else
    (void)w;
#endif
}

bool frame_begin(int w, int h, float r, float g, float b, float a)
{
    // Before the frame opens: the one moment a backend that records a whole
    // frame (Vulkan, Metal) can render off screen. dil_grab.cpp's deferred
    // readbacks run here.
    ::dil::run_gpu_frame_begin_hook();
#ifdef DIL_HAVE_VULKAN
    if (g_api == Api::Vulkan)
    {
        // The glyph atlas's pending rows, while the frame is not yet recording: queued, they go in
        // at its head with every other upload. Left to render(), each band was uploaded on its own,
        // synchronously (the frame's command buffer being taken by then).
        run_before_render();
        return vulkan::frame_begin(w, h, r, g, b, a);
    }
#endif
#ifdef DIL_HAVE_METAL
    if (g_api == Api::Metal)
        return metal::frame_begin(w, h, r, g, b, a);
#endif
    return gl_begin(w, h, r, g, b, a);
}

bool frame_end()
{
#ifdef DIL_HAVE_VULKAN
    if (g_api == Api::Vulkan)
        return vulkan::frame_end();
#endif
#ifdef DIL_HAVE_METAL
    if (g_api == Api::Metal)
        return metal::frame_end();
#endif
    return true;
}

bool frame_read_rgb(int fb_h, int x, int y, int w, int h, std::vector<uint8_t>& rgb)
{
#ifdef DIL_HAVE_VULKAN
    if (g_api == Api::Vulkan)
        return vulkan::frame_read_rgb(fb_h, x, y, w, h, rgb);
#endif
#ifdef DIL_HAVE_METAL
    if (g_api == Api::Metal)
        return metal::frame_read_rgb(fb_h, x, y, w, h, rgb);
#endif
    return gl_read_rgb(fb_h, x, y, w, h, rgb);
}

bool owns_present() { return g_api == Api::Vulkan || g_api == Api::Metal; }

void simulate_loss()
{
#ifdef DIL_HAVE_VULKAN
    if (g_api == Api::Vulkan)
        vulkan::simulate_loss();
#endif
#ifdef DIL_HAVE_METAL
    if (g_api == Api::Metal)
        metal::simulate_loss();
#endif
}

void set_before_present_hook(void (*hook)())
{
#ifdef DIL_HAVE_VULKAN
    vulkan::set_before_present_hook(hook);
#else
    (void)hook;
#endif
}

void set_retained(bool on)
{
#ifdef DIL_HAVE_VULKAN
    if (g_api == Api::Vulkan)
        vulkan::set_retained(on);
#endif
#ifdef DIL_HAVE_METAL
    if (g_api == Api::Metal)
        metal::set_retained(on);
#endif
    (void)on;
}

int retained_age()
{
#ifdef DIL_HAVE_VULKAN
    if (g_api == Api::Vulkan)
        return vulkan::retained_age();
#endif
#ifdef DIL_HAVE_METAL
    if (g_api == Api::Metal)
        return metal::retained_age();
#endif
    return 0;
}
#endif

} // namespace gpu

#ifdef DIL_HAVE_VULKAN
void register_effect_spirv(const char* glsl, const unsigned* words, unsigned bytes)
{
    gpu::vulkan::register_shader(glsl, words, bytes);
}
#endif

#ifdef DIL_HAVE_METAL
void register_effect_msl(const char* glsl, const char* msl)
{
    gpu::metal::register_shader(glsl, msl);
}
#endif

#ifdef DIL_HAVE_D3D11
void register_effect_bytecode(const char* glsl, const unsigned char* code, unsigned size)
{
    gpu::d3d11::register_shader(glsl, code, size);
}
#else
void register_effect_bytecode(const char*, const unsigned char*, unsigned) {}
#endif

} // namespace dil

#endif // DIL_GPU_DISPATCH
