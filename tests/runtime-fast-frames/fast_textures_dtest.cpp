// Fast frames and the textures their kept list samples (rendering review
// 2026-10-28), drawn with a GL context (tests/regress/dtest-run.ps1 links
// dil_test_grab.cpp) so the font atlas and the lists have real texture names:
// fast_dtest.cpp's suite has none. fast-test.dil is the screen.
//
//   .\tests\runtime-fast-frames\fast-textures-dtest.ps1
#include "fast-test.dil.h"

#include "dil/render/dil_font.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_grab.h"
#include "dil/test/dil_test_screen.h"

#include <string.h>

#include <string>

using dil::test::Screen;

namespace {

constexpr float kDt = 0.016f;

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;
    o.dt     = kDt;
    return o;
}

double g_now = 100.0;

// A frame as a host draws its screen (fast_dtest.cpp's): what fast frames
// note their items in.
void full(Screen<ui::FastTest>& s, float dt = kDt)
{
    dil::run_frame_tasks();
    g_now += dt;
    dil::set_frame_time(dt, g_now);
    const dil::Rect r{ 0.0f, 0.0f, 400.0f, 400.0f };
    dil::set_display(r);
    dil::Frame f = dil::begin_fullscreen(1.0f, r);
    (*s).build(f.ctx);
    dil::end(f);
}

dil::FrameWants wants() { return dil::take_frame_wants(); }

bool settle(Screen<ui::FastTest>& s)
{
    for (int i = 0; i < 30; ++i)
    {
        full(s);
        const dil::FrameWants w = wants();
        if (w.next && w.fast_only)
            return true;
    }
    return false;
}

bool fast(float dt = kDt)
{
    g_now += dt;
    dil::set_frame_time(dt, g_now);
    return dil::fast_frame(dt);
}

// A popup's frame, as a desktop host draws one: the screen's list kept aside.
template <class F>
void popup_frame(F draw)
{
    static dil::DrawList kept;
    std::swap(kept, dil::draw_list());
    draw();
    std::swap(kept, dil::draw_list());
    wants();
}

void check(bool ok, const std::string& what) { EXPECT2(ok, what); }

} // namespace

// A popup's frame between the screen's and its fast frames can rewrite a
// texture the screen's kept list samples: wipe a font atlas page to make room
// (the atlas spares only the pages its own frame drew from), give a ramp row
// to another gradient. The fast frame would draw the new pixels; it refuses.
// A texture the list does not sample changes nothing.
DIL_TEST(FastTextures, a_texture_rewritten_in_a_popup_refuses)
{
    Screen<ui::FastTest> s(opts());
    check(settle(s), "only the turning box asks for frames");
    dil::TextureId used = 0;
    for (const dil::DrawCmd& c : dil::draw_list().commands())
        if (c.tex && c.elem_count)
            used = c.tex;
    VERIFY2(used != 0, "the screen's list samples a texture");

    popup_frame([] { dil::note_texture(4000000u - 7u); });   // a name nothing drew from
    check(fast(), "another texture rewritten: fast frames go on");

    popup_frame([used] { dil::note_texture(used); });
    check(!fast(), "a texture the list samples rewritten: refused");
    full(s);
    wants();
    check(fast(), "after a full frame, fast frames again");
}

// The atlas adding a glyph where its page was empty changes no texel any
// glyph drawn before samples (each has a clear gutter), so the page keeps its
// version: every solid fill samples page 0's white texel, and a version
// moved by each new glyph made the whole screen damage and every layer drawn
// again. A wipe moves it.
DIL_TEST(FastTextures, a_new_glyph_keeps_the_atlas_version)
{
    Screen<ui::FastTest> s(opts());
    full(s);
    const dil::TextureId page = dil::draw_shared().white_tex;
    VERIFY2(page != 0, "the atlas has a page");
    // A system face, as sdf_text_dtest.cpp loads one: a dtest-run probe links none.
    const char* const kFonts[] = { "C:/Windows/Fonts/arial.ttf", "C:/Windows/Fonts/segoeui.ttf",
                                   "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                                   "/System/Library/Fonts/Supplemental/Arial.ttf" };
    dil::font::Face* face = dil::font::load_first(kFonts, 4);
    VERIFY2(face != nullptr, "a face to rasterise with");

    const uint32_t before = dil::texture_version(page);
    dil::DrawList dl;
    dl.begin(dil::ClipRect{ 0.0f, 0.0f, 400.0f, 400.0f });
    const char* text = "Qg@#%&";
    dil::font::draw(&dl, face, 37.25f, dil::Vec2(10.0f, 10.0f), 0xFF000000u, text, text + strlen(text), 0.0f);
    dil::font::flush_uploads();
    check(dil::texture_version(page) == before, "new glyphs uploaded: the page keeps its version");

    dil::font::reset_atlas();
    dil::font::flush_uploads();
    check(dil::texture_version(page) != before, "the atlas wiped: the page's version moves");
}
