// The members the controls share mean the same on every one of them
// (common-1115-probe.dil): the controls review of 2026-11-15, item 2. They
// are declared once -- ControlBase's padding family and spacing, ButtonBase's
// icon and font groups -- instead of in each control's own file.
//
//   .\tests\controls-core\common-1115-dtest.ps1
#include "common-1115-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;
using C = ui::Ctl1115Common;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 1400.0f;
    o.scale  = 1.0f;
    return o;
}

const int kControls = 28;

// The Text that says `what` under `it`.
const dil::Text* text_under(const dil::Item* it, const std::string& what)
{
    if (!it)
        return nullptr;
    if (const dil::Text* t = dynamic_cast<const dil::Text*>(it))
        if (t->text == what)
            return t;
    if (const std::vector<dil::Item*>* kids = it->child_list())
        for (const dil::Item* k : *kids)
            if (const dil::Text* t = text_under(k, what))
                return t;
    return nullptr;
}

}   // namespace

// `padding: 3` is 3 on every side of every control: each side follows its
// pair and each pair `padding`. (A Button took `padding` and ignored it; a
// CheckBox had none; a Dialog's reached three sides; a Menu's only two.)
DIL_TEST(Ctl1115Common, padding_written_is_every_side_on_every_control)
{
    Screen<C> s(opts());
    s.frames(3);
    for (int k = 0; k < kControls; ++k)
    {
        const std::string name = s->fn_name(k);
        DIL_EXPECT_COMPARE(name + ": " + s->fn_pads(k, true), name + ": 3 3 3 3");
    }
}

// Left alone, a control keeps the room its style gives it, which is often
// not one number: the same sides as before the members moved to one place.
DIL_TEST(Ctl1115Common, padding_left_alone_is_the_styles)
{
    Screen<C> s(opts());
    s.frames(3);
    const auto four = [](double l, double r, double t, double b) {
        char buf[96];
        snprintf(buf, sizeof buf, "%g %g %g %g", l, r, t, b);
        return std::string(buf);
    };
    using T = ui::Theme;
    // ItemDelegate (7): the style's 16 at the ends, 8 above and below.
    DIL_EXPECT_COMPARE(s->fn_pads(7, false), four(T::delegatePadding(), T::delegatePadding(),
                                                  T::delegateVerticalPadding(), T::delegateVerticalPadding()));
    // Pane (12): one number.
    DIL_EXPECT_COMPARE(s->fn_pads(12, false), four(T::framePadding(), T::framePadding(), T::framePadding(), T::framePadding()));
    // ToolBar (16): at its ends only.
    DIL_EXPECT_COMPARE(s->fn_pads(16, false), four(T::toolBarPadding(), T::toolBarPadding(), 0, 0));
    // TextField (19): more at the ends than above and below.
    DIL_EXPECT_COMPARE(s->fn_pads(19, false), four(T::textFieldPaddingX(), T::textFieldPaddingX(),
                                                   T::textFieldPaddingY(), T::textFieldPaddingY()));
    // Dialog (24): its own top.
    DIL_EXPECT_COMPARE(s->fn_pads(24, false), four(T::dialogPadding(), T::dialogPadding(), T::dialogTopPadding(), T::dialogPadding()));
    // Menu (25): its own sides.
    DIL_EXPECT_COMPARE(s->fn_pads(25, false), four(T::menuSidePadding(), T::menuSidePadding(), T::menuPadding(), T::menuPadding()));
    // `padding` itself still reads what it did where screens read it.
    DIL_EXPECT_COMPARE(s->dg0().padding(), (double)T::dialogPadding());
    DIL_EXPECT_COMPARE(s->idl0().padding(), (double)T::delegatePadding());
}

// The written padding is where the content really goes, not only what the
// property says: a Label's box grows by it, and a Button's label keeps clear.
DIL_TEST(Ctl1115Common, padding_moves_what_is_drawn)
{
    Screen<C> s(opts());
    s.frames(3);
    const dil::Rect plain = s.find("#lb0").rect(), padded = s.find("#lb3").rect();
    DIL_EXPECT_COMPARE(padded.w - plain.w, 6.0f);
    DIL_EXPECT_COMPARE(padded.h - plain.h, 6.0f);
    // A Button with 3 beside its label is narrower than the style's 24.
    DIL_EXPECT(s.find("#idl3").rect().h < s.find("#idl0").rect().h + 0.5f);
    const dil::Text* in = text_under(s.find("#cd3").item(), "c");
    DIL_EXPECT(in != nullptr);
    if (in)
        DIL_EXPECT(in->frame.x - s.find("#cd3").rect().x < 3.5f + 0.01f);   // 16 as the style leaves it
}

// font group reaches the label on the buttons too: underline,
// strikeout, capitalization and letterSpacing were a TextField's and a
// Label's alone.
DIL_TEST(Ctl1115Common, the_font_group_reaches_a_buttons_label)
{
    Screen<C> s(opts());
    s.frames(3);
    const dil::Text* a = text_under(s.find("#fancy").item(), "fancy");
    DIL_EXPECT(a != nullptr);
    if (a)
    {
        DIL_EXPECT(a->font_underline);
        DIL_EXPECT(a->font_strikeout);
        DIL_EXPECT(a->capitalization == dil::Capitalization::AllUppercase);
        DIL_EXPECT_COMPARE(a->letter_spacing, 2.0f);
    }
    const dil::Text* b = text_under(s.find("#fancyBox").item(), "fancy");
    DIL_EXPECT(b != nullptr);
    if (b)
    {
        DIL_EXPECT(b->font_underline);
        DIL_EXPECT(b->capitalization == dil::Capitalization::AllUppercase);
    }
    const dil::Text* c = text_under(s.find("#fancyRow").item(), "fancy");
    DIL_EXPECT(c != nullptr);
    if (c)
    {
        DIL_EXPECT(c->font_strikeout);
        DIL_EXPECT_COMPARE(c->letter_spacing, 2.0f);
    }
}

// the wheelEnabled: off, the wheel over a control is the page's; on, a
// notch steps it and says what a key's step says.
DIL_TEST(Ctl1115Common, the_wheel_steps_a_control_that_asks_for_it)
{
    Screen<C> s(opts());
    s.frames(3);
    DIL_EXPECT_COMPARE(s->fn_wheels(), std::string("5 5 5 5 2 2 1 "));
    const char* ids[] = { "#wsOff", "#ws", "#wd", "#wp", "#wc", "#wt", "#wb" };
    for (const char* id : ids)
    {
        const dil::Rect r = s.find(id).rect();
        s.hover(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
        s.wheel(r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, 1.0f);
        s.frames(3);
    }
    // A notch away: the Slider, the Dial and the SpinBox a step up; the
    // ComboBox, the Tumbler and the TabBar the one before. The Slider that
    // did not ask stays, and says nothing.
    DIL_EXPECT_COMPARE(s->fn_wheels(), std::string("5 6 6 6 1 1 0 sdpc"));
    for (const char* id : ids)
    {
        const dil::Rect r = s.find(id).rect();
        s.wheel(r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, -1.0f);
        s.frames(3);
    }
    DIL_EXPECT_COMPARE(s->fn_wheels(), std::string("5 5 5 5 2 2 1 sdpcsdpc"));
}
