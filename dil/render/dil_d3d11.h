// Direct3D 11 behind dil::gpu: the window-facing half.
//
// dil_d3d11.cpp implements dil::gpu::d3d11::{init, render, create_texture ...}
// (forwarded to by dil_gpu.cpp) and, here, what makes a window drawable: the
// device, a flip-model swap chain per window, and getting the frame out again.
// dil/support/dil_win32_surface.cpp is the only caller.
#pragma once

#ifdef DIL_HAVE_D3D11

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <stdint.h>

#include <vector>

#include "dil/render/dil_draw.h"   // ClipRect

namespace dil {
namespace gpu {
namespace d3d11 {

struct WindowTarget;

struct DeviceInfo
{
    char text[160] = {};   // "Direct3D 11 (NVIDIA GeForce RTX ...)", "Direct3D 11 (WARP)"
    bool warp      = false;
};

// The device (hardware, or WARP if that fails or `force_warp`) and the main
// window's swap chain. Null on failure.
WindowTarget* create_main(HWND hwnd, bool force_warp, bool vsync, DeviceInfo& info);

// The device (and its shaders and states) begun on a thread now, at the app's
// start, for create_main() to take. Anything that asks for the device sooner
// waits for that thread. `lazy`: create_main() does not wait either -- the
// main window's swap chain is made at its first begin() (no OpenGL to fall
// back to, so nothing needs to know sooner whether the device was made).
// `ready`, when given, is called on that thread as it ends.
void start_device(bool force_warp, bool lazy, void (*ready)() = nullptr);
// Whether that thread is still making it (a frame drawn now would wait for it).
bool device_pending();
// The adapter's description once the device is made ("Direct3D 11 (...)"), else "".
const char* device_text();
// How start_device() went, for a start-up trace; "" when it was not used.
const char* start_note();

// Another window on the same device. `transparent`: its pixels' alpha is what
// the desktop sees through (a popup shaped by what it draws), by a
// DirectComposition swap chain; the window must have been made with
// WS_EX_NOREDIRECTIONBITMAP, and begin() then clears to nothing.
WindowTarget* create_secondary(HWND hwnd, bool transparent = false);

void destroy(WindowTarget* t);
void resize(WindowTarget* t, int w, int h);

// Makes `t` the target of render() and clears it. False when there is nothing
// to draw into this frame; a lost device is made again here first.
// `keep`: the target is not cleared -- a frame that redraws only its damage
// (P14, DrawShared::partial) clears that itself.
bool begin(WindowTarget* t, int w, int h, float r, float g, float b, bool keep = false);

// How many frames ago the back buffer about to be drawn into was last drawn
// (P14): 0 when its pixels are unknown (new buffers, a resize, a lost device).
int buffer_age(WindowTarget* t);

// Shows the frame. False when the device was lost (dil::gpu::lost() and
// dil::graphics_lost() have been called; begin() makes the device again).
// `dirty`, when given, is the part of the frame that changed (Present1's
// dirty rectangle, in the target's pixels): the rest is the frame before's.
// `sync`: how many refreshes the frame is shown for at least -- 1 waits for
// the display, 2 to 4 keep the frame up that many refreshes (a host whose
// frames cannot keep up shows each for two, evenly: dil::FrameDivisor), 0 does
// not wait -- and -1 is the target's own way (the main window waits, the
// others do not: the main one's frame paces the loop). The host asks it of
// another window in a frame the main one did not present.
bool present(WindowTarget* t, const ClipRect* dirty = nullptr, int sync = -1);

// The main window's "the display can take a frame" handle, to wait on before
// a frame is built instead of waiting inside present(): null when the swap
// chain has none (an old system, DIL_NO_WAITABLE=1, another window's) or when
// a wait already came through and no frame was presented since. A wait that
// comes through must be told with frame_waited(): it took one of the frames
// the chain allows, and waits without presents would use them up.
// Whether the last present() showed nothing because nothing takes this
// window's frames -- the screen is locked, the display is off. That present
// did not wait for the display either, so a host that goes on asking for
// frames holds them itself meanwhile; the frames after it are drawn whole.
bool occluded(WindowTarget* t);

void* frame_wait_handle(WindowTarget* t);
void  frame_waited(WindowTarget* t);

// The displays changed (WM_DISPLAYCHANGE). A device that fell back to the
// software rasteriser because no hardware one could be made looks for the
// hardware again; found, the next begin() makes everything again on it.
void display_changed();

// The frame just drawn, RGB top row first. Before present().
bool read(WindowTarget* t, int x, int y, int w, int h, std::vector<uint8_t>& rgb);

// Makes the device fail as a driver reset would, for testing recovery.
void simulate_loss();

// A ShaderEffect's compiled pixel shader, keyed by its GLSL source: the
// generated code of an app that has one registers its bytecode before main().
void register_shader(const char* glsl_source, const unsigned char* bytecode, unsigned size);

} // namespace d3d11
} // namespace gpu
} // namespace dil

#endif // DIL_HAVE_D3D11
