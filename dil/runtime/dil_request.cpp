// DIL's Request element. See dil_request.h for what it is and what it is not.
//
// Its own translation unit, so a screen that declares no Request references
// none of these symbols -- and, with them, none of dil::net -- and the linker
// drops the lot.

#include "dil/runtime/dil_request.h"

namespace dil {

RequestNode::RequestNode()
    : gen_(std::make_shared<uint32_t>(0))
{
    // In the tree, but not part of the picture: no size, no painting, no taps,
    // and no share of a layout's spacing. A Timer's arrangement exactly.
    no_layout = true;
    w_mode    = SizeMode::Affine;
    h_mode    = SizeMode::Affine;
}

RequestNode::~RequestNode()
{
    forget_unreached(this);
    // Whatever is on the wire is stopped, and -- because the counter outlives
    // this node -- the completion dil::net still owes finds a token that is no
    // longer current and touches nothing.
    ++*gen_;
    if (handle.valid())
        handle.cancel();
}

uint32_t RequestNode::begin()
{
    // A second send() while one is in flight supersedes it: the first is
    // stopped and says nothing.
    if (handle.valid())
        handle.cancel();
    handle = net::Handle();

    busy     = true;
    progress = -1.0f;   // nothing has been counted yet: an indeterminate bar
    sent     = 0.0f;
    received = 0.0f;
    attempt  = 1;
    success  = false;
    status   = 0;
    failure  = 0;
    message.clear();
    url.clear();
    landed_ = false;

    want_next_frame();
    return ++*gen_;
}

void RequestNode::note(const net::Progress& p)
{
    progress = p.fraction();
    sent     = (float)p.sent;
    received = (float)p.received;
    attempt  = p.attempt;
    want_next_frame();
}

void RequestNode::settle(bool ok, int st, int fail, std::string msg, std::string where, int64_t up,
                         int64_t down, int attempts)
{
    busy     = false;
    success  = ok;
    status   = st;
    failure  = fail;
    message  = std::move(msg);
    url      = std::move(where);
    sent     = (float)up;
    received = (float)down;
    attempt  = attempts;
    progress = ok ? 1.0f : progress;
    landed_  = true;
    // Its handlers run in a tick, which the tree gives only what is shown;
    // They run for a Request in a hidden item too (review 2026-11-02f).
    tick_if_unreached(this, [](Item& it, const Ctx& c) { static_cast<RequestNode&>(it).tick(c); });

    // The handler runs in the next tick, which is inside build(), where every
    // other DIL handler runs. Landing happens at the top of a frame, so that
    // tick is this frame's -- but asking for one costs nothing and covers a
    // host that hands the answer over some other way.
    want_next_frame();
}

void RequestNode::cancel()
{
    if (handle.valid())
        handle.cancel();
    handle = net::Handle();
    ++*gen_;   // so the completion dil::net still owes is dropped
    busy    = false;
    landed_ = false;
}

void RequestNode::tick(const Ctx&)
{
    if (!landed_)
        return;
    landed_ = false;
    if (success)
    {
        if (on_finished)
            on_finished(finished_ctx);
    }
    else if (on_failed)
    {
        on_failed(failed_ctx);
    }
}

} // namespace dil
