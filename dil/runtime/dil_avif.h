// DIL - an AVIF decoder: DIL's own reading of the HEIF container
// (dil_heif.h) over dav1d (dil/third_party/dav1d), the AV1 decoder.
//
// Stills (8, 10 and 12 bits, any chroma subsampling), alpha planes, grids,
// premultiplied alpha, the clean aperture, rotation and mirroring, and image
// sequences (avis), played a frame at a time. YUV comes to RGB through the
// matrix and range the file declares -- its colr box, or failing that the AV1
// sequence header -- with chroma upsampled bilinearly; deeper than 8 bits is
// rounded to 8. HDR transfer functions are passed through, not tone-mapped,
// as libavif passes them.
//
// Opt-in: compiled, with dav1d, only for an app that asks for IMAGE_AVIF.
#pragma once

#include "dil/runtime/dil_frames.h"

#include <stdint.h>
#include <stddef.h>

#include <memory>
#include <string>
#include <vector>

namespace dil {

// The primary picture, RGBA, `width * height * 4` bytes -- for a sequence with
// no still of its own, its first frame.
bool decode_avif(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba,
                 int& width, int& height, std::string& error);

// A sequence's frames one at a time; a still is one frame. Points into `data`.
std::unique_ptr<FrameReader> open_avif(const uint8_t* data, size_t size, std::string& error);

} // namespace dil
