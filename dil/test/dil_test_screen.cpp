// dil::test::detail::ScreenHost. See dil_test_screen.h.

#include "dil/test/dil_test_screen.h"

#include "dil/render/dil_font.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_text_edit.h"

namespace dil {
namespace test {

namespace {

// What dil_test_fonts.cpp (written by dil_test.cmake) handed over from its
// static initializer: nothing at all in a program built without it.
struct Bundled
{
    const char*          name;
    int                  weight;
    const unsigned char* data;
    size_t               size;
};
std::vector<Bundled>& bundled()
{
    static std::vector<Bundled> v;
    return v;
}

bool              g_use_font = true;
dil::font::Face*  g_regular  = nullptr;   // ours, once installed

void install_default_font(float scale)
{
    if (!g_use_font)
        return;
    if (!g_regular)
    {
        // A face the suite installed itself, before its first screen, stays.
        if (dil::font::default_face() || bundled().empty())
            return;
        for (const Bundled& b : bundled())
        {
            dil::font::Face* f = dil::font::load_named(b.name, b.data, b.size, false);
            if (!f)
                continue;
            dil::font::register_face("sans-serif", b.weight, false, f);
            if (b.weight == dil::font::WeightNormal)
                g_regular = f;
        }
        if (!g_regular)
            return;
        dil::font::set_default_family("sans-serif");
    }
    else if (dil::font::default_face() != g_regular)
        return;   // replaced by the suite since: its choice
    // At this screen's own density, as a host sets 16 dp at its own.
    dil::font::set_default(g_regular, 16.0f * scale);
}

} // namespace

void use_default_font(bool on) { g_use_font = on; }

namespace detail {

void register_bundled_font(const char* name, int weight, const unsigned char* data, size_t size)
{
    bundled().push_back(Bundled{ name, weight, data, size });
}

// dil_test_grab.cpp hands prepare_grab_context() over from its static
// initializer, as dil_test_fonts.cpp does the faces: a program that never
// grabs -- the raw-cl.exe dtests leave dil_test_grab.cpp out -- needs no
// graphics context and still links.
static bool (*g_prepare_grab)() = nullptr;

void register_grab_context(bool (*prepare)())
{
    g_prepare_grab = prepare;
}

void prepare_screen(float scale)
{
    if (g_prepare_grab)
        g_prepare_grab();
    install_default_font(scale);
    dil::font::reset_atlas();
}

ScreenHost::ScreenHost(const ScreenOptions& opts)
    : opts_(opts), session_(input::new_session()), now_(opts.start)
{
    prepare_screen(opts_.scale);
    // This screen's clock is its own: its first frame is the program's first.
    dil::reset_frame_origin();
    // ...and so is its editors' clipboard: a test's copy and paste stay out
    // of the system's (dil_text_edit.h).
    dil::clipboard::set_private(true);
}

ScreenHost::~ScreenHost()
{
    input::delete_session(session_);
}

Frame ScreenHost::begin_frame()
{
    now_ += (double)opts_.dt;
    dil::set_frame_time(opts_.dt + idle_, now_);
    idle_ = 0.0f;
    const Rect r{ 0.0f, 0.0f, opts_.width * opts_.scale, opts_.height * opts_.scale };
    // The draw list's own top clip comes from the global display rect
    // (dil.cpp's begin_common), not from `r` below -- a UI test never sets
    // one otherwise, so it stayed {0,0,0,0} and grab() (dil_test_grab.h)
    // would have read back nothing. Sizing it to this screen every frame is
    // free for a test that never grabs.
    dil::set_display(r);
    return dil::begin_region(r, opts_.scale, session_);
}

void ScreenHost::press(int id, float x, float y, PointerDevice device)
{
    input::press(id, x, y, now_, device, kLeftButton, 1.0f, session_);
}

void ScreenHost::move(int id, float x, float y, PointerDevice device)
{
    input::move(id, x, y, now_, device, 1.0f, session_);
}

void ScreenHost::release(int id, float x, float y, PointerDevice device)
{
    input::release(id, x, y, now_, device, kLeftButton, session_);
}

void ScreenHost::cancel()
{
    input::cancel(now_, session_);
}

uint32_t ScreenHost::key(bool down, int key_code, int modifiers, const char* text)
{
    return input::key(down, key_code, modifiers, text, false, now_, session_);
}

void ScreenHost::teardown(Item& root)
{
    input::reset(&root, session_);
    // A dil::after/dil::every this screen's own handlers started would
    // otherwise sit in dil_after.cpp's process-wide queue, its std::function
    // often capturing `root` or one of this component's members, and fire
    // into freed memory the next time any test pumps timers.
    dil::cancel_all_timers();
}

} // namespace detail
} // namespace test
} // namespace dil
