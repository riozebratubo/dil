// The window-system half of a graphics backend on Windows: what turns an HWND
// into something dil::gpu can draw into and show.
//
// dil::gpu (dil/render/dil_gpu.h) draws a DrawList into "the current target";
// this makes the target. A Surface is one window's: an OpenGL device context
// sharing the main window's context, or a Direct3D 11 swap chain. The host asks
// for one per window and never names either API.
#pragma once

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <stdint.h>

#include <vector>

#include "dil/render/dil_draw.h"

namespace dil {
namespace desktop {
namespace win32 {

enum class GraphicsApi
{
    OpenGL,
    D3D11,
};

struct SurfaceOptions
{
    GraphicsApi api  = GraphicsApi::D3D11;
    bool        warp = false;   // D3D11: the software rasteriser, for testing
    bool        vsync = true;
};

struct Surface;

// The main window's surface, which also brings the backend up (dil::gpu::init).
// Null on failure, with why already printed. `api_used`, if given, gets what was
// really made: D3D11 falls back to OpenGL only if asked to allow it, and to
// WARP always (a machine with no usable adapter still runs).
Surface* create_main_surface(HWND hwnd, const SurfaceOptions& options, GraphicsApi* api_used = nullptr);

// The graphics device begun on a thread, as early as the host knows `options`:
// create_main_surface() then takes it (Direct3D 11 only; nothing for OpenGL).
// `ready`: called on that thread once the device is made (the host wakes its loop).
void start_main_device(const SurfaceOptions& options, void (*ready)() = nullptr);
// Whether the device begun so is still being made: a frame drawn now would wait for it.
bool main_device_pending();
// How that went, for a start-up trace ("" when it was not used).
const char* main_device_note();

// Another window's surface sharing the main one's device (a `Window` element).
// `transparent`: what it does not draw is see-through, and its edges are the
// shape of what it draws (a popup's rounded corners). For D3D11 the window must
// have been made with transparent_window_ex_style(); begin_surface() then
// clears to nothing, whatever colour it is given.
Surface* create_surface(Surface* main, HWND hwnd, bool transparent = false);

// The extended window style a transparent surface's window is made with, for
// the API the main surface uses.
DWORD transparent_window_ex_style(Surface* main);

void destroy_surface(Surface*);

// The window's client area changed.
void resize_surface(Surface*, int w, int h);

// Makes `s` the target and clears it to (r,g,b) in 0..1. False when the target
// is unusable this frame (minimised, or the device was lost and is being made
// again); the caller then skips the frame and asks for another.
// `keep` (P14): the target is not cleared, its pixels being last frame's
// but one -- see surface_buffer_age() -- of which only the damage is drawn.
bool begin_surface(Surface*, int w, int h, float r, float g, float b, bool keep = false);

// How many frames ago the target about to be drawn into was last drawn: 0
// when its pixels are unknown (OpenGL through WGL never says).
int surface_buffer_age(Surface*);

// Draws `dl` into the surface begun last. dil::gpu::render() for its API.
void render_surface(Surface*, const dil::DrawList& dl, int w, int h);

// Shows what was drawn. False when the device was lost: DIL's textures are gone
// (dil::gpu::lost() has been called) and the next begin_surface() rebuilds it.
// `dirty` (P14): the part of the frame that changed since the one before.
bool present_surface(Surface*, const dil::ClipRect* dirty = nullptr);

// The last frame's pixels, top row first, 3 bytes per pixel (RGB), for
// screenshots. (x, y) counts from the top left. False if it cannot be read.
bool read_surface(Surface*, int x, int y, int w, int h, std::vector<uint8_t>& rgb);

// "OpenGL 3.3 (NVIDIA ...)", "Direct3D 11 (WARP)": for the log and a title.
const char* surface_description(Surface*);

GraphicsApi surface_api(Surface*);

// Makes the device fail as if the driver had been reset (D3D11), so the
// recovery path can be exercised. A no-op for OpenGL.
void simulate_device_loss(Surface*);

// The compositor's clock (P13): the time of its last vblank on the clock
// `now` is read from -- found from how long ago it was, so any clock will do
// -- and the refresh period, both in seconds. False when DWM cannot say
// (composition off, an old system): pace by the wall clock then.
bool composition_vsync(double now, double* vsync, double* period);

} // namespace win32
} // namespace desktop
} // namespace dil

#endif // _WIN32
