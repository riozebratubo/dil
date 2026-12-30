// DIL - the software renderer: a draw list drawn on the CPU.
//
// What a build with DIL_SOFT draws with, in place of a GPU backend: the
// targets with no GPU to speak of -- a Linux board's framebuffer, a
// microcontroller's panel -- and anywhere else a picture is wanted with no
// graphics context (tests). It is dil::gpu's implementation in such a build
// (dil_gpu.h: textures, render(), render_to_rgba()), and what is here is the
// part a GPU has no word for: where the pixels go.
//
// It draws items (dil_draw.h, "Items"), a row at a time: a rectangle is a
// span, a glyph a row of its bitmap, a rounded rectangle and a polygon the
// coverage of each pixel worked out, not a mesh. Layers are drawn into
// buffers of their own first, deepest first, and their effects are run over
// those -- every built-in one; a ShaderEffect's own shader is GLSL and is not
// run: its source is drawn as it is.
//
// A target need not hold the whole frame. One that holds some rows of it (a
// band) is drawn alone, so a panel with no room for a framebuffer is drawn a
// few rows at a time: frame_begin(), draw_band() for each band, frame_end().
//
// One thread, the frame's, as the rest of the renderer.
#pragma once

#include "dil/render/dil_draw.h"
#include "dil/render/dil_gpu.h"

#include <stddef.h>
#include <stdint.h>

namespace dil {
namespace soft {

enum class PixelFormat : uint8_t
{
    RGBA8888,   // r, g, b, a in memory, premultiplied: a layer's own, and a picture read back
    BGRX8888,   // b, g, r, x in memory: a DRM dumb buffer's XRGB8888, a Windows DIB section
    RGB565,     // one 16-bit word a pixel, in the machine's order: a small panel's
};

inline int bytes_per_pixel(PixelFormat f) { return f == PixelFormat::RGB565 ? 2 : 4; }

// Where a frame, or some rows of one, is drawn.
struct Target
{
    void*       pixels = nullptr;
    int         width  = 0;      // pixels a row held
    int         height = 0;      // rows held
    int         stride = 0;      // bytes from one row to the next
    PixelFormat format = PixelFormat::RGBA8888;
    int         y0     = 0;      // which row of the frame the first row held is
    int         x0     = 0;      // ...and which column the first pixel of a row: a band may be part of the width
};

// What dil::gpu::render() draws into: the host sets it before each frame (a
// page-flipped buffer changes every frame). Whole frames only.
void          set_target(const Target& t);
const Target& target();

// `t` filled with a colour (straight 0xAABBGGRR, as everything in DIL), or
// only the part of it inside `part`, which is in the frame's pixels.
void clear(const Target& t, uint32_t color, const ClipRect* part = nullptr);

// A frame drawn band by band. frame_begin() draws the list's layers, which
// need buffers of their own whatever the target holds; draw_band() draws the
// rows `t` holds; frame_end() lets the layers go. The list must not change
// between them.
void frame_begin(const DrawList& dl, int fb_w, int fb_h);
void draw_band(const Target& t);
void frame_end();

// The three together, for a target holding the whole frame.
void draw(const DrawList& dl, int fb_w, int fb_h, const Target& t);

// A texture that is the caller's own pixels, not a copy of them: `pixels`
// must stay where it is, and as big, until destroy_texture(). The renderer
// reads it as it is at each frame, so writing into it is all an update takes
// -- gpu::update_texture() from the same memory only notes that it changed.
// What the font atlas's pages are, which would otherwise be held twice.
//
// `straight`: an RGBA picture whose colour is not multiplied by its alpha, as
// a decoder leaves it and as dilc carries one in the program. It is
// multiplied as it is read, so a picture in the program is drawn from there
// with no copy of it made in memory.
TextureId create_texture_view(int w, int h, gpu::Format fmt, const void* pixels, bool straight = false);

// How many bytes the textures hold that the renderer keeps copies of (not the
// views): pictures, gradient ramps.
size_t texture_bytes();

// How many bytes the layers of one frame may take together; 0, the default,
// is no limit. A layer there is no room for is drawn straight into what holds
// it where that comes to the same pixels but for its effect and its opacity,
// and left out otherwise; either way it is said once in the log.
void   set_layer_budget(size_t bytes);
size_t layer_budget();

// The most the layers of a frame have taken since the last call, in bytes:
// what a budget is chosen from.
size_t layer_peak();

} // namespace soft
} // namespace dil
