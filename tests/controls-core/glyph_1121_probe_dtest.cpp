// icon.glyph / icon.family on the controls' labels (glyph-1121-probe.dil),
// added for an app's menu.
//
//   .\tests\controls-core\glyph-1121-dtest.ps1
#include "glyph-1121-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;
using G = ui::Glyph1121;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;
    return o;
}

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

bool shown(const dil::Item* it)
{
    for (; it; it = it->parent)
        if (!it->visible)
            return false;
    return true;
}

const std::string kEdit = "\xEE\x9C\x8F";      // U+E70F
const std::string kSave = "\xEE\x9D\x8E";      // U+E74E
const std::string kCancel = "\xEE\x9C\x91";    // U+E711
const std::string kGear = "\xEE\x9C\x93";      // U+E713
const std::string kRefresh = "\xEE\x9C\xAC";   // U+E72C

}   // namespace

// The glyph is drawn in the icon's box, before the text, in the font given,
// and the text moves over by the icon and the spacing as it does for a picture.
DIL_TEST(Glyph1121, glyph_sits_where_the_picture_would)
{
    Screen<G> s(opts());
    s.frames(3);
    const dil::Text* g = text_under(s.find("#idg").item(), kEdit);
    DIL_EXPECT(g != nullptr);
    if (!g)
        return;
    DIL_EXPECT(shown(g));
    DIL_EXPECT_COMPARE(g->frame.w, 16.0f);
    const dil::Text* withIcon = text_under(s.find("#idg").item(), "Edit");
    const dil::Text* plain    = text_under(s.find("#idn").item(), "Edit");
    DIL_EXPECT(withIcon && plain);
    if (withIcon && plain)
    {
        // The label starts past the glyph: by its 16 and the row's spacing.
        DIL_EXPECT(withIcon->frame.x > plain->frame.x + 16.0f);
        DIL_EXPECT(g->frame.x + g->frame.w <= withIcon->frame.x + 0.5f);
        DIL_EXPECT(g->frame.x >= plain->frame.x - 0.5f);
    }
}

// icon.color reaches the glyph; with none the label's ink is used.
DIL_TEST(Glyph1121, glyph_takes_the_icon_colour)
{
    Screen<G> s(opts());
    s.frames(3);
    const dil::Text* g = text_under(s.find("#bg").item(), kSave);
    DIL_EXPECT(g != nullptr);
    if (g)
    {
        DIL_EXPECT_COMPARE((int)(g->color.v & 0xff), 255);         // red
        DIL_EXPECT_COMPARE((int)((g->color.v >> 8) & 0xff), 0);   // green
        DIL_EXPECT(shown(g));
    }
}

// A picture and a glyph both given: the picture is drawn, the glyph is not;
// a label with no glyph makes no Text for one.
DIL_TEST(Glyph1121, picture_wins_and_no_glyph_costs_nothing)
{
    Screen<G> s(opts());
    s.frames(3);
    const dil::Text* g = text_under(s.find("#both").item(), kCancel);
    DIL_EXPECT(g == nullptr || !shown(g));
    // The plain row has exactly the Texts it had before: its label and the
    // mnemonic-free measure, no glyph holder.
    int texts = 0;
    std::vector<const dil::Item*> todo{ s.find("#idn").item() };
    while (!todo.empty())
    {
        const dil::Item* it = todo.back();
        todo.pop_back();
        if (dynamic_cast<const dil::Text*>(it))
            ++texts;
        if (const std::vector<dil::Item*>* kids = it->child_list())
            for (const dil::Item* k : *kids)
                todo.push_back(k);
    }
    DIL_EXPECT_COMPARE(texts, 1);
}

// A glyph given after the control was made is drawn from then on.
DIL_TEST(Glyph1121, glyph_given_later_is_drawn)
{
    Screen<G> s(opts());
    s.frames(3);
    DIL_EXPECT(text_under(s.find("#late").item(), kRefresh) == nullptr);
    s.call(&G::fn_giveLate);
    s.frames(3);
    const dil::Text* g = text_under(s.find("#late").item(), kRefresh);
    DIL_EXPECT(g != nullptr);
    if (g)
        DIL_EXPECT(shown(g));
}

// In a menu: the row is drawn with its glyph, and is at least as tall as
// the glyph's box.
DIL_TEST(Glyph1121, menu_item_shows_its_glyph)
{
    Screen<G> s(opts());
    s.frames(2);
    s.call(&G::fn_openMenu);
    s.frames(4);
    const dil::Text* g = text_under(s.find("#mi").item(), kGear);
    DIL_EXPECT(g != nullptr);
    if (g)
    {
        DIL_EXPECT(shown(g));
        DIL_EXPECT_COMPARE(g->frame.w, 16.0f);
    }
}
