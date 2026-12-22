// DIL - a GIF decoder, DIL's own like the PNG and the JPEG ones.
//
// GIF87a and GIF89a: LZW image data, global and local colour tables, interlace,
// transparency, and the graphic control extension's delay and disposal, which
// is what makes an animation rather than a picture. Every frame comes out as
// the whole canvas in RGBA, already composed over the one before it, so nothing
// above has to know what disposal means.
//
// open_gif() reads an animation a frame at a time (dil_frames.h): the canvas,
// and what was under a frame only when it asks to be undone (its rectangle,
// not the whole canvas) -- never every frame at once. decode_gif() is the same reader run to the end.
//
// Its own translation unit, so a screen with no GIF in it links none of this.
#pragma once

#include "dil/runtime/dil_frames.h"

#include <stdint.h>
#include <stddef.h>

#include <memory>
#include <string>
#include <vector>

namespace dil {

struct GifFrame
{
    std::vector<uint8_t> rgba;      // the whole canvas, width * height * 4
    int                  delay_ms = 100;
};

// The first bytes of a GIF: "GIF87a" or "GIF89a".
bool is_gif(const uint8_t* data, size_t size);

// False leaves `error` saying what was wrong. `max_frames` greater than 0 stops
// after that many, which is how a still Image reads only the first one.
bool decode_gif(const uint8_t* data, size_t size, std::vector<GifFrame>& frames,
                int& width, int& height, std::string& error, int max_frames = 0);

// The frames one at a time. Opening reads the whole file's structure (so a
// GIF cut short is refused here, as decode_gif refuses it) but no pixels. The
// reader points into `data` and does not copy it.
std::unique_ptr<FrameReader> open_gif(const uint8_t* data, size_t size, std::string& error);

} // namespace dil
