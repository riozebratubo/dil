// DIL - grab_to_file. See dil_grab.h.

#include "dil/runtime/dil_grab.h"

#include <cmath>
#include <memory>
#include <thread>
#include <vector>

#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_encode.h"

namespace dil {

namespace {

struct Job
{
    Item*                     item = nullptr;
    std::string               path;
    float                     w_dp = 0.0f, h_dp = 0.0f;
    std::function<void(bool)> done;
};

std::vector<Job>& jobs()
{
    static std::vector<Job> j;
    return j;
}

void finish(std::function<void(bool)> done, bool ok)
{
    if (done)
        dil::post([done, ok] { done(ok); });
}

void encode_async(std::shared_ptr<std::vector<uint8_t>> rgba, int W, int H, std::string path,
                  std::function<void(bool)> done)
{
    // Encoding a 3300 x 2200 PNG takes a while: not on the frame thread.
    std::thread([rgba, W, H, path = std::move(path), done = std::move(done)] {
        const bool ok = write_image_file(path, rgba->data(), W, H);
        finish(done, ok);
    }).detach();
}

// A grab whose draw list is recorded but whose readback the backend refused:
// Vulkan and Metal record a frame and submit it whole, so inside one they
// cannot render off screen. It runs just before the next frame opens instead.
struct Deferred
{
    std::shared_ptr<DrawList> dl;
    int                       w = 0, h = 0;
    std::string               path;
    std::function<void(bool)> done;
};

std::vector<Deferred>& deferred()
{
    static std::vector<Deferred> d;
    return d;
}

// At gpu::frame_begin(), before the frame opens: the one moment a recording
// backend renders off screen. A refusal here is a real failure.
void run_deferred()
{
    if (deferred().empty())
        return;
    std::vector<Deferred> now;
    now.swap(deferred());
    for (Deferred& d : now)
    {
        auto rgba = std::make_shared<std::vector<uint8_t>>();
        if (gpu::render_to_rgba(*d.dl, d.w, d.h, *rgba))
            encode_async(rgba, d.w, d.h, std::move(d.path), std::move(d.done));
        else
            finish(d.done, false);
    }
}

// The item of a waiting grab went away (~Item, through grab_item_gone()):
// that grab fails rather than drawing freed memory (review 2026-11-02g).
void item_gone(Item* it)
{
    for (Job& j : jobs())
        if (j.item == it)
            j.item = nullptr;
}

// At the end of the frame (dil::end()), with the context current.
void run_grabs(const Ctx& frame)
{
    if (jobs().empty())
        return;
    std::vector<Job> now;
    now.swap(jobs());
    for (Job& j : now)
        if (j.item)
            j.item->grab_pending_ = false;

    for (Job& j : now)
    {
        if (!j.item)
        {
            finish(j.done, false);
            continue;
        }
        Item&       it    = *j.item;
        const float scale = frame.scale > 0.0f ? frame.scale : 1.0f;
        // Its own size: what it measures to with nothing around it -- the
        // width and height it was written with (a hidden exporter has never
        // been laid out, so its frame says nothing).
        Size own{ it.frame.w, it.frame.h };
        if (j.w_dp <= 0.0f || j.h_dp <= 0.0f)
        {
            const Size m = it.measure(frame, Constraints{});
            if (m.w > 0.0f) own.w = m.w;
            if (m.h > 0.0f) own.h = m.h;
        }
        const float w_px  = j.w_dp > 0.0f ? j.w_dp * scale : own.w;
        const float h_px  = j.h_dp > 0.0f ? j.h_dp * scale : own.h;
        const int   W     = (int)std::lround(w_px);
        const int   H     = (int)std::lround(h_px);
        if (W <= 0 || H <= 0)
        {
            finish(j.done, false);
            continue;
        }

        const Rect saved   = it.frame;
        const bool visible = it.visible;
        it.visible         = true;
        // The picture is the display while it is drawn: a layer is cut to
        // the display (Item::render), and the window's would cut an export
        // wider or taller than the window at the window's edge.
        const Rect shown = display();
        set_display(Rect{ 0.0f, 0.0f, (float)W, (float)H });

        DrawList dl;
        dl.begin(ClipRect{ 0.0f, 0.0f, (float)W, (float)H });
        Ctx c         = frame;
        c.dl          = &dl;
        c.bounds      = Rect{ 0.0f, 0.0f, (float)W, (float)H };
        c.events      = nullptr;
        c.event_count = 0;

        Constraints con;
        con.min_w = con.max_w = (float)W;
        con.min_h = con.max_h = (float)H;
        it.measure(c, con);
        it.arrange(c, Rect{ 0.0f, 0.0f, (float)W, (float)H });
        it.render(c);
        set_display(shown);

        it.visible = visible;
        it.arrange(frame, saved);

        auto rgba = std::make_shared<std::vector<uint8_t>>();
        if (!gpu::render_to_rgba(dl, W, H, *rgba))
        {
            // Inside a Vulkan or Metal frame: keep the recorded draw list and
            // read it back just before the next frame opens, where the backend
            // allows it (run_deferred, off gpu::frame_begin's hook).
            deferred().push_back(Deferred{ std::make_shared<DrawList>(std::move(dl)), W, H, j.path, j.done });
            want_next_frame();
            continue;
        }
        encode_async(rgba, W, H, j.path, j.done);
    }
}

} // namespace

void grab_to_file(Item& item, const std::string& path, float w_dp, float h_dp, std::function<void(bool)> done)
{
    set_frame_grab_hook(&run_grabs);
    set_gpu_frame_begin_hook(&run_deferred);   // only Vulkan and Metal ever run it
    set_grab_item_gone_hook(&item_gone);
    item.grab_pending_ = true;
    jobs().push_back(Job{ &item, path, w_dp, h_dp, std::move(done) });
    want_next_frame();
}

} // namespace dil
