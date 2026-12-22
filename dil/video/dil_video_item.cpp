// The Video element. See dil_video_item.h.

#include "dil/video/dil_video_item.h"

#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_log.h"
#include "dil/video/dil_video_player.h"

#include <algorithm>
#include <chrono>

namespace dil {

namespace {
double now_seconds()
{
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}
} // namespace

Video::Video() { watch_paint(); }

Video::~Video() { release(); }

void Video::release()
{
    if (player_)
    {
        video::clear_active(player_.get());
        video::give_back(std::move(player_));
        player_.reset();
        ++serial_;   // what was painted is gone
    }
    presenter_.reset();
    fresh_ = false;
}

Rect Video::fitted() const
{
    int w = 0, h = 0;
    if (player_)
        player_->display_size(w, h);
    if (fill_mode == FillMode::Stretch || w <= 0 || h <= 0 || frame.w <= 0.0f || frame.h <= 0.0f)
        return frame;
    const float s  = std::min(frame.w / (float)w, frame.h / (float)h);
    const float bw = (float)w * s, bh = (float)h * s;
    return Rect{ frame.x + (frame.w - bw) * 0.5f, frame.y + (frame.h - bh) * 0.5f, bw, bh };
}

void Video::tick(const Ctx& c)
{
    ItemContainer::tick(c);
    if (source != opened_)
    {
        release();
        opened_ = source;
    }
    if (source.empty() || !visible)
        return;
    if (!player_)
    {
        if (!video::loaded_now())
        {
            want_frame_in(0.03);
            return;
        }
        opened_at_ = now_seconds();
        player_    = video::acquire(source);
        presenter_ = std::make_unique<video::Presenter>();
    }
    const Rect r = fitted();
    player_->set_target((int)(r.w + 0.5f), (int)(r.h + 0.5f));
    player_->set_loop(loops);
    player_->set_muted(muted);
    player_->set_playing(playing, c.time);

    double due = 0.0;
    if (player_->update(c.time, due))
    {
        if (serial_ == 0 || opened_at_ >= 0.0)
        {
            ::dil::log_info("video", "first frame up %.1f ms after being asked for", (now_seconds() - opened_at_) * 1000.0);
            opened_at_ = -1.0;
        }
        ++serial_;
        fresh_ = true;
        video::set_active(player_);
    }
    else if (presenter_->gen != -1 && presenter_->gen != gpu::generation() && player_->current())
    {
        // The picture went with the GPU's context (a lost device, a phone that
        // could not keep it): the frame held is put up again, or a paused
        // video stays blank until it plays on. A new serial, since a recording
        // of this paint names the texture that is gone.
        ++serial_;
        fresh_ = true;
    }
    if (due >= 1e8)
        return;   // paused, with its picture up
    if (player_->failed())
        return;
    if (due >= 0.0)
        want_frame_at(c.time + due);
    else
        want_frame_in(0.008);   // the decoder has not got there yet
}

void Video::paint(const Ctx& c)
{
    if (!visible || !presenter_ || !player_)
        return;
    const Rect r = fitted();
    if (fresh_)
    {
        fresh_ = false;
        if (player_->current())
            presenter_->present(*player_->current(), *player_, (int)(r.w + 0.5f), (int)(r.h + 0.5f));
        player_->first_presented();
    }
    if (presenter_->tex && presenter_->gen == gpu::generation())
        c.dl->add_image(presenter_->tex, Vec2(r.x, r.y), Vec2(r.x + r.w, r.y + r.h));
}

uint64_t Video::paint_sig() const
{
    const Rect r = frame;
    return paint_mix(paint_mix(serial_, (uint64_t)(r.w * 4.0f)), (uint64_t)(r.h * 4.0f));
}

} // namespace dil
