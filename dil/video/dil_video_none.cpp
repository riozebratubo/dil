// dil::video where it has no backend: nothing plays, and an app that names VIDEO
// still builds. See dil_video.h.

#include "dil/video/dil_video.h"
#include "dil/video/dil_video_item.h"

namespace dil {

namespace video {

struct Presenter
{
};

bool available(std::string* err)
{
    if (err)
        *err = "video is not available on this platform";
    return false;
}

void preload() {}

bool first_frame(const std::string&, int, int, std::vector<uint8_t>&, int&, int&, std::string& err)
{
    err = "video is not available on this platform";
    return false;
}

void   set_warm(const std::vector<std::string>&) {}
bool   active() { return false; }
double active_position() { return 0.0; }
double active_duration() { return 0.0; }
bool   active_has_audio() { return false; }
bool   active_failed(std::string*) { return false; }
void   active_seek(double) {}

class Player
{
};

} // namespace video

Video::Video() {}
Video::~Video() {}
void     Video::release() {}
Rect     Video::fitted() const { return frame; }
void     Video::tick(const Ctx& c) { ItemContainer::tick(c); }
void     Video::paint(const Ctx&) {}
uint64_t Video::paint_sig() const { return 0; }

} // namespace dil
