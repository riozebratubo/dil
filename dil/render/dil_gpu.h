// DIL - the graphics backend: the seam between the draw list and the GPU.
//
// Two implementations behind one interface: dil_gl.cpp, covering GLES 3 on the
// device and desktop GL 3.3 -- one shader pair, one vertex format, one set of
// calls -- and, on Windows, dil_d3d11.cpp (Direct3D 11); Linux adds
// dil_vulkan.cpp and the Mac dil_metal.mm. A build links the one
// it needs and nothing dispatches (Android, tests); a Windows host or the
// preview builds with DIL_GPU_DISPATCH, links both, and picks at startup with
// select(). The callers never name either API.
//
// Everything DIL puts on the GPU goes through here, pictures included, so that
// nothing above this file names a GL type.
#pragma once

#include "dil/render/dil_draw.h"

#include <cstdint>
#include <vector>

namespace dil {
namespace gpu {

#ifdef DIL_GPU_DISPATCH
enum class Api
{
    OpenGL,
    D3D11,
    Vulkan,   // Linux (dil_vulkan.cpp); GL stays the default
    Metal,    // the Mac; named here so a desktop host's dispatch has one list
};

// Which backend the functions below reach. Before init(); OpenGL until told.
// Only a build with DIL_GPU_DISPATCH has this: a desktop host (Windows, Linux) and the preview.
void select(Api api);
Api  selected();
#endif

#if (defined(__linux__) && !defined(__ANDROID__)) || defined(__APPLE__)
// Linux and Mac hosts: where the GL entry points come from. Neither libGL nor libGLESv2 is
// linked (they are loaded at run time), so the host gives the loader its window
// system has -- eglGetProcAddress, or dlsym on the OpenGL framework -- once the context is
// current, before init(). Without one dil_gl.cpp falls back to dlopen("libGL.so.1" /
// "libGLESv2.so.2"), or on the Mac to the OpenGL framework.
void set_gl_loader(void* (*get_proc)(const char*));
// Around render(), which draws into whatever framebuffer is current and clears nothing: the
// viewport and the clear before it, and a read-back (RGB, top row first) of a w x h rectangle at
// (x, y) from the top-left of a framebuffer fb_h tall, after it. OpenGL only.
bool gl_begin(int w, int h, float r, float g, float b, float a);
// P14: the same with only the rectangle (x, y, cw, ch -- GL's rows, from the bottom)
// cleared: what a buffer that kept the last frame's pixels needs before draw_shared().partial draws.
bool gl_begin_partial(int w, int h, float r, float g, float b, float a, int x, int y, int cw, int ch);
bool gl_read_rgb(int fb_h, int x, int y, int w, int h, std::vector<uint8_t>& rgb);

// The window the Vulkan backend presents to (VK_KHR_wayland_surface / VK_KHR_xlib_surface), given before init().
// GL needs none: the host's EGL surface is its own.
// The Mac's Metal backend (dil_metal.mm) draws into a CAMetalLayer: `surface` is the CAMetalLayer* of the window
// the next frame_begin() draws into (the main window's, or a Window element's or popup's own), set before each.
struct NativeWindow
{
    enum class Kind { None, Wayland, Xlib, Metal } kind = Kind::None;
    void*         display = nullptr;   // wl_display* / Display*
    void*         surface = nullptr;   // wl_surface* / CAMetalLayer*
    unsigned long window  = 0;         // the X11 Window
};
void set_native_window(const NativeWindow& w);

// One frame, whichever backend: frame_begin() clears the target to (r, g, b, a) -- GL: viewport + clear on the
// current framebuffer (gl_begin); Vulkan: acquires the swapchain image and opens the frame -- then render(), then
// frame_end(). GL's frame_end() does nothing and the host swaps its EGL surface; Vulkan's presents, so
// owns_present() says which. frame_read_rgb() reads the finished frame back (RGB, top row first) between
// render() and frame_end(). False from frame_begin() means "skip this frame" (a swapchain being remade, a lost
// device being rebuilt: the host asks for another).
bool frame_begin(int w, int h, float r, float g, float b, float a);
bool frame_end();
bool frame_read_rgb(int fb_h, int x, int y, int w, int h, std::vector<uint8_t>& rgb);
bool owns_present();
// Tests: the next submit reports VK_ERROR_DEVICE_LOST, as a driver reset would.
void simulate_loss();
// P14, Vulkan and Metal: a swapchain image or a drawable keeps nothing between frames, so
// partial redraw draws into a retained target -- only where draw_shared().partial says, the rest kept from the
// last frame -- and copies it whole to what is presented. set_retained(true) turns it on (a frame drawn whole
// first); retained_age() is then 1 (the target holds the frame before), or 0 while it has nothing (draw it all).
// Vulkan also names the damage to the compositor (VK_KHR_incremental_present) when the device has it.
void set_retained(bool on);
int  retained_age();
// A Vulkan backend's note before it presents: the host's window system may need to ask for its frame callback
// first. Called by frame_end() through this hook; null when there is none.
void set_before_present_hook(void (*hook)());
#endif

// For dil::video, which writes frames into a texture outside the draw list (a
// build with one backend has them too: dil_gl.cpp's for Android, D92 stage 4).
// create_target_texture(): an RGBA8 texture that can be drawn into from outside
// (Direct3D 11 and OpenGL; 0 on a backend that cannot). native_device(): the
// ID3D11Device* under Direct3D 11, else null. native_texture(): the
// ID3D11Texture2D*, or the GL name as a pointer; null on other backends.
TextureId create_target_texture(int w, int h);
void*     native_device();
void*     native_texture(TextureId tex);
// Metal (D92 stage 4): the id<MTLDevice> and id<MTLTexture> above, and here a new
// id<MTLCommandBuffer> on the renderer's queue, retained (+1), that the caller
// encodes, commits before the frame ends and releases: it runs before the frame's,
// after the pending uploads. Null on other backends.
void*     command_buffer_before_frame();

enum class Format
{
    // Every texture is sampled premultiplied: filtered that way,
    // a pixel beside a transparent one fades out rather than greying.
    R8,      // the font atlas: sampled as white, premultiplied, at the byte's alpha (r, r, r, r)
    RGBA8,   // pictures, premultiplied by whoever uploads them (premultiply_rgba())
};

// Creates the program and the buffers. Safe to call again; false means the
// context is not usable and DIL will simply draw nothing.
bool init();
void shutdown();

// The graphics context went away without warning, which on Android happens
// whenever the window does: forget every name without calling GL, because
// there is no context to call it on. Whoever owns the pixels uploads again.
void lost();

// How many times the context has been thrown away. Anything holding a texture
// compares this with the generation it uploaded in.
int generation();

bool ready();

TextureId create_texture(int w, int h, Format fmt, const void* pixels);
void      update_texture(TextureId tex, int x, int y, int w, int h, Format fmt,
                         const void* pixels);
void      destroy_texture(TextureId tex);

// Gives `tex` a full chain of mipmaps from what it holds now, so a command
// drawing it with Sampler::Mipmap is filtered trilinearly (`mipmap:
// true`). Again after the pixels change. False when the backend cannot; the
// texture is then drawn as it was. Only a picture that asks links it.
bool      make_mipmapped(TextureId tex);

// Draws one frame into whatever framebuffer is current. Saves and restores the
// GL state it touches, so anything else drawing into the same context in the
// same frame finds it as it left it.
void render(const DrawList& dl, int fb_w, int fb_h);

// Draws `dl` into a w x h texture of its own instead of the current
// framebuffer, and reads it back: `rgba` gets w * h * 4 bytes, rows top to
// bottom, straight (not premultiplied) alpha. What dil::grab_to_file() renders
// an element with. Needs the context current, as render() does; false when
// the offscreen target cannot be made.
bool render_to_rgba(const DrawList& dl, int w, int h, std::vector<uint8_t>& rgba);

// What the last render() did with layers: how many it drew, how many it took
// from last frame unchanged, and how many effect passes it ran. For the
// inspector, and for finding out why a frame was slow.
struct FrameStats
{
    int layers_drawn  = 0;
    int layers_cached = 0;
    int effect_passes = 0;
};
const FrameStats& last_stats();

} // namespace gpu
} // namespace dil
