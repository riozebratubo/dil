// The Video element: a video file, playing in its box. dil_app(... AUDIO VIDEO).
//
//     Video {
//         anchors.fill: parent
//         source: path                // a file; empty shows nothing
//         playing: true
//         muted: true                 // the default, and always how a new source starts
//         loops: true
//         fillMode: Image.PreserveAspectFit
//     }
//
// It paints nothing until its first frame is ready, so whatever is under it (a
// poster) stays until then.
//
// To stop a video, empty its source: that lets go of the player, and the same
// source set again starts from the beginning. `visible: false` is not a stop: a
// hidden item is not ticked, so its player and sound stay as they were.
#pragma once

#include "dil/runtime/dil.h"

#include <memory>
#include <string>

namespace dil {

namespace video {
class Player;
struct Presenter;
}

class Video : public ItemContainer
{
public:
    Video();
    ~Video() override;

    std::string source;
    bool        playing   = true;
    bool        muted     = true;
    bool        loops     = true;
    FillMode    fill_mode = FillMode::PreserveAspectFit;

    void     tick(const Ctx& c) override;
    void     paint(const Ctx& c) override;
    uint64_t paint_sig() const override;

private:
    void release();
    Rect fitted() const;

    std::string                       opened_;
    std::shared_ptr<video::Player>    player_;
    std::unique_ptr<video::Presenter> presenter_;
    double                            opened_at_ = -1.0;
    uint64_t                          serial_ = 0;
    bool                              fresh_  = false;   // a new frame to present in paint()
};

} // namespace dil
