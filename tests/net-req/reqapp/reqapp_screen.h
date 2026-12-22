#pragma once

// What reqapp.dil's `native { }` blocks reach for: one function, which is what
// a request costs an app once its .req has been compiled.
//
// A template so that nothing here has to name the generated screen class --
// the screen passes itself, exactly as samples/fetch does.

#include "api.req.h"

// Progress, onto whichever of the screen's properties it declares. Header-only
// and reached only from here, so an app that does not want it links none of it.
#include "dil/net/dil_net_req_screen.h"

#include <stdio.h>

namespace app {

template <class Screen>
void fetch(Screen& s)
{
    Screen* screen = &s;
    screen->set_busy(true);
    screen->set_status("Asking...");

    req::GetAnything r;
    r.set_show_env(true);

    // The handler runs on the frame thread, at the top of the frame that takes
    // it, so writing a property here is as ordinary as writing it from an
    // onClicked.
    r.send([screen](const req::GetAnything::Result& res) {
        screen->set_busy(false);
        if (res.success)
            screen->set_status("200, " + std::to_string(res.text.size()) + " bytes in " +
                               std::to_string(res.total_ms) + " ms");
        else
            screen->set_status(res.summary());
    });
}

// The second half of the same story: an answer that is mapped rather than
// handed over as text. What the app writes is still only the call -- the walk
// from the document into app::Info and into the model is compiled.
template <class Screen>
void fetch_json(Screen& s)
{
    Screen* screen = &s;
    screen->set_busy(true);
    screen->set_status("Asking...");

    req::GetInfo info;
    info.send([screen](const req::GetInfo::Result& res) {
        if (!res.success)
        {
            screen->set_busy(false);
            screen->set_status(res.summary());
            return;
        }

        screen->set_status("as " + res.value.agent + " from " + res.value.host);

        // ...and then the array, into the model the .req named.
        req::ListSlides rows;
        rows.send([screen](const req::ListSlides::Result& r2) {
            screen->set_busy(false);
            if (!r2.success)
                screen->set_status(r2.summary());
            else
                screen->set_status(std::to_string(r2.row_count) + " slides, first \"" +
                                   (app::slides().count() ? app::slides().row(0).title
                                                          : std::string("-")) +
                                   "\"");
        });
    });
}

// A file result, watched the way a screen watches one.
//
// Nothing is said about where it goes: the .req names {cache}, and the .req
// runtime asks the platform for that the first time it is needed -- the
// activity's cache directory on the phone, %LOCALAPPDATA%\dil\<app>\cache in
// the preview.
//
// The second argument to send() is what makes the bar move. progress_into()
// writes `progress` and `received` because this screen declares them; a screen
// that declares neither gets a handler that does nothing, decided by the C++
// compiler rather than by a list kept in step by hand.
template <class Screen>
void fetch_image(Screen& s)
{
    Screen* screen = &s;
    screen->set_busy(true);
    screen->set_progress(0.0f);
    screen->set_status("Downloading...");

    req::GetImage r;
    r.send(
        [screen](const req::GetImage::Result& res) {
            screen->set_busy(false);
            if (res.success)
                screen->set_status(res.filename + ", " + std::to_string(res.received) +
                                   " bytes -> " + res.path);
            else
                screen->set_status(res.summary());
        },
        dil::net::req::progress_into(screen));
}

// The other direction: a multipart upload whose file part is a file the app
// wrote a moment ago. What the .req declares is `param post file "photo"`, so
// the setter takes a path and the part is built from it as the body is sent.
template <class Screen>
void post_photo(Screen& s)
{
    Screen* screen = &s;

    // Something to send. A real app would have a picture; this one makes the
    // smallest PNG there is, so the sample needs no asset.
    static const unsigned char kPng[] = {
        0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48,
        0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00,
        0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00, 0x0a, 0x49, 0x44, 0x41, 0x54, 0x78,
        0x9c, 0x63, 0x00, 0x01, 0x00, 0x00, 0x05, 0x00, 0x01, 0x0d, 0x0a, 0x2d, 0xb4, 0x00,
        0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82
    };

    const std::string dir = dil::net::req::dirs().cache + "/reqapp";
    dil::net::req::make_directories(dir);

    const std::string path = dir + "/dot.png";
    if (FILE* f = fopen(path.c_str(), "wb"))
    {
        fwrite(kPng, 1, sizeof kPng, f);
        fclose(f);
    }

    screen->set_busy(true);
    screen->set_progress(0.0f);
    screen->set_status("Uploading...");

    req::PostPhoto r;
    r.set_photo(path);
    r.send(
        [screen](const req::PostPhoto::Result& res) {
            screen->set_busy(false);
            if (!res.success)
            {
                screen->set_status(res.summary());
                return;
            }
            // httpbin puts a form part under "form" and a file part under
            // "files", so finding both says the body was really multipart.
            const bool note  = res.text.find("\"note\"") != std::string::npos;
            const bool photo = res.text.find("\"photo\"") != std::string::npos;
            screen->set_status(std::string("uploaded: note ") + (note ? "yes" : "no") +
                               ", photo " + (photo ? "yes" : "no") + ", " +
                               std::to_string(res.sent) + " bytes sent");
        },
        dil::net::req::progress_into(screen));
}

} // namespace app
