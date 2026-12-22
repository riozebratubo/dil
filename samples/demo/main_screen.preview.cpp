// What ui/main_screen.dil needs from the app, supplied for the preview.
//
// The screen's `native { #include "app_state.h" }` block names app code that the
// Android app defines in demo.cpp. The preview does not compile the app's
// main.cpp -- it is EGL, JNI and a NativeActivity -- so anything that block
// reaches for has to come from somewhere, and this is it.
//
// dil_add_preview() picks up any <stem>.preview.cpp sitting beside its .dil, so
// nothing has to be listed anywhere for this to be compiled in.
//
// A `bind` is compiled out of preview builds -- the panel owns
// those properties and edits them through their setters, so `frames` is a widget
// rather than whatever this file says. The definition below is what keeps the
// `native` block's header honest, and what a screen that really used app state
// in a native function would need.

#include "app_state.h"

#include "dil/runtime/dil.h"

// The address book the models page shows. The app compiles it as one of its
// own SOURCES; the preview builds no app code, so it is compiled here, into
// the same place as the screen that names it.
#include "contacts.cpp"

#include <string.h>

//-----------------------------------------------------------------------------
// An image provider
//-----------------------------------------------------------------------------
//
// `source: "image://swatch/6fbf5f"` asks C++ for a picture rather than naming a
// file. What comes back here is a flat colour with a lighter band across it,
// which is enough to show that the pixels came from code; a real one would be a
// chart, a QR code, or a thumbnail out of a database.

namespace {

bool swatch_provider(const char* id, std::vector<uint8_t>& rgba, int& width, int& height)
{
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };

    uint8_t rgb[3] = { 128, 128, 128 };
    if (id && strlen(id) >= 6)
        for (int i = 0; i < 3; ++i)
        {
            const int a = hex(id[i * 2]), b = hex(id[i * 2 + 1]);
            if (a < 0 || b < 0)
                return false;
            rgb[i] = (uint8_t)(a * 16 + b);
        }

    width  = 32;
    height = 32;
    rgba.assign((size_t)width * height * 4, 255);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
            uint8_t* p = &rgba[((size_t)y * width + x) * 4];
            const int lift = (y > 10 && y < 16) ? 60 : 0;
            for (int k = 0; k < 3; ++k)
            {
                const int v = rgb[k] + lift;
                p[k] = (uint8_t)(v > 255 ? 255 : v);
            }
            p[3] = 255;
        }
    return true;
}

} // namespace

namespace app {

State state = {};

} // namespace app

// Registered before any screen is built: dil_add_preview() compiles this file
// into the preview, and a static does the registering with no call to make.
namespace {
struct RegisterSwatch
{
    RegisterSwatch() { dil::add_image_provider("swatch", &swatch_provider); }
};
RegisterSwatch g_register_swatch;
} // namespace
