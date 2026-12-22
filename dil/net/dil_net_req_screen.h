// Progress, onto a DIL screen, without the app writing the glue.
//
// A request's progress arrives on the frame thread, at most once a frame, as a
// dil::net::Progress. What a screen wants is not that struct but its own
// properties moving, so that the interface follows by binding and a handler
// written in DIL runs -- and this is the one line that joins the two:
//
//     req::GetPhoto r;
//     r.set_Number("1224");
//     r.send([screen](const req::GetPhoto::Result& res) { ... },
//            rq::progress_into(screen));
//
// The screen declares whichever of these it cares about, and nothing else has
// to be said anywhere:
//
//     Screen : Item {
//         id: app
//
//         property real progress: 0    // 0..1, and -1 when the total is unknown
//         property real sent:     0    // bytes of the request written so far
//         property real received: 0    // bytes of the answer read so far
//         property int  attempt:  1    // which try this is, with `retry`
//
//         // A handler in DIL, run by the property changing -- which is what
//         // an on<Property>Changed watcher is for.
//         onProgressChanged: { app.label = Math.round(app.progress * 100) + "%" }
//
//         ProgressBar { value: app.progress >= 0 ? app.progress : 0
//                       indeterminate: app.progress < 0 }
//     }
//
// A property the screen does not declare is not written: which of the four
// exist is decided by the C++ compiler at the point below, the same way a
// mapped member picks between a setter and a field, so there is no list to
// keep in step and no cost for the ones a screen does not want.
//
// Header-only and reached only from app code: an app that never names it
// links nothing of it. It does not include the .dil header -- it needs no type
// but the screen's own, which the caller already has.
#pragma once

#include "dil/net/dil_net.h"

namespace dil {
namespace net {
namespace req {

namespace detail {

// Run `c(o)` if that compiles, and do nothing at all if it does not. The same
// trailing-return-type trick DIL_REQ_SET uses: substituting the screen's type
// checks the call in the immediate context, so a screen without that setter is
// a deduction failure rather than an error.
template <class Obj, class Call>
auto if_it_compiles_(Obj& o, Call c, int) -> decltype(c(o), void())
{
    c(o);
}

template <class Obj, class Call>
void if_it_compiles_(Obj&, Call, long)
{
}

template <class Obj, class Call>
void if_it_compiles(Obj& o, Call c)
{
    if_it_compiles_(o, c, 0);
}

} // namespace detail

// obj.set_<name>(value), or nothing when the screen declares no such property.
#define DIL_REQ_TRY_SET(obj_, name_, value_)                                                  \
    ::dil::net::req::detail::if_it_compiles(                                                  \
        (obj_), [&](auto& o__) -> decltype(o__.set_##name_(value_), void()) {                 \
            o__.set_##name_(value_);                                                          \
        })

// A ProgressHandler that writes whichever of `progress`, `sent`, `received`
// and `attempt` the screen declares. `screen` must outlive the request, which
// is the same rule every handler that captures a screen already keeps.
template <class Screen>
ProgressHandler progress_into(Screen* screen)
{
    return [screen](const Progress& p) {
        if (!screen)
            return;
        DIL_REQ_TRY_SET(*screen, progress, (float)p.fraction());
        DIL_REQ_TRY_SET(*screen, sent, (float)p.sent);
        DIL_REQ_TRY_SET(*screen, received, (float)p.received);
        DIL_REQ_TRY_SET(*screen, attempt, (int)p.attempt);
    };
}

// The same, for a screen that would rather be told in its own words: any
// member taking the fraction, which is a setter under another name, a native
// function, or a `callback`'s emit_<name>().
//
//     r.send(done, rq::progress_to(screen, &Screen::set_bar));
//     r.send(done, rq::progress_to(screen, &Screen::emit_progressed));
template <class Screen, class Fn>
ProgressHandler progress_to(Screen* screen, Fn fn)
{
    return [screen, fn](const Progress& p) {
        if (screen)
            (screen->*fn)((float)p.fraction());
    };
}

} // namespace req
} // namespace net
} // namespace dil
