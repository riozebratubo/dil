// The accessibility tree reaches what dil::overlay draws --
// overlay_a11y.dil driven headless through dil::test::Screen<T>, the tree read
// with dil::a11y::tree() / rebuild() as every backend reads it.
//
//   .\tests\controls-a11y\overlay-a11y-test.ps1

#include "overlay_a11y.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_a11y.h"
#include "dil/runtime/dil_log.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;
namespace a11y = dil::a11y;

namespace {

std::vector<std::string> names(const std::vector<a11y::Node>& nodes)
{
    std::vector<std::string> out;
    for (const a11y::Node& n : nodes)
        out.push_back(n.name);
    return out;
}

std::string joined(const std::vector<a11y::Node>& nodes)
{
    std::string s;
    for (const a11y::Node& n : nodes)
        s += (s.empty() ? "" : "|") + n.name;
    return s;
}

int index_of(const std::vector<a11y::Node>& nodes, const std::string& name)
{
    for (size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].name == name)
            return (int)i;
    return -1;
}

} // namespace

DIL_TEST(OverlayA11y, an_open_menu_is_read_after_the_page_and_gone_when_closed)
{
    Screen<ui::OverlayA11y> s;
    s.frames(2);
    const std::string page = joined(a11y::tree(s.root()));
    COMPARE(page, std::string("File|Elsewhere"));

    s.call(&ui::OverlayA11y::fn_openMenu);
    s.frames(3);
    const std::vector<a11y::Node> open = a11y::tree(s.root());
    COMPARE(joined(open), std::string("File|Elsewhere|Copy|Paste|Wrap"));
    // Each item a root of its own after the page, a button; the checkable one a check box.
    const int copy = index_of(open, "Copy");
    COMPARE(open[(size_t)copy].parent, -1);
    VERIFY(open[(size_t)copy].clickable);
    const int wrap = index_of(open, "Wrap");
    VERIFY(open[(size_t)wrap].checkable && open[(size_t)wrap].checked);
    // Its bounds are where the menu is drawn: below the button that opened it.
    const dil::Rect b = open[(size_t)copy].bounds;
    VERIFY(b.y >= open[(size_t)index_of(open, "File")].bounds.y);
    VERIFY2(b.w > 0 && b.h > 0, std::to_string(b.x) + "," + std::to_string(b.y) + " " + std::to_string(b.w) + "x" +
                                    std::to_string(b.h));

    s.call(&ui::OverlayA11y::fn_closeMenu);
    s.frames(3);
    COMPARE(joined(a11y::tree(s.root())), page);
}

DIL_TEST(OverlayA11y, a_modal_popup_hides_the_page_and_a_non_modal_one_does_not)
{
    Screen<ui::OverlayA11y> s;
    s.frames(2);

    s.call(&ui::OverlayA11y::fn_openHint);
    s.frames(3);
    COMPARE(joined(a11y::tree(s.root())), std::string("File|Elsewhere|A hint"));

    // Modal over the non-modal: only the dialog can be reached.
    s.call(&ui::OverlayA11y::fn_openDialog);
    s.frames(3);
    COMPARE(joined(a11y::tree(s.root())), std::string("Sure?|OK"));

    s.call(&ui::OverlayA11y::fn_closeDialog);
    s.frames(3);
    COMPARE(joined(a11y::tree(s.root())), std::string("File|Elsewhere|A hint"));
    s.call(&ui::OverlayA11y::fn_closeHint);
    s.frames(3);
    COMPARE(joined(a11y::tree(s.root())), std::string("File|Elsewhere"));
}

DIL_TEST(OverlayA11y, focus_moves_into_a_pane_and_back_to_its_opener)
{
    Screen<ui::OverlayA11y> s;
    s.frames(2);
    std::vector<a11y::Node> nodes;
    a11y::Change ch;
    a11y::rebuild(s.root(), nodes, ch);
    VERIFY(!ch.opened && !ch.closed);

    s.call(&ui::OverlayA11y::fn_openMenu);
    s.frames(3);
    VERIFY(a11y::rebuild(s.root(), nodes, ch));
    VERIFY(ch.opened);
    VERIFY(!ch.closed);
    COMPARE(ch.focus, index_of(nodes, "Copy"));
    COMPARE(ch.pane, std::string("Copy"));

    // Nothing changed: nothing to announce.
    a11y::rebuild(s.root(), nodes, ch);
    VERIFY(!ch.opened && !ch.closed && ch.focus == -1);

    s.call(&ui::OverlayA11y::fn_closeMenu);
    s.frames(3);
    VERIFY(a11y::rebuild(s.root(), nodes, ch));
    VERIFY2(ch.closed, joined(nodes));
    COMPARE(ch.focus, index_of(nodes, "File"));   // the button the menu belongs to

    // A dialog over a hint, closed: back to the hint's opener, the page.
    s.call(&ui::OverlayA11y::fn_openHint);
    s.frames(3);
    a11y::rebuild(s.root(), nodes, ch);
    VERIFY(ch.opened);
    COMPARE(ch.focus, index_of(nodes, "A hint"));
    s.call(&ui::OverlayA11y::fn_openDialog);
    s.frames(3);
    a11y::rebuild(s.root(), nodes, ch);
    VERIFY(ch.opened);
    COMPARE(ch.focus, index_of(nodes, "Sure?"));
    s.call(&ui::OverlayA11y::fn_closeDialog);
    s.frames(3);
    a11y::rebuild(s.root(), nodes, ch);
    VERIFY(ch.closed);
    s.call(&ui::OverlayA11y::fn_closeHint);
    s.frames(3);
}

// Review 2026-11-02h: the same nodes, moved, are a change -- Android keeps the
// bounds it was last handed, so "unchanged" left TalkBack's focus box and
// explore-by-touch on the old rectangles after a scroll or a slide.
DIL_TEST(OverlayA11y, nodes_that_only_moved_are_pushed_again)
{
    Screen<ui::OverlayA11y> s;
    s.frames(2);
    std::vector<a11y::Node> nodes;
    a11y::Change ch;
    a11y::rebuild(s.root(), nodes, ch);
    const int file = index_of(nodes, "File");
    VERIFY(file >= 0);
    const float y0 = nodes[(size_t)file].bounds.y;
    VERIFY(!a11y::rebuild(s.root(), nodes, ch));   // still: nothing to push
    VERIFY(!ch.moved);

    s.call(&ui::OverlayA11y::fn_movePage);
    s.frames(2);
    VERIFY2(a11y::rebuild(s.root(), nodes, ch), joined(nodes));
    VERIFY(ch.moved);
    VERIFY(!ch.opened && !ch.closed);
    VERIFY2(nodes[(size_t)index_of(nodes, "File")].bounds.y > y0 + 30.0f,
            std::to_string(nodes[(size_t)index_of(nodes, "File")].bounds.y));
    VERIFY(!a11y::rebuild(s.root(), nodes, ch));   // and still again
}

DIL_TEST(OverlayA11y, probe_frames)
{
    Screen<ui::OverlayA11y> s;
    s.frames(2);
    s.call(&ui::OverlayA11y::fn_openMenu);
    for (int f = 0; f < 20; ++f)
    {
        s.frames(1);
        const std::vector<a11y::Node> t = a11y::tree(s.root());
        std::string line = "open f" + std::to_string(f) + ": ";
        for (const a11y::Node& n : t)
            line += n.name + "(" + std::to_string((int)n.bounds.w) + "x" + std::to_string((int)n.bounds.h) +
                    (n.layer ? ",L" : "") + ") ";
        dil::log_info("probe", "%s", line.c_str());
    }
    s.call(&ui::OverlayA11y::fn_closeMenu);
    s.call(&ui::OverlayA11y::fn_openHint);
    s.frames(3);
    {
        const std::vector<a11y::Node> t = a11y::tree(s.root());
        std::string line = "hint: ";
        for (const a11y::Node& n : t)
            line += n.name + "(" + std::to_string((int)n.bounds.x) + "," + std::to_string((int)n.bounds.y) + " " +
                    std::to_string((int)n.bounds.w) + "x" + std::to_string((int)n.bounds.h) + ") ";
        dil::log_info("probe", "%s", line.c_str());
    }
    s.call(&ui::OverlayA11y::fn_closeHint);
    for (int f = 0; f < 2; ++f)
    {
        s.frames(1);
        const std::vector<a11y::Node> t = a11y::tree(s.root());
        std::string line = "close f" + std::to_string(f) + ": ";
        for (const a11y::Node& n : t)
            line += n.name + (n.layer ? "(L) " : " ");
        dil::log_info("probe", "%s", line.c_str());
    }
}

int main(int argc, char** argv) { return dil::test::run(argc, argv); }

// Review 2026-11-13g: bounds are the part that shows, so the tap a host makes
// in their middle lands on the control they belong to.
DIL_TEST(OverlayA11y, a_node_half_scrolled_out_is_where_it_shows)
{
    dil::test::ScreenOptions o;
    o.width  = 200.0f;
    o.height = 300.0f;
    o.scale  = 1.0f;
    Screen<ui::ClippedA11y> s(o);
    s.frames(3);
    const auto activate = [&](const char* name) {
        const std::vector<a11y::Node> nodes = a11y::tree(s.root());
        const int                     i     = index_of(nodes, name);
        DIL_EXPECT2(i >= 0, std::string("there is a node called ") + name);
        if (i < 0)
            return dil::Rect{};
        const dil::Rect b = nodes[(size_t)i].bounds;
        s.tap(b.x + b.w * 0.5f, b.y + b.h * 0.5f);   // as the hosts activate one
        s.frames(3);
        return b;
    };

    // 40 px up: 20 px of "Row" show under the bar.
    s.call_with([](ui::ClippedA11y& p, const dil::Ctx& c) { p.fn_scrollTo(c, 40.0f); });
    s.frames(90);
    const dil::Rect row = activate("Row");
    DIL_EXPECT2(row.y >= 49.5f && row.y + row.h <= 250.5f && row.h > 5.0f, "the row's bounds are inside the list");
    COMPARE(s->said(), std::string("row "));

    // 10 px up: 20 px of "Low" show over the foot.
    s.call_with([](ui::ClippedA11y& p, const dil::Ctx& c) { p.fn_scrollTo(c, 10.0f); });
    s.frames(90);
    const dil::Rect low = activate("Low");
    DIL_EXPECT2(low.y >= 49.5f && low.y + low.h <= 250.5f && low.h > 5.0f, "the low one's bounds are inside the list");
    COMPARE(s->said(), std::string("row low "));
}

DIL_TEST(OverlayA11y, a_node_in_a_scaled_or_turned_holder_is_where_it_is_drawn)
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 300.0f;
    o.scale  = 1.0f;
    Screen<ui::ScaledA11y> s(o);
    s.frames(3);
    for (const char* name : { "Big", "Turned" })
    {
        const std::vector<a11y::Node> nodes = a11y::tree(s.root());
        const int                     i     = index_of(nodes, name);
        DIL_EXPECT2(i >= 0, std::string("there is a node called ") + name);
        if (i < 0)
            continue;
        const dil::Rect b = nodes[(size_t)i].bounds;
        s.tap(b.x + b.w * 0.5f, b.y + b.h * 0.5f);
        s.frames(3);
    }
    COMPARE(s->said(), std::string("big turned "));
    // Twice the size, from the holder's corner.
    const std::vector<a11y::Node> nodes = a11y::tree(s.root());
    const int                     big   = index_of(nodes, "Big");
    if (big >= 0)
    {
        const dil::Rect b = nodes[(size_t)big].bounds;
        DIL_EXPECT2(b.x == 40.0f && b.y == 40.0f && b.w == 120.0f && b.h >= 60.0f, "the scaled button's bounds are the scaled button");
    }
}

// Controls audit 2027-01-01g.
static int named(const std::vector<a11y::Node>& nodes, const std::string& name)
{
    int n = 0;
    for (const a11y::Node& k : nodes)
        n += k.name == name ? 1 : 0;
    return n;
}

DIL_TEST(OverlayA11y, a_shut_drawer_is_not_read_and_a_swipe_row_is_read_once)
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;
    Screen<ui::AuditA11y> s(o);
    s.set_size(400.0f, 700.0f);
    s.frames(5);
    const std::vector<a11y::Node> shut = a11y::tree(s.root());
    COMPARE(named(shut, "Inbox"), 0);
    COMPARE(named(shut, "Swipe"), 1);
    s.call(&ui::AuditA11y::fn_openDrawer);
    s.advance(900);
    s.frames(5);
    COMPARE(named(a11y::tree(s.root()), "Inbox"), 1);
}

DIL_TEST(OverlayA11y, a_date_dialog_is_named_and_says_nothing_twice)
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;
    Screen<ui::AuditA11y> s(o);
    s.set_size(400.0f, 700.0f);
    s.frames(5);
    s.call(&ui::AuditA11y::fn_openDate);
    s.advance(900);
    s.frames(5);
    const std::vector<a11y::Node> open = a11y::tree(s.root());
    const int                     dlg  = index_of(open, "Select date");
    DIL_EXPECT2(dlg >= 0 && open[(size_t)(dlg < 0 ? 0 : dlg)].role == dil::AccessibleRole::Dialog, "the dialog is named by its title");
    COMPARE(named(open, "Select date"), 1);
    // A day is its date in full, once: its number is not a node of its own.
    COMPARE(named(open, "21"), 0);
    // The page under a modal dialog is not there.
    COMPARE(named(open, "Swipe"), 0);
}
