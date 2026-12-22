// DIL - grabbing an element to an image file: grabToImage() +
// saveToFile().
//
//     dil::grab_to_file(drawer, "/.../export.png", 1200, 800, [](bool ok) { ... });
//
// At the end of the frame it is asked in, the element is laid out at w x h dp
// (0 or less: its own size), painted into a draw list of its own at the
// screen's density -- so a 1200 x 800 dp element on a 2.75x phone is a
// 3300 x 2200 picture, as sharp as the screen -- drawn off screen and read
// back. A hidden element is drawn all the same (an exporter nobody sees is the
// point), and is left as it was: its frame and its `visible` are put back.
// The pixels are encoded by the path's extension (dil_encode.h: .png, or .jpg
// / .jpeg) on a worker thread, and `done(ok)` runs on the frame thread when
// the file is written.
//
// Frame thread only. What the element holds is drawn where its own layout put
// it after arrange(): an element whose children are placed by bindings is
// drawn as the last frame laid it out. Its own translation unit; an app that
// grabs nothing links none of it (nor the encoders).
#pragma once

#include <functional>
#include <string>

namespace dil {

class Item;

void grab_to_file(Item& item, const std::string& path, float w_dp, float h_dp, std::function<void(bool)> done);

} // namespace dil
