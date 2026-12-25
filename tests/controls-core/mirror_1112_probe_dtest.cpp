// Controls under LayoutMirroring and in a right-to-left language
// (mirror-1112-probe.dil). The numbers are the reference controls, from
// the recorded run in the review of 2026-11-12d; the comment beside a check is
// what DIL said before, when a control asked only the language.
//
//   .\tests\controls-core\mirror-1112-dtest.ps1
#include "mirror-1112-probe.dil.h"

#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;
    return o;
}

template <class T>
void key(Screen<T>& s, int k)
{
    dil::input::key(true, k, 0, "", false, s.now(), s.session());
    s.frames(2);
    dil::input::key(false, k, 0, "", false, s.now(), s.session());
    s.frames(2);
}

// The language for one test, and the one before it back afterwards: the
// probes share a process.
struct Language
{
    std::string was;
    explicit Language(const char* code) : was(dil::i18n::current_language()) { dil::i18n::set_language(code); }
    ~Language() { dil::i18n::set_language(was.c_str()); }
};

} // namespace

// expected: "slider true 0.70 pb true 0.70 sw true sb true"; Left then gives 0.40,
// and the Dial 0.60. In DIL nothing was mirrored: the layout turned over and
// the controls in it did not.
DIL_TEST(Mirror1112, controls_follow_layout_mirroring)
{
    using P = ui::Mirror1112;
    Screen<P> s(opts());
    s.settle();
    s.frames(3);
    DIL_EXPECT(s->sliderMirrored());                 // false
    DIL_EXPECT_NEAR(s->sliderAt(), 0.7, 0.001);      // 0.3
    DIL_EXPECT(s->barMirrored());                    // false
    DIL_EXPECT_NEAR(s->barAt(), 0.7, 0.001);         // 0.3
    DIL_EXPECT(s->switchMirrored());                 // false
    DIL_EXPECT(s->spinMirrored());                   // false

    // Left is towards the end of a mirrored slider. A dial's face is not
    // turned over, so its keys are not either: Left turns it down in every
    // language (controls review 2026-12-25d; it went up, the needle to the
    // right).
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_toSlider(c); });
    s.frames(2);
    key(s, dil::keys::Key_Left);
    DIL_EXPECT_NEAR(s->sliderValue(), 0.4, 0.001);   // 0.2
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_toDial(c); });
    s.frames(2);
    key(s, dil::keys::Key_Left);
    DIL_EXPECT_NEAR(s->dialValue(), 0.4, 0.001);

    // A press a quarter of the way along from the left is three quarters of
    // the way up a mirrored slider.
    const dil::PointerDevice mouse = dil::PointerDevice::Mouse;
    dil::input::press(0, 125.0f, 34.0f, s.now(), mouse, dil::kLeftButton, 1.0f, s.session());
    s.frames(2);
    dil::input::move(0, 127.0f, 34.0f, s.now(), mouse, 1.0f, s.session());
    s.frames(2);
    dil::input::move(0, 125.0f, 34.0f, s.now(), mouse, 1.0f, s.session());
    s.frames(2);
    dil::input::release(0, 125.0f, 34.0f, s.now(), mouse, dil::kLeftButton, s.session());
    s.frames(2);
    DIL_EXPECT(s->sliderValue() > 0.65 && s->sliderValue() < 0.85);

    // Turned back while it runs: expected "unflipped false 0.40 false".
    const double value = s->sliderValue();
    s.call_with([](P& p, const dil::Ctx&) { p.set_flipped(false); });
    s.settle();
    s.frames(3);
    DIL_EXPECT(!s->sliderMirrored());
    DIL_EXPECT_NEAR(s->sliderAt(), value, 0.001);
    DIL_EXPECT(!s->spinMirrored());
}

// Arabic, and nothing written: the screen is mirrored and its controls with
// it, the part that writes `LayoutMirroring.enabled: false` is not (its Slider
// was, the language being all it asked), and a popup -- a tree of its own,
// which no container hands anything -- is laid out right to left too (it was
// not: only the controls in it that asked the language were).
DIL_TEST(Mirror1112, the_language_decides_where_nothing_is_written)
{
    using P = ui::Mirror1112Language;
    Language ar("ar");
    Screen<P> s(opts());
    s.settle();
    s.frames(3);
    DIL_EXPECT(s->rowTurned());
    DIL_EXPECT(s->followsMirrored());
    DIL_EXPECT(!s->keptMirrored());                  // true
    DIL_EXPECT_NEAR(s->keptAt(), 0.3, 0.001);        // 0.7
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_show(c); });
    s.settle();
    s.frames(3);
    DIL_EXPECT(s->popRowTurned());                   // false
    DIL_EXPECT(s->popMirrored());
}

// ...and in a left-to-right language none of it is.
DIL_TEST(Mirror1112, nothing_is_mirrored_left_to_right)
{
    using P = ui::Mirror1112Language;
    Language en("");
    Screen<P> s(opts());
    s.settle();
    s.frames(3);
    DIL_EXPECT(!s->rowTurned());
    DIL_EXPECT(!s->followsMirrored());
    DIL_EXPECT(!s->keptMirrored());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_show(c); });
    s.settle();
    s.frames(3);
    DIL_EXPECT(!s->popRowTurned());
    DIL_EXPECT(!s->popMirrored());
}

// The pages of a mirrored SwipeView run from the right: a short drag leaves it
// on its first page (the content was still where an unmirrored view starts,
// which mirrored is the LAST page: any touch landed there), and the next page
// is brought in from the left.
DIL_TEST(Mirror1112, a_mirrored_swipe_view_starts_on_its_first_page)
{
    using P = ui::Mirror1112Swipe;
    Screen<P> s(opts());
    s.settle();
    s.frames(3);
    const dil::PointerDevice touch = dil::PointerDevice::Touch;
    auto drag = [&](float from, float to) {
        dil::input::press(0, from, 40.0f, s.now(), touch, dil::kLeftButton, 1.0f, s.session());
        s.frames(2);
        for (int i = 1; i <= 5; ++i)
        {
            dil::input::move(0, from + (to - from) * (float)i / 5.0f, 40.0f, s.now(), touch, 1.0f, s.session());
            s.frames(2);
        }
        dil::input::release(0, to, 40.0f, s.now(), touch, dil::kLeftButton, s.session());
        s.frames(2);
        s.idle(700);
        s.frames(3);
    };
    DIL_EXPECT_COMPARE(s->page(), 0);
    drag(200.0f, 184.0f);
    DIL_EXPECT_COMPARE(s->page(), 0);   // 3
    drag(80.0f, 330.0f);                // the page to the left comes in
    DIL_EXPECT_COMPARE(s->page(), 1);
    drag(330.0f, 80.0f);
    DIL_EXPECT_COMPARE(s->page(), 0);
}

// An Image is an Item: LayoutMirroring.enabled written on it mirrors its
// layout (and with childrenInherit what it holds) and leaves the picture as it
// is; `mirror` turns the picture and leaves the layout. Item::mirror and
// Image::mirror were two members with one name, and dilc's `pic.mirror = ...`
// for LayoutMirroring.enabled found the Image's (review 2026-11-16).
DIL_TEST(Mirror1112, layout_mirroring_on_an_image_is_not_its_mirror)
{
    using P = ui::Mirror1112Image;
    Screen<P> s(opts());
    s.settle();
    s.frames(3);
    DIL_EXPECT(!s->pictureTurned());   // true
    DIL_EXPECT(s->layoutTurned());     // false
    DIL_EXPECT(s->rowTurned());        // false
    DIL_EXPECT(s->otherTurned());
    DIL_EXPECT(!s->otherLayout());
}
