// DIL's Query element. See dil_query.h for what it is and what it is not.
//
// Its own translation unit, so a screen that declares no Query references none
// of these symbols -- and, with them, none of dil::sql::qry's worker -- and the
// linker drops the lot.

#include "dil/runtime/dil_query.h"

#include <limits.h>

namespace dil {

QueryNode::QueryNode()
    : gen_(std::make_shared<uint32_t>(0))
{
    // In the tree, but not part of the picture: no size, no painting, no taps,
    // and no share of a layout's spacing. A Timer's arrangement exactly.
    no_layout = true;
    w_mode    = SizeMode::Affine;
    h_mode    = SizeMode::Affine;
}

QueryNode::~QueryNode()
{
    forget_unreached(this);
    // Whatever is running is stopped, and -- because the counter outlives this
    // node -- the completion the worker still owes finds a token that is no
    // longer current and touches nothing. Cancelling the handle drops it before
    // it can even land (`into model` included).
    ++*gen_;
    handle.cancel();
}

uint32_t QueryNode::begin()
{
    // A second run() while one is in flight supersedes it: the first is stopped
    // and says nothing.
    handle.cancel();
    handle = sql::qry::Handle();

    busy       = true;
    success    = false;
    failure    = 0;
    code       = 0;
    changes    = 0;
    last_rowid = 0;
    row_count  = 0;
    elapsed    = 0.0f;
    message.clear();
    landed_ = false;

    want_next_frame();
    return ++*gen_;
}

void QueryNode::settle(bool ok, int fail, int sqlite_code, std::string msg, int changes_made,
                       int64_t rowid, int64_t rows, int64_t elapsed_us)
{
    busy       = false;
    success    = ok;
    failure    = fail;
    code       = sqlite_code;
    message    = std::move(msg);
    changes    = changes_made;
    last_rowid = rowid > INT_MAX ? INT_MAX : rowid < INT_MIN ? INT_MIN : (int)rowid;
    row_count  = rows > INT_MAX ? INT_MAX : rows < 0 ? 0 : (int)rows;
    elapsed    = (float)elapsed_us / 1000.0f;
    landed_    = true;
    // Its handlers run in a tick, which the tree gives only what is shown;
    // They run for a Query in a hidden item too (review 2026-11-02f).
    tick_if_unreached(this, [](Item& it, const Ctx& c) { static_cast<QueryNode&>(it).tick(c); });

    // The handler runs in the next tick, which is inside build(), where every
    // other DIL handler runs. Landing happens at the top of a frame, so that tick
    // is this frame's -- but asking for one costs nothing and covers a host that
    // hands the answer over some other way.
    want_next_frame();
}

void QueryNode::cancel()
{
    handle.cancel();
    handle = sql::qry::Handle();
    ++*gen_;   // so the completion the worker still owes is dropped
    busy    = false;
    landed_ = false;
}

void QueryNode::tick(const Ctx&)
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
