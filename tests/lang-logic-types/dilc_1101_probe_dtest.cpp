// The dilc review of 2026-11-01, as the generated code runs it
// (dilc-1101-probe.dil): a derived handler's parameters merged in one pass,
// \u{...} in a template literal, Clipboard.* reaching a computed global and a
// page held hidden (dil::globals_epoch()), and `if / else if` chains picked
// once per recompute.
//
//   .\tests\lang-logic-types\dilc-1101-dtest.ps1
#include "dilc-1101-probe.dil.h"

#include "dil/runtime/dil_screen.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 200.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    return o;
}

std::string g_board;
bool read_board(std::string& out) { out = g_board; return true; }
void write_board(const char* t) { g_board = t; }

// The process is shared with other probes (the bundle): the clipboard goes back
// to having no system behind it, and empty.
struct ClipboardHooks
{
    ClipboardHooks(const char* text)
    {
        g_board = text;
        dil::clipboard::set_hooks(&read_board, &write_board);
    }
    ~ClipboardHooks()
    {
        dil::clipboard::set_hooks(nullptr, nullptr);
        dil::clipboard::set_text("");
    }
    void change(const char* text)
    {
        g_board = text;
        dil::clipboard::poll();   // what a host does when the system clipboard changes
    }
};

// The widths of the leaves under `it`, depth first.
void widths(const dil::Item* it, std::string& out)
{
    if (!it->child_list())
        return;
    for (const dil::Item* k : *it->child_list())
    {
        if (k->child_list() && !k->child_list()->empty())
            widths(k, out);
        else
            out += std::to_string((int)(k->frame.w + 0.5f)) + ",";
    }
}

} // namespace

DIL_TEST(Dilc1101, inherited_handler_params)
{
    std::string swap, capture;
    {
        Screen<ui::D1101Swap> s(opts());
        s.settle();
        s.call_with([&](ui::D1101Swap& p, const dil::Ctx& c) { p.fn_fire(c); });
        s.settle();
        s.call_with([&](ui::D1101Swap& p, const dil::Ctx&) { swap = p.log(); });
    }
    {
        Screen<ui::D1101Capture> s(opts());
        s.settle();
        s.call_with([&](ui::D1101Capture& p, const dil::Ctx& c) { p.fn_fire(c); });
        s.settle();
        s.call_with([&](ui::D1101Capture& p, const dil::Ctx&) { capture = p.log(); });
    }
    DIL_EXPECT_COMPARE(swap, std::string("b1,2;d2,1;"));         // read p_y twice before
    DIL_EXPECT_COMPARE(capture, std::string("b1,2;d1,100,2;"));  // a read the local's 100 before
}

DIL_TEST(Dilc1101, template_unicode_escape)
{
    Screen<ui::D1101Template> s(opts());
    s.settle();
    std::string t;
    s.call_with([&](ui::D1101Template& p, const dil::Ctx&) { t = p.t(); });
    DIL_EXPECT_COMPARE(t, std::string("Z\xF0\x9F\x98\x80" "2"));   // was the text \u{5A}\u{1F600}2
}

DIL_TEST(Dilc1101, clipboard_reaches_global_and_hidden_page)
{
    for (int shown = 0; shown < 2; ++shown)
    {
        ClipboardHooks clip("one");
        Screen<ui::D1101Clip> s(opts());
        s.call_with([&](ui::D1101Clip& h, const dil::Ctx&) { h.set_showPage(shown != 0); });
        s.settle();
        std::string seen, global;
        int changes = 0, size = 0;
        s.call_with([&](ui::D1101Clip& h, const dil::Ctx&) { seen = h.seen(); global = h.global(); });
        DIL_EXPECT_COMPARE(seen, std::string("one"));
        DIL_EXPECT_COMPARE(global, std::string("one"));
        clip.change("three");
        for (int i = 0; i < 3; ++i)
            s.settle();
        s.call_with([&](ui::D1101Clip& h, const dil::Ctx&) {
            seen    = h.seen();
            changes = h.pageChanges();
            global  = h.global();
            size    = h.globalSize();
        });
        DIL_EXPECT_COMPARE(seen, std::string("three"));     // a hidden page stood still
        DIL_EXPECT_COMPARE(changes, 2);                     // ...and its onBoardChanged with it
        DIL_EXPECT_COMPARE(global, std::string("three"));   // a computed global never moved
        DIL_EXPECT_COMPARE(size, 5);
    }
}

DIL_TEST(Dilc1101, if_chains)
{
    Screen<ui::D1101Chain> s(opts());
    const int chain[] = { 10, 11, 12, 12, 12, 13, 14, 14 };
    for (int k = 0; k < 8; ++k)
    {
        s.call_with([&](ui::D1101Chain& p, const dil::Ctx&) { p.set_k(k); });
        s.settle();
        const auto& kids = *s.root().child_list();
        std::string col, row, two, open;
        widths(kids[0], col);
        widths(kids[1], row);
        widths(kids[2], two);
        widths(kids[3], open);
        DIL_EXPECT_COMPARE(col, std::to_string(chain[k]) + ",");
        std::string want;
        for (int i = 0; i < 4; ++i)
            want += std::to_string(i == k ? 1 : i == 0 ? 2 : i < k ? 3 : 4) + ",";
        DIL_EXPECT_COMPARE(row, want);
        DIL_EXPECT_COMPARE(two, std::string(k > 2 ? "7," : "8,"));
        DIL_EXPECT_COMPARE(open, k <= 2 ? std::to_string(20 + k) + "," : std::string());
    }
}

DIL_TEST(Dilc1101, instance_root_own_height)
{
    Screen<ui::D1101OwnSize> s(opts());
    for (int rows = 1; rows <= 3; rows += 2)
    {
        s.call_with([&](ui::D1101OwnSize& p, const dil::Ctx&) { p.set_rows(rows); });
        s.settle();
        double banner = 0, holder = 0, drawn = 0;
        s.call_with([&](ui::D1101OwnSize& p, const dil::Ctx&) {
            banner = p.bannerHeight();
            holder = p.holderHeight();
        });
        drawn = (*s.root().child_list())[0]->frame.h;
        DIL_EXPECT_COMPARE(banner, 10.0 * rows + 24.0);   // was 10 * rows + 12: col's y + height
        DIL_EXPECT_COMPARE(holder, 10.0 * rows + 44.0);
        DIL_EXPECT_COMPARE(drawn, 10.0 * rows + 44.0);
    }
}

DIL_TEST(Dilc1101, arg_placeholders)
{
    Screen<ui::D1101Arg> s(opts());
    s.settle();
    std::string a, b, c, d;
    s.call_with([&](ui::D1101Arg& p, const dil::Ctx&) {
        a = p.a();
        b = p.b();
        c = p.c();
        d = p.d();
    });
    DIL_EXPECT_COMPARE(a, std::string("a %10 %2"));             // was "a a0 %2"
    DIL_EXPECT_COMPARE(b, std::string("x %11"));                // was "%2 x1"
    DIL_EXPECT_COMPARE(c, std::string("1,234,567 1234567"));    // was "%L1 1234567"
    DIL_EXPECT_COMPARE(d, std::string("1,234.5|1234.5"));
}
