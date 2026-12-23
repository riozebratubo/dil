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
// `sync`: how many refreshes the frame is shown for at least -- 1 waits for
// the display, 2 to 4 keep it up that many (frames that cannot keep up, shown
// evenly at a part of the rate: dil::FrameDivisor), 0 does not wait -- and -1
// is the surface's own way: the main window's waits, another window's does
// not (the main one's frame paces the loop). In a frame the main window did
// not present, the host asks it of the first other window it presents: what
// moves only in a window of its own (a menu opening, a bar's clock) is then
// stepped by the display, not by a timer of the system's coarse tick.
bool present_surface(Surface*, const dil::ClipRect* dirty = nullptr, int sync = -1);

// The main surface's "the display can take a frame" handle (Direct3D 11, a
// swap chain made with a frame-latency waitable object), for the host to wait
// on with its messages before it builds a frame -- instead of the frame
// waiting inside present_surface(). Null when there is none to wait on: no
// such swap chain, or a wait already came through and nothing was presented
// since. A wait that came through is told with surface_frame_waited().
HANDLE surface_frame_handle(Surface*);
// Whether the last present_surface() showed nothing because nothing takes the
// window's frames (the screen locked, the display off; Direct3D 11): it did not
// wait for the display, so the host holds the next frame itself.
bool   surface_occluded(Surface*);
void   surface_frame_waited(Surface*);

// The displays changed (WM_DISPLAYCHANGE): a device drawing in software only
// because no hardware one could be made looks for the hardware again.
void displays_changed(Surface*);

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

// The refresh period, in seconds, of the monitor `hwnd` is on: what a frame's
// dt is snapped to. DWM's own figure is the primary display's, so with two
// monitors of different rates a window on the other one was snapped to the
// wrong period -- which is to say not at all. False when neither the monitor
// nor DWM can say.
bool window_refresh_period(HWND hwnd, double* period);

} // namespace win32
} // namespace desktop
} // namespace dil

#endif // _WIN32
