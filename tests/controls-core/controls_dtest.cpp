// controls-test.dil driven through dil::test::Screen<T>
// instead of controls-test.cpp's hand-rolled frame()/tap(). Same screen,
// same checks, at the same scale (1.0, so a dp is a px) and frame step
// (16 ms), under either style.
//
//   .\tests\controls-core\controls-dtest.ps1 [-Style simple]
#include "controls-test.dil.h"
#include "theme.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 1400.0f;
    o.scale  = 1.0f;
    o.dt     = 0.016f;
    return o;
}

void check(bool ok, const std::string& what) { EXPECT2(ok, what); }

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

const std::vector<dil::Item*>& kids(const dil::Item* it)
{
    static const std::vector<dil::Item*> none;
    const std::vector<dil::Item*>* k = it ? it->child_list() : nullptr;
    return k ? *k : none;
}

dil::Item* kid(const dil::Item* it, size_t i)
{
    const auto& k = kids(it);
    return i < k.size() ? k[i] : nullptr;
}

dil::Item* child(Screen<ui::ControlsTest>& s, size_t i)
{
    return kid(&s.root(), i);
}

std::string rect(const dil::Rect& r)
{
    char b[96];
    snprintf(b, sizeof b, "%.0f,%.0f %.0fx%.0f", r.x, r.y, r.w, r.h);
    return b;
}

std::string hex(dil::Color c)
{
    char b[16];
    const uint32_t v = c.u32();
    snprintf(b, sizeof b, "#%02x%02x%02x%02x", v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, (v >> 24) & 0xff);
    return b;
}

// Where a Button keeps its parts: ButtonBase's come first (the press area
// and its two timers), then the background holder, then the label.
const size_t kArt = 3, kLabel = 4;

// What a Button's background holder shows: the style's art -- inside the
// Item that turns it over for a mirrored DelayButton -- or a replacement,
// which the holder holds itself.
dil::Color fill_of(const dil::Item* button)
{
    const dil::Item* art = kid(kid(button, kArt), 0);
    const dil::Panel* p  = dynamic_cast<const dil::Panel*>(art);
    // The wrapper is an Item with no fill of its own; the art is inside it.
    if (const dil::Panel* in = dynamic_cast<const dil::Panel*>(kid(art, 0)))
        if (!p || p->color.u32() == 0)
            p = in;
    return p ? p->color : dil::Color();
}

// The first Text anywhere inside: what a control shows, whatever the style
// wrapped it in.
const dil::Text* text_in(const dil::Item* it)
{
    if (!it)
        return nullptr;
    if (const dil::Text* t = dynamic_cast<const dil::Text*>(it))
        return t;
    for (const dil::Item* k : kids(it))
        if (const dil::Text* t = text_in(k))
            return t;
    return nullptr;
}

std::string label_of(const dil::Item* button)
{
    const dil::Text* t = text_in(kid(button, kLabel));
    return t ? t->text : std::string("(none)");
}

dil::Color ink_of(const dil::Item* button)
{
    const dil::Text* t = text_in(kid(button, kLabel));
    return t ? t->color : dil::Color();
}

void press(Screen<ui::ControlsTest>& s, const dil::Item* it, int held)
{
    const dil::Rect r = it->frame;
    s.press(1, r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    if (held > 1)
        s.frames(held - 1);
}

void release(Screen<ui::ControlsTest>& s, const dil::Item* it)
{
    const dil::Rect r = it->frame;
    s.release(1, r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    s.frames(2);
}

void tap(Screen<ui::ControlsTest>& s, const dil::Item* it)
{
    press(s, it, 1);
    release(s, it);
}

#ifdef DIL_STYLE_SIMPLE
const bool kSimple = true;
#else
const bool kSimple = false;
#endif

} // namespace

DIL_TEST(Controls, taps)
{
    Screen<ui::ControlsTest> s(opts());
    s.frames(3);

    tap(s, child(s, 3));
    same(std::to_string(s->c()), "1", "a Rectangle's onClicked");
    tap(s, kid(child(s, 2), 0));
    same(std::to_string(s->b()), "1", "a MouseArea's onClicked");
    tap(s, child(s, 1));
    same(std::to_string(s->a()), "1", "a Button's clicked");
    tap(s, kid(kid(child(s, 4), 0), 0));
    same(std::to_string(s->d()), "1", "a Button in a ScrollView");

    // Checkable: toggled, and checked flips.
    dil::Item* toggle = child(s, 5);
    tap(s, toggle);
    same(std::to_string(s->toggles()), "1", "toggled once");
    same(hex(fill_of(toggle)), hex(ui::Theme::checkedButtonColor()), "checked draws the checked colour");
    tap(s, toggle);
    same(std::to_string(s->toggles()), "2", "toggled twice");
    same(hex(fill_of(toggle)), hex(ui::Theme::buttonColor()), "unchecked draws the plain colour");

    // Disabled: no click, the disabled colours.
    dil::Item* dead = child(s, 6);
    tap(s, dead);
    same(std::to_string(s->dead()), "0", "a disabled Button does not click");
    same(hex(fill_of(dead)), hex(ui::Theme::disabledButtonColor()), "disabled background");
    same(hex(ink_of(dead)), hex(ui::Theme::disabledButtonTextColor()), "disabled text");

    // A replaced background: the screen's own element, following `down`.
    dil::Item* own = child(s, 7);
    same(std::to_string(kids(kid(own, kArt)).size()), "1", "the holder has one child");
    same(hex(fill_of(own)), "#0000ffff", "the replacement is drawn");
    press(s, own, 2);
    same(hex(fill_of(own)), "#00ff00ff", "the replacement reads the Button's down");
    release(s, own);
    same(hex(fill_of(own)), "#0000ffff", "and back up");

    // A colour given to a themed property.
    dil::Item* coloured = child(s, 8);
    same(hex(fill_of(coloured)), "#ff0000ff", "background given a colour");
    same(hex(ink_of(coloured)), "#00ffffff", "textColor given a colour");

    // A replaced label.
    same(label_of(child(s, 9)), "mine Labelled", "contentItem replaced");
    check(child(s, 9)->frame.h >= 20.0f, "a replaced label still sizes the Button");

    // Pressed: the style's art gets the down state; a given `down` holds it.
    dil::Item* plain = child(s, 1);
    same(label_of(plain), "Button", "the default label");
    check(plain->frame.w > 40.0f && plain->frame.h >= (kSimple ? 30.0f : 40.0f),
          "the Button's size (got " + rect(plain->frame) + ")");

    // A replaced label that is wider than the style's own: the button grows to
    // it, so nothing is cut off.
    {
        const dil::Item* w = child(s, 13);
        const dil::Text* t = text_in(kid(w, kLabel));
        check(t != nullptr, "the wide button has its own label");
        if (t)
        {
            check(w->frame.w >= t->content_width(),
                  "a Button is at least as wide as the label put in it (button " +
                      std::to_string((int)w->frame.w) + ", label " +
                      std::to_string((int)t->content_width()) + ")");
            check(t->frame.w >= t->content_width(), "...and the label is not squeezed");
        }
    }

    // Auto-repeat: a click after the delay, then one per interval, and one
    // more on the release -- AbstractButton triggers on the release
    // whatever its repeat timer did (only a hold or a double holds it back).
    dil::Item* rep = child(s, 11);
    press(s, rep, 50);   // 800 ms
    int got = s->repeats();
    check(got >= 5 && got <= 7, "auto-repeat clicks while held (got " + std::to_string(got) + ")");
    release(s, rep);
    same(std::to_string(s->repeats()), std::to_string(got + 1), "the release clicks once more");
    got = s->repeats();
    tap(s, rep);
    same(std::to_string(s->repeats()), std::to_string(got + 1), "a short tap clicks once");
}

DIL_TEST(Controls, theme)
{
    ui::Theme::set_dark(false);
    Screen<ui::ControlsTest> s(opts());
    s.frames(3);

    dil::Item* win = child(s, 10);
    const dil::Panel* wp = dynamic_cast<const dil::Panel*>(win);
    const std::string light_window = hex(ui::Theme::window());
    same(hex(wp->color), light_window, "light window colour");
    const std::string light_button = hex(fill_of(child(s, 1)));
    same(light_button, hex(ui::Theme::buttonColor()), "light button colour");

    // From C++.
    ui::Theme::set_dark(true);
    s.frames(2);
    same(hex(wp->color), hex(ui::Theme::window()), "dark window colour");
    check(hex(wp->color) != light_window, "the window changed colour");
    same(hex(fill_of(child(s, 1))), hex(ui::Theme::buttonColor()), "dark button colour");
    same(hex(ink_of(child(s, 1))), hex(ui::Theme::buttonTextColor()), "dark button text");

#ifndef DIL_STYLE_SIMPLE
    same(hex(ui::Theme::primary()), "#d0bcffff", "Material dark primary");
    same(hex(ui::Theme::surface()), "#141218ff", "Material dark surface");
    same(hex(ui::Theme::disabledText()), "#e6e0e961", "disabledText is 38% of onSurface");
#else
    same(hex(ui::Theme::primary()), "#a48bffff", "Simple dark primary");
    same(hex(ui::Theme::surface()), "#15151cff", "Simple dark surface");
#endif

    // From a handler.
    s.call(&ui::ControlsTest::fn_flipTheme);
    check(!ui::Theme::dark(), "the handler switched to light");
    same(hex(wp->color), light_window, "light again");

    // An accent.
    ui::Theme::set_accentLight(dil::Color::rgba(0, 0x6a, 0x6a, 255));
    s.frames(2);
    same(hex(ui::Theme::primary()), "#006a6aff", "primary follows the accent");
    ui::Theme::set_accentLight(dil::Color::rgba(0x7a, 0x5a, 0xf0, 255));
    s.frames(1);
}
