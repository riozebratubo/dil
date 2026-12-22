// A ComboBox's open list shows the style's scroll bar while it holds more rows
// than it shows, and keeps it up for as long as it is open; a list that shows
// every row has none (combo-bar-1118-probe.dil). Asked 2026-11-18 from Files'
// settings, whose Accent colour list (11 rows, 5 shown) gave no sign of more.
// Run in every style:
//
//   .\tests\controls-core\combo-bar-1118-dtest.ps1
//   .\tests\controls-core\combo-bar-1118-dtest.ps1 -Style fluent
#include "combo-bar-1118-probe.dil.h"

#include "dil/runtime/dil_flick.h"
#include "dil/runtime/dil_popup.h"
#include "dil/runtime/dil_reflect.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
using P = ui::ComboBar1118;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 500.0f;   // material2 has no row cap: the screen cuts its 12 rows
    o.scale  = 1.0f;
    return o;
}

template <class F>
void run(Screen<P>& s, F fn)
{
    s.call_with([&](P& p, const dil::Ctx& c) { (p.*fn)(c); });
    s.frames(4);
}

// Every vertical bar in the tree, the lists' overlays included (the selector
// engine skips what is not visible, and a closed list is not).
void collect_bars(dil::Item* it, std::vector<dil::ScrollBar*>& out)
{
    if (!it)
        return;
    if (auto* fl = dynamic_cast<dil::Flickable*>(it))
        if (auto* b = dynamic_cast<dil::ScrollBar*>(fl->bar(true)))
            out.push_back(b);
    if (const std::vector<dil::Item*>* kids = it->child_list())
        for (dil::Item* k : *kids)
            collect_bars(k, out);
}

// An open list is an overlay, outside the item tree: it is reached through
// the box's Popup, kept by the control's own address (dil::popup_for(&self)).
std::vector<dil::ScrollBar*> bars(Screen<P>& s)
{
    std::vector<dil::ScrollBar*> out;
    for (auto& f : s.find_all("ComboBox")) {
        dil::Component* comp = dil::component_of(f.item());
        if (!comp)
            continue;
        dil::Popup& p = dil::popup_for(dynamic_cast<void*>(comp));
        collect_bars(p.content, out);
    }
    return out;
}

// The open list's bar: the one over something to scroll (a closed list has
// no rows, so its bar has nothing).
dil::ScrollBar* open_bar(Screen<P>& s)
{
    for (dil::ScrollBar* b : bars(s))
        if (b->size() < 0.999f)
            return b;
    return nullptr;
}

int bars_with_rows(Screen<P>& s) { return (int)bars(s).size(); }

} // namespace

DIL_TEST(ComboBar1118, a_long_list_shows_its_bar_and_keeps_it)
{
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_openLong);
    DIL_EXPECT2(bars_with_rows(s) >= 1, "the open list has a bar attached");
    DIL_EXPECT_COMPARE(s->longOpen(), true);
    dil::ScrollBar* b = open_bar(s);
    DIL_EXPECT2(b != nullptr, "the open list has more rows than it shows");
    if (!b)
        return;
    DIL_EXPECT2(b->shown() > 0.99f, "shown as it opens: " + std::to_string(b->shown()));
    // Past every style's pause and fade (Material's is 2.45 s), frames all along.
    for (int i = 0; i < 60 * 5; ++i)
        s.frame();
    DIL_EXPECT2(b->shown() > 0.99f, "still shown 5 s later: " + std::to_string(b->shown()));
}

DIL_TEST(ComboBar1118, a_list_that_shows_every_row_has_none)
{
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_openShort);
    DIL_EXPECT_COMPARE(s->shortOpen(), true);
    DIL_EXPECT2(open_bar(s) == nullptr, "nothing to scroll");
    for (dil::ScrollBar* b : bars(s))
        DIL_EXPECT2(b->shown() <= 0.0f, "no bar drawn: " + std::to_string(b->shown()));
}

DIL_TEST(ComboBar1118, reopened_it_shows_again)
{
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_openLong);
    run(s, &P::fn_closeLong);
    DIL_EXPECT_COMPARE(s->longOpen(), false);
    for (int i = 0; i < 60 * 3; ++i)
        s.frame();
    run(s, &P::fn_openLong);
    dil::ScrollBar* b = open_bar(s);
    DIL_EXPECT2(b != nullptr && b->shown() > 0.99f, "shown again as it reopens");
}
