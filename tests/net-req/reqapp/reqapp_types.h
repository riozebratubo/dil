// The classes api.req maps its answers into.
//
// Separate from reqapp_screen.h because the generated header includes this one
// -- a `native { }` block in a .req is pasted into api.req.h -- while
// reqapp_screen.h includes api.req.h. The data goes under the plumbing, the
// screen on top of it.
#pragma once

#include <string>

#include "dil/runtime/dil_model.h"

namespace app {

// httpbin's /get, as much of it as the screen shows.
struct Info
{
    std::string url;
    std::string agent;
    std::string host;
};

// One row of httpbin's /json, which has an array at /slideshow/slides.
struct Slide
{
    std::string title;
    std::string type;
};

// What `into model "app::slides()"` fills: a real dil::VecModel, so the
// generated merge is compiled against the model DIL actually ships rather than
// against a test double.
inline dil::VecModel<Slide>& slides()
{
    static dil::VecModel<Slide> m;
    return m;
}

} // namespace app
