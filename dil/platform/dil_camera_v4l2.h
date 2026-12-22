// A picture from the first camera on Linux, through V4L2 directly (D92 stage 4,
// dil_app(... CAMERA)): what dil_platform_win32.cpp's Media Foundation capture is
// on Windows. See dil_camera_v4l2.cpp.
//
// rdil: rdil-sys's linux/camera.rs.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dil {
namespace platform {
namespace v4l2 {

// The first camera's picture as RGBA, or false with `error`. `notes` gets what the
// search saw (each camera, which was skipped), for the log. Blocks about a second.
bool capture_frame(std::vector<uint8_t>& rgba, int& w, int& h, std::string& error, std::vector<std::string>& notes);

// YUYV (Y0 U Y1 V, BT.601 limited range) to RGBA.
void yuyv_to_rgba(const uint8_t* src, int w, int h, int stride, std::vector<uint8_t>& out);

} // namespace v4l2
} // namespace platform
} // namespace dil
