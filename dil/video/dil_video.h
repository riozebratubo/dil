// dil::video -- video files played through FFmpeg. Opt-in: dil_app(... AUDIO VIDEO).
//
// FFmpeg's shared libraries sit beside the program and are loaded the first
// time something here needs them; preload() does that on a thread of its own.
// A build or a machine without them answers available() false and plays nothing.
//
// The Video element (dil_video_item.h) is what plays one on screen. What is
// here is for the app's C++: a first frame to show as a poster, and which
// videos to keep ready for the moment they are browsed to.
//
// Everything that plays starts muted. Decoding uses the GPU where it can
// (D3D11VA, VA-API on OpenGL) and falls back to the CPU per file.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

namespace dil {
namespace video {

// Whether FFmpeg could be loaded; `err` says why not. May block while it loads
// (tens of milliseconds): any thread, but not the frame thread on a cold start.
bool available(std::string* err = nullptr);

// Starts loading FFmpeg on a thread of its own, if it has not been.
void preload();

// The video's first frame as straight RGBA, top row first, upright by the
// file's rotation, no larger than box_w x box_h (it is never enlarged). Decoded
// on the CPU, on the calling thread: meant for worker threads.
bool first_frame(const std::string& path, int box_w, int box_h, std::vector<uint8_t>& rgba, int& w, int& h,
                 std::string& err);

// The videos to keep opened with their first frames decoded (the next and the
// previous, say), so that playing one starts at once. Replaces the list. A
// player leaving it is torn down on another thread. A video about to be shown
// belongs on the list too: the element takes its player from here. Frame thread.
void set_warm(const std::vector<std::string>& paths);

// The Video element on screen, if any (the most recent to show a frame). Seconds.
bool   active();
double active_position();
double active_duration();
bool   active_has_audio();
bool   active_failed(std::string* err = nullptr);
void   active_seek(double seconds);

} // namespace video
} // namespace dil
