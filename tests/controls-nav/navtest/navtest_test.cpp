// The suite: routes declared in routes.nav, served by a
// Navigator, over a windowless dil::test::Screen.
//
//   N1  a held page opened, its arguments written, popped back to, Back with
//       the page asked first, `current` and `depth` in bindings
//   N2  pages created on demand, destroyed once popped, the pool keeping one
//   N3  two stacks, placeOf, Back by recency over the shown ones, a page the
//       app moves staying one entry
//   N4  Nav.open(url) and <route>Url() against the LINKS prefixes
//   N5  the back stack persisted and replayed

#include "shell.dil.h"
#include "persist_shell.dil.h"
#include "split_shell.dil.h"
#include "window_shell.dil.h"
#include "pages.dil.h"
#include "routes.nav.h"

#include "dil/runtime/dil_navigator.h"
#include "dil/runtime/dil_settings.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

// A route called from a handler: inside a frame, so it is served at once.
template <class S, class F>
void in_handler(S& s, F f)
{
    s.call_with([&](auto&, const dil::Ctx&) { f(); });
}

template <class S>
void settle(S& s)
{
    s.advance(700);   // past any slide
}

} // namespace

//-----------------------------------------------------------------------------
// N1: routes, one stack, held pages
//-----------------------------------------------------------------------------

DIL_TEST(Nav, starts_with_nothing_routed)
{
    Screen<ui::Shell> s;
    s.frames(3);
    VERIFY(s->topIsHome());
    COMPARE(ui::Nav::depth(), 0);
    VERIFY(ui::Nav::current() == ui::NavRoute::none);
    VERIFY(!s->canGoBack());
}

DIL_TEST(Nav, opens_a_held_page_with_its_argument)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_book(42); });
    settle(s);
    VERIFY(s->topIsBook());
    COMPARE(s->bookShown(), 42);
    COMPARE(s->stackDepth(), 2);
    COMPARE(ui::Nav::depth(), 1);
    VERIFY(ui::Nav::current() == ui::NavRoute::book);
    VERIFY(s->onBook());          // a binding on Nav.current
    COMPARE(s->navDepth(), 1);    // ...and on Nav.depth
    VERIFY(s->canGoBack());
    VERIFY(s.find("text:'book 42'").visible());
}

DIL_TEST(Nav, the_dil_function_calls_compile_to_the_same)
{
    Screen<ui::Shell> s;
    s.call_with([](ui::Shell& x, const dil::Ctx& c) { x.fn_openBook(c, 5); });
    settle(s);
    VERIFY(s->topIsBook());
    COMPARE(s->bookShown(), 5);
}

DIL_TEST(Nav, reopening_a_held_page_pops_back_to_it)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_settings(); });
    settle(s);
    in_handler(s, [] { ui::Nav::fn_book(1); });
    settle(s);
    COMPARE(s->stackDepth(), 3);
    COMPARE(ui::Nav::depth(), 2);
    in_handler(s, [] { ui::Nav::fn_settings(); });
    settle(s);
    VERIFY(s->topIsSettings());
    COMPARE(s->stackDepth(), 2);
    COMPARE(ui::Nav::depth(), 1);   // the book page left the stack, so its entry went
    VERIFY(ui::Nav::current() == ui::NavRoute::settings);
}

DIL_TEST(Nav, reopening_rewrites_the_arguments)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_book(1); });
    settle(s);
    in_handler(s, [] { ui::Nav::fn_book(2); });
    settle(s);
    COMPARE(s->stackDepth(), 2);   // not pushed twice
    COMPARE(s->bookShown(), 2);
    COMPARE(ui::Nav::depth(), 1);
}

// `reload` (routes.nav's chapter): opened while it is up, the held page goes
// at once and slides in again, with what was over it gone too.
DIL_TEST(Nav, a_reload_route_slides_its_page_in_again)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_chapter(1); });
    settle(s);
    COMPARE(s->stackDepth(), 2);
    in_handler(s, [] { ui::Nav::fn_chapter(2); });
    s.advance(40);
    VERIFY(s->stackSlide() < 1.0);   // sliding in, not popped back to
    settle(s);
    COMPARE(s->stackSlide(), 1.0);
    COMPARE(s->stackDepth(), 2);     // still pushed once
    VERIFY(s->topIsChapter());
    COMPARE(s->chapterShown(), 2);
    COMPARE(s->chapterRouted(), 2);
    COMPARE(ui::Nav::depth(), 1);
    VERIFY(ui::Nav::current() == ui::NavRoute::chapter);
}

DIL_TEST(Nav, a_reload_route_under_another_page_takes_it_off_too)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_chapter(1); });
    settle(s);
    in_handler(s, [] { ui::Nav::fn_book(5); });
    settle(s);
    COMPARE(s->stackDepth(), 3);
    in_handler(s, [] { ui::Nav::fn_chapter(3); });
    s.advance(40);
    VERIFY(s->stackSlide() < 1.0);
    settle(s);
    COMPARE(s->stackDepth(), 2);
    VERIFY(s->topIsChapter());
    COMPARE(ui::Nav::depth(), 1);   // the book went with it
}

// dilc review 2026-10-19 RN-16 (user decision): a reload is pop -> setters +
// routed() -> push, and the page beneath is not told it came up and went down
// again inside the one call.
DIL_TEST(Nav, a_reload_pops_then_routes_then_pushes_quietly)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_settings(); });
    settle(s);
    in_handler(s, [] { ui::Nav::fn_chapter(1); });
    settle(s);
    COMPARE(s->chapterRemovalsAtRouted(), 0);
    const int seen = s->settingsActivations();
    in_handler(s, [] { ui::Nav::fn_chapter(2); });
    settle(s);
    COMPARE(s->chapterRemovals(), 1);
    COMPARE(s->chapterRemovalsAtRouted(), 1);   // routed() after it came off
    COMPARE(s->chapterShown(), 2);
    COMPARE(s->settingsActivations(), seen);    // no spurious Activated beneath
    VERIFY(s->topIsChapter());
    COMPARE(s->stackDepth(), 3);
    // ...and when it leaves for real, the page beneath is told as always.
    VERIFY(s.back());
    settle(s);
    VERIFY(s->topIsSettings());
    COMPARE(s->settingsActivations(), seen + 1);
}

DIL_TEST(Nav, without_reload_reopening_does_not_slide)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_book(1); });
    settle(s);
    in_handler(s, [] { ui::Nav::fn_book(2); });
    s.advance(40);
    COMPARE(s->stackSlide(), 1.0);
    COMPARE(s->bookShown(), 2);
}

DIL_TEST(Nav, routed_is_called_every_time)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_book(4); });
    settle(s);
    COMPARE(s->bookRouted(), 1);
    COMPARE(s->bookRoutedWith(), 4);   // after the argument was written
    in_handler(s, [] { ui::Nav::fn_book(4); });   // the same, while it is on top
    settle(s);
    COMPARE(s->bookRouted(), 2);
    COMPARE(s->stackDepth(), 2);
}

DIL_TEST(Nav, the_page_sees_activation)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_settings(); });
    settle(s);
    COMPARE(s->settingsActivations(), 1);
}

DIL_TEST(Nav, back_pops_the_routed_page)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_book(3); });
    settle(s);
    VERIFY(s.back());
    settle(s);
    VERIFY(s->topIsHome());
    COMPARE(ui::Nav::depth(), 0);
    VERIFY(ui::Nav::current() == ui::NavRoute::none);
    VERIFY(!s->onBook());
}

DIL_TEST(Nav, back_asks_the_page_first)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_book(3); });
    settle(s);
    s.call_with([](ui::Shell& x, const dil::Ctx& c) { x.fn_keepBack(c, true); });
    VERIFY(s.back());
    settle(s);
    VERIFY(s->topIsBook());                 // the page kept the key
    COMPARE(s->bookBackAsked(), 1);
    s.call_with([](ui::Shell& x, const dil::Ctx& c) { x.fn_keepBack(c, false); });
    VERIFY(s.back());
    settle(s);
    VERIFY(s->topIsHome());
    COMPARE(s->bookBackAsked(), 2);         // asked once more, then popped
}

DIL_TEST(Nav, nav_back_from_a_handler)
{
    Screen<ui::Shell> s;
    bool none = true;
    in_handler(s, [&] { none = ui::Nav::fn_back(); });
    VERIFY(!none);                          // nothing routed: false
    in_handler(s, [] { ui::Nav::fn_settings(); });
    settle(s);
    bool did = false;
    in_handler(s, [&] { did = ui::Nav::fn_back(); });
    settle(s);
    VERIFY(did);
    VERIFY(s->topIsHome());
}

DIL_TEST(Nav, the_apps_own_pop_is_followed)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_book(9); });
    settle(s);
    s.call_with([](ui::Shell& x, const dil::Ctx& c) { x.fn_popStack(c); });
    settle(s);
    VERIFY(s->topIsHome());
    COMPARE(ui::Nav::depth(), 0);
    VERIFY(!s->onBook());
}

DIL_TEST(Nav, a_route_called_from_cpp_between_frames)
{
    Screen<ui::Shell> s;
    ui::Nav::fn_book(11);   // not in a frame: held for the next one
    COMPARE(ui::Nav::depth(), 0);
    settle(s);
    VERIFY(s->topIsBook());
    COMPARE(s->bookShown(), 11);
}

DIL_TEST(Nav, a_route_before_the_screen_exists)
{
    // The link that started the app: asked for before anything is built.
    ui::Nav::fn_article("early", "k");
    Screen<ui::Shell> s;
    settle(s);
    VERIFY(s->onArticle());
    VERIFY(s.find("text:'k/early'").visible());
    COMPARE(s->stackDepth(), 2);
}

//-----------------------------------------------------------------------------
// N2: created pages
//-----------------------------------------------------------------------------

DIL_TEST(Nav, creates_a_page_nobody_wrote)
{
    Screen<ui::Shell> s;
    const size_t made = dil::pool_of<ui::ArticlePage>().made();
    in_handler(s, [] { ui::Nav::fn_article("hello", "news"); });
    settle(s);
    COMPARE(dil::pool_of<ui::ArticlePage>().made(), made + 1);
    VERIFY(s->onArticle());
    COMPARE(s->stackDepth(), 2);
    VERIFY(s.find("text:'news/hello'").visible());
}

DIL_TEST(Nav, a_popped_page_is_destroyed_and_its_memory_kept)
{
    Screen<ui::Shell> s;
    dil::Pool<ui::ArticlePage>& pool = dil::pool_of<ui::ArticlePage>();
    in_handler(s, [] { ui::Nav::fn_article("a", "k"); });
    settle(s);
    const size_t dropped = pool.dropped();
    VERIFY(s.back());
    settle(s);
    s.frames(3);
    COMPARE(pool.dropped(), dropped + 1);
    COMPARE(ui::Nav::depth(), 0);
    COMPARE(pool.spare(), (size_t)1);
    // Open, back, open again: nothing more from the heap.
    const size_t allocated = pool.allocated();
    in_handler(s, [] { ui::Nav::fn_article("b", "k"); });
    settle(s);
    COMPARE(pool.allocated(), allocated);
    VERIFY(s.find("text:'k/b'").visible());
}

DIL_TEST(Nav, a_chain_of_one_type)
{
    Screen<ui::Shell> s;
    dil::Pool<ui::ArticlePage>& pool = dil::pool_of<ui::ArticlePage>();
    in_handler(s, [] { ui::Nav::fn_article("1", "x"); });
    settle(s);
    in_handler(s, [] { ui::Nav::fn_article("2", "x"); });
    settle(s);
    in_handler(s, [] { ui::Nav::fn_article("3", "x"); });
    settle(s);
    COMPARE(s->stackDepth(), 4);
    COMPARE(ui::Nav::depth(), 3);
    VERIFY(s.find("text:'x/3'").visible());
    s.back();
    settle(s);
    VERIFY(s.find("text:'x/2'").visible());
    s.back();
    settle(s);
    s.back();
    settle(s);
    s.frames(3);
    VERIFY(s->topIsHome());
    COMPARE(ui::Nav::depth(), 0);
    VERIFY(pool.spare() <= (size_t)1);
}

DIL_TEST(Nav, push_makes_a_fresh_page_over_the_held_one)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_book(1); });
    settle(s);
    const size_t made = dil::pool_of<ui::BookPage>().made();
    s.call_with([](ui::Shell& x, const dil::Ctx& c) { x.fn_openFreshBook(c, 2); });
    settle(s);
    COMPARE(dil::pool_of<ui::BookPage>().made(), made + 1);
    COMPARE(s->stackDepth(), 3);
    COMPARE(ui::Nav::depth(), 2);
    COMPARE(s->bookShown(), 1);              // the held one keeps its own
    VERIFY(s.find("text:'book 2'").visible());
    s.back();
    settle(s);
    VERIFY(s->topIsBook());
}

DIL_TEST(Nav, lists_and_every_scalar_type)
{
    Screen<ui::Shell> s;
    s.call_with([](ui::Shell& x, const dil::Ctx& c) { x.fn_openLogs(c); });
    settle(s);
    VERIFY(s.find("text:'3 logs'").visible());
    VERIFY(ui::Nav::current() == ui::NavRoute::logs);
}

//-----------------------------------------------------------------------------
// N3: several stacks
//-----------------------------------------------------------------------------

DIL_TEST(NavSplit, place_of_chooses_the_stack)
{
    Screen<ui::SplitShell> s(dil::test::ScreenOptions{ 800, 600 });
    in_handler(s, [] { ui::Nav::fn_book(1); });
    settle(s);
    VERIFY(s->bookRight());
    COMPARE(s->leftDepth(), 1);
    in_handler(s, [] { ui::Nav::fn_settings(); });
    settle(s);
    VERIFY(s->settingsLeft());
    COMPARE(ui::Nav::depth(), 2);
    VERIFY(s->onSettings());   // the newest shown entry
}

// SplitShell's Navigator says `reload: true`: the book (no keyword) slides in
// again; settings, `keep` in routes.nav, is popped back to as before.
DIL_TEST(NavSplit, the_navigators_reload_and_a_routes_keep)
{
    Screen<ui::SplitShell> s(dil::test::ScreenOptions{ 800, 600 });
    in_handler(s, [] { ui::Nav::fn_book(1); });
    settle(s);
    in_handler(s, [] { ui::Nav::fn_book(2); });
    s.advance(40);
    VERIFY(s->rightSlide() < 1.0);
    settle(s);
    COMPARE(s->rightDepth(), 2);
    VERIFY(s->bookRight());
    in_handler(s, [] { ui::Nav::fn_settings(); });
    settle(s);
    in_handler(s, [] { ui::Nav::fn_settings(); });
    s.advance(40);
    COMPARE(s->leftSlide(), 1.0);
    COMPARE(s->leftDepth(), 2);
    COMPARE(ui::Nav::depth(), 2);
}

DIL_TEST(NavSplit, back_pops_the_newest_shown_stack)
{
    Screen<ui::SplitShell> s(dil::test::ScreenOptions{ 800, 600 });
    in_handler(s, [] { ui::Nav::fn_book(1); });
    settle(s);
    in_handler(s, [] { ui::Nav::fn_settings(); });
    settle(s);
    VERIFY(s.back());
    settle(s);
    COMPARE(s->leftDepth(), 1);    // settings went first: it was newer
    COMPARE(s->rightDepth(), 2);
    VERIFY(s->onBook());
    VERIFY(s.back());
    settle(s);
    COMPARE(s->rightDepth(), 1);
    COMPARE(ui::Nav::depth(), 0);
}

DIL_TEST(NavSplit, a_hidden_stack_is_skipped)
{
    Screen<ui::SplitShell> s(dil::test::ScreenOptions{ 800, 600 });
    in_handler(s, [] { ui::Nav::fn_settings(); });
    settle(s);
    in_handler(s, [] { ui::Nav::fn_book(1); });
    settle(s);
    s.call_with([](ui::SplitShell& x, const dil::Ctx& c) { x.fn_hideRight(c); });
    s.frames(2);
    VERIFY(s.back());
    settle(s);
    COMPARE(s->leftDepth(), 1);    // the book is newer, but its stack is hidden
    COMPARE(s->rightDepth(), 2);
}

DIL_TEST(NavSplit, a_page_the_app_moves_stays_one_entry)
{
    Screen<ui::SplitShell> s(dil::test::ScreenOptions{ 800, 600 });
    in_handler(s, [] { ui::Nav::fn_book(4); });
    settle(s);
    s.call_with([](ui::SplitShell& x, const dil::Ctx& c) { x.fn_moveBookLeft(c); });
    settle(s);
    VERIFY(s->bookLeft());
    COMPARE(s->rightDepth(), 1);
    COMPARE(ui::Nav::depth(), 1);
    VERIFY(s.back());
    settle(s);
    COMPARE(s->leftDepth(), 1);
    COMPARE(ui::Nav::depth(), 0);
}

// A frame longer than the slide (a big window drawn in software) steps it from
// 0 to 1 at once: `slide` ends the frame as it began it, and the pages were
// never placed -- a pushed page stayed hidden, a popped one stayed up
// (PopRoaster's profile editor, 2026-12-27).
DIL_TEST(NavSplit, a_slide_shorter_than_a_frame_still_places_the_pages)
{
    dil::test::ScreenOptions o{ 800, 600 };
    o.dt = 0.5f;
    Screen<ui::SplitShell> s(o);
    s.frames(3);
    in_handler(s, [] { ui::Nav::fn_book(7); });
    s.frames(3);
    COMPARE(s->rightDepth(), 2);
    VERIFY(s.find("#bookPage").item()->visible);
    VERIFY(s.back());
    s.frames(3);
    COMPARE(s->rightDepth(), 1);
    VERIFY(!s.find("#bookPage").item()->visible);
}

//-----------------------------------------------------------------------------
// N4: links
//-----------------------------------------------------------------------------

DIL_TEST(NavLinks, open_matches_every_prefix)
{
    Screen<ui::Shell> s;
    bool ok = false;
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://book/9"); });
    settle(s);
    VERIFY(ok);
    COMPARE(s->bookShown(), 9);
    in_handler(s, [&] { ok = ui::Nav::fn_open("https://EXAMPLE.com/app/article/news/hello%20world?utm=x#top"); });
    settle(s);
    VERIFY(ok);
    VERIFY(s.find("text:'news/hello world'").visible());
    in_handler(s, [&] { ok = ui::Nav::fn_open("book/10"); });   // a bare path
    settle(s);
    VERIFY(ok);
    COMPARE(s->bookShown(), 10);
}

DIL_TEST(NavLinks, open_refuses)
{
    Screen<ui::Shell> s;
    bool ok = true;
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://book/x"); });
    VERIFY(!ok);                                    // not an int
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://book/1/2"); });
    VERIFY(!ok);                                    // a hole too many
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://books/1"); });
    VERIFY(!ok);                                    // a literal mismatch
    in_handler(s, [&] { ok = ui::Nav::fn_open("other://book/1"); });
    VERIFY(!ok);                                    // not the app's scheme
    in_handler(s, [&] { ok = ui::Nav::fn_open("https://example.com/application/book/1"); });
    VERIFY(!ok);                                    // a prefix is whole segments
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://book/99999999999"); });
    VERIFY(!ok);                                    // does not fit an int
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://article/k/bad%2"); });
    VERIFY(!ok);                                    // a broken escape
    settle(s);
    COMPARE(ui::Nav::depth(), 0);
}

// dilc review 2026-10-19 RN-20: a bare link is no segments, not one empty one.
DIL_TEST(NavLinks, an_empty_link_opens_no_one_hole_route)
{
    Screen<ui::Shell> s;
    bool ok = true;
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://"); });
    VERIFY(!ok);
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp:"); });
    VERIFY(!ok);
    settle(s);
    COMPARE(ui::Nav::depth(), 0);
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://zz"); });
    settle(s);
    VERIFY(ok);
    VERIFY(ui::Nav::current() == ui::NavRoute::anything);
}

DIL_TEST(NavLinks, every_type_parses)
{
    Screen<ui::Shell> s;
    bool ok = false;
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://tint/ff8000/true/0.5"); });
    VERIFY(ok);
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://tint/ff800080/1/2"); });
    VERIFY(ok);
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://tint/ff800/1/2"); });
    VERIFY(!ok);                                    // five hex digits
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://tint/ff8000/yes/2"); });
    VERIFY(!ok);                                    // not a bool
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://tint/ff8000/0/2x"); });
    VERIFY(!ok);                                    // not a number
}

DIL_TEST(NavLinks, url_builds_the_first_form)
{
    COMPARE(ui::Nav::fn_bookUrl(42), std::string("myapp://book/42"));
    COMPARE(ui::Nav::fn_articleUrl("a b/c", "news"), std::string("myapp://article/news/a%20b%2Fc"));
    COMPARE(ui::Nav::fn_tintUrl(dil::Color::rgba(255, 128, 0, 255), true, 0.5f),
            std::string("myapp://tint/ff8000ff/true/0.5"));
    Screen<ui::Shell> s;
    bool ok = false;
    const std::string link = ui::Nav::fn_articleUrl("a b/c", "news");
    in_handler(s, [&] { ok = ui::Nav::fn_open(link); });
    settle(s);
    VERIFY(ok);
    VERIFY(s.find("text:'news/a b/c'").visible());   // round trip
}

DIL_TEST(NavLinks, the_runtime_helpers)
{
    std::string rest;
    const char* const p[] = { "myapp:", "https://example.com/app" };
    VERIFY(dil::nav_strip_link("myapp:book/1", p, 2, rest));
    COMPARE(rest, std::string("book/1"));
    VERIFY(dil::nav_strip_link("https://example.com/app", p, 2, rest));
    COMPARE(rest, std::string(""));
    VERIFY(!dil::nav_strip_link("mailto:x", p, 2, rest));
    int v = 0;
    VERIFY(dil::nav_parse(std::string("-12"), v));
    COMPARE(v, -12);
    VERIFY(!dil::nav_parse(std::string("1e3"), v));
    VERIFY(!dil::nav_parse(std::string("-"), v));
    std::vector<int> xs;
    VERIFY(dil::nav_parse(std::string("1,2,3"), xs));
    COMPARE((int)xs.size(), 3);
    VERIFY(dil::nav_parse(std::string(""), xs));
    COMPARE((int)xs.size(), 0);
    std::vector<std::string> ss{ "a,b", "", "c\td" };
    std::vector<std::string> back;
    VERIFY(dil::nav_parse(dil::nav_text(ss), back));
    VERIFY(back == ss);
}

//-----------------------------------------------------------------------------
// N5: persisted
//-----------------------------------------------------------------------------

DIL_TEST(NavPersist, written_and_replayed)
{
    dil::settings::clear();
    {
        Screen<ui::PersistShell> s;
        in_handler(s, [] { ui::Nav::fn_book(7); });
        settle(s);
        in_handler(s, [] { ui::Nav::fn_article("tab\tbed", "k"); });
        settle(s);
        COMPARE(dil::settings::get_string("dil.nav.Nav", ""),
                std::string("book\t7\narticle\ttab%09bed\tk\n"));
    }
    // The same app, started again: the stack comes back, without the slide.
    Screen<ui::PersistShell> s;
    s.frames(2);
    COMPARE(s->stackDepth(), 3);
    COMPARE(s->bookShown(), 7);
    COMPARE(ui::Nav::depth(), 2);
    VERIFY(ui::Nav::current() == ui::NavRoute::article);
    VERIFY(s.find("text:'k/tab\tbed'").visible());
    VERIFY(s.back());
    settle(s);
    VERIFY(s->topIsBook());
    COMPARE(dil::settings::get_string("dil.nav.Nav", ""), std::string("book\t7\n"));
}

// dilc review 2026-10-19 RN-19: a `.push()` copy over the held page is
// persisted as `book+` and replayed as a fresh copy, not onto the held page
// (which popped settings away and showed 2 on the held one).
DIL_TEST(NavPersist, a_pushed_copy_is_replayed_as_a_copy)
{
    dil::settings::clear();
    {
        Screen<ui::PersistShell> s;
        in_handler(s, [] { ui::Nav::fn_book(1); });
        settle(s);
        in_handler(s, [] { ui::Nav::fn_settings(); });
        settle(s);
        s.call_with([](ui::PersistShell& x, const dil::Ctx& c) { x.fn_openFreshBook(c, 2); });
        settle(s);
        COMPARE(s->stackDepth(), 4);
        COMPARE(dil::settings::get_string("dil.nav.Nav", ""),
                std::string("book\t1\nsettings\nbook+\t2\n"));
    }
    Screen<ui::PersistShell> s;
    s.frames(2);
    COMPARE(s->stackDepth(), 4);
    COMPARE(s->bookShown(), 1);         // the held one keeps its own
    COMPARE(ui::Nav::depth(), 3);
    VERIFY(s.find("text:'book 2'").visible());
}

DIL_TEST(NavPersist, a_stale_line_is_skipped)
{
    dil::settings::clear();
    dil::settings::set_string("dil.nav.Nav", "book\tnot-a-number\ngone\t1\nbook\t3\n");
    Screen<ui::PersistShell> s;
    s.frames(2);
    COMPARE(s->bookShown(), 3);
    COMPARE(ui::Nav::depth(), 1);
}

DIL_TEST(NavPersist, off_writes_nothing)
{
    dil::settings::clear();
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_book(7); });
    settle(s);
    COMPARE(dil::settings::get_string("dil.nav.Nav", "none"), std::string("none"));
}

//-----------------------------------------------------------------------------
// N2's measurement: what a hidden held page costs, against a created one
//-----------------------------------------------------------------------------

namespace {
int bits(const dil::DebugState& d)
{
    int n = 0;
    for (uint64_t w : d.dirty)
        for (; w; w &= w - 1)
            ++n;
    return n;
}
} // namespace

DIL_TEST(NavMeasure, a_hidden_held_page_against_a_created_one)
{
    dil::settings::clear();
    int held = 0;
    {
        Screen<ui::Shell> s;   // HeavyPage written in the stack: held, hidden
        s.frames(2);
        for (int i = 1; i <= 60; ++i)
        {
            ui::Ticker::set_n(i);
            s.frame();
            held += bits(*ui::HeavyPage::dil_debug_of_(&s->heavyPage()));
        }
    }
    const size_t made = dil::pool_of<ui::HeavyPage>().made();
    {
        Screen<ui::PersistShell> s;   // nobody writes one: created when opened
        s.frames(2);
        for (int i = 1; i <= 60; ++i)
        {
            ui::Ticker::set_n(100 + i);
            s.frame();
        }
        COMPARE(dil::pool_of<ui::HeavyPage>().made(), made);   // none made, none worked out
        in_handler(s, [] { ui::Nav::fn_heavy(); });
        settle(s);
        COMPARE(dil::pool_of<ui::HeavyPage>().made(), made + 1);
    }
    printf("NavMeasure: 60 ticks of a global a hidden page binds to: held %d binding "
           "evaluations, created 0 (no instance until the route opens it)\n", held);
    VERIFY(held >= 60);
}

//-----------------------------------------------------------------------------
// Enums, structs, a query part, defaults, popups, windows
//-----------------------------------------------------------------------------

DIL_TEST(NavG3, an_enum_is_a_segment_by_its_name)
{
    Screen<ui::Shell> s;
    bool ok = false;
    ui::Seen::set_sort(ui::Sort::ByTitle);
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://sorted/ByDate"); });
    VERIFY(ok);
    settle(s);
    VERIFY(ui::Seen::sort() == ui::Sort::ByDate);
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://sorted/Nope"); });
    VERIFY(!ok);
}

DIL_TEST(NavG3, a_query_part_with_a_struct_flattened)
{
    Screen<ui::Shell> s;
    bool ok = false;
    in_handler(s, [&] {
        ok = ui::Nav::fn_open("myapp://search/hello?page=4&sort=ByDate&f.from=9&f.tags=a%20b,c");
    });
    VERIFY(ok);
    settle(s);
    COMPARE(ui::Seen::q(), std::string("hello"));
    COMPARE(ui::Seen::page(), 4);
    VERIFY(ui::Seen::sort() == ui::Sort::ByDate);
    COMPARE(ui::Seen::from(), 9);
    COMPARE(ui::Seen::tagCount(), 2);
    COMPARE(ui::Seen::firstTag(), std::string("a b"));
}

DIL_TEST(NavG3, what_a_link_leaves_out_is_the_default)
{
    Screen<ui::Shell> s;
    bool ok = false;
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://search/hi"); });
    VERIFY(ok);
    settle(s);
    COMPARE(ui::Seen::q(), std::string("hi"));
    COMPARE(ui::Seen::page(), 1);
    VERIFY(ui::Seen::sort() == ui::Sort::ByTitle);
    COMPARE(ui::Seen::from(), 0);
    COMPARE(ui::Seen::tagCount(), 0);
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://search/hi?page=abc"); });
    VERIFY(!ok);   // there, and not an int
}

DIL_TEST(NavG3, a_call_that_stops_short_passes_the_defaults)
{
    Screen<ui::Shell> s;
    s.call_with([](ui::Shell& x, const dil::Ctx& c) { x.fn_openSearch(c, "q1"); });
    settle(s);
    COMPARE(ui::Seen::q(), std::string("q1"));
    COMPARE(ui::Seen::page(), 1);
    s.call_with([](ui::Shell& x, const dil::Ctx& c) { x.fn_openSearchAll(c, "q2", 6); });
    settle(s);
    COMPARE(ui::Seen::page(), 6);
    COMPARE(ui::Seen::from(), 7);
    COMPARE(ui::Seen::firstTag(), std::string("x"));
}

DIL_TEST(NavG3, the_link_builder_writes_the_query)
{
    Screen<ui::Shell> s;
    std::string url;
    s.call_with([&](ui::Shell& x, const dil::Ctx& c) { url = x.fn_searchLink("a/b"); });
    COMPARE(url, std::string("myapp://search/a%2Fb?page=3&sort=ByDate&f.from=2024&f.tags=a%20b,c"));
    // ...and opens what it says.
    bool ok = false;
    in_handler(s, [&] { ok = ui::Nav::fn_open(url); });
    VERIFY(ok);
    settle(s);
    COMPARE(ui::Seen::q(), std::string("a/b"));
    COMPARE(ui::Seen::from(), 2024);
    COMPARE(ui::Seen::firstTag(), std::string("a b"));
}

DIL_TEST(NavG3, a_popup_route_opens_over_the_top_page_and_back_closes_it)
{
    Screen<ui::Shell> s;
    ui::Seen::set_confirmsOpen(0);
    s.call_with([](ui::Shell& x, const dil::Ctx& c) { x.fn_openBook(c, 3); });
    settle(s);
    const int before = ui::Nav::depth();
    s.call_with([](ui::Shell& x, const dil::Ctx& c) { x.fn_openConfirm(c, 3); });
    settle(s);
    COMPARE(ui::Seen::confirmsOpen(), 1);
    COMPARE(ui::Seen::confirmFor(), 3);
    COMPARE(ui::Nav::depth(), before + 1);
    VERIFY(ui::Nav::current() == ui::NavRoute::confirm);
    VERIFY(s->topIsBook());
    VERIFY(s.back());
    settle(s);
    COMPARE(ui::Seen::confirmsOpen(), 0);
    COMPARE(ui::Nav::depth(), before);
    VERIFY(ui::Nav::current() == ui::NavRoute::book);
}

DIL_TEST(NavG3, a_link_to_a_popup_opens_the_page_under_it_first)
{
    Screen<ui::Shell> s;
    ui::Seen::set_confirmsOpen(0);
    bool ok = false;
    in_handler(s, [&] { ok = ui::Nav::fn_open("myapp://book/8/confirm"); });
    VERIFY(ok);
    settle(s);
    VERIFY(s->topIsBook());
    COMPARE(s->bookShown(), 8);
    COMPARE(ui::Seen::confirmsOpen(), 1);
    COMPARE(ui::Seen::confirmFor(), 8);
}

DIL_TEST(NavG3, nav_in_a_window_picks_that_windows_navigator)
{
    Screen<ui::WinShell> s;
    s.frames(3);
    COMPARE(s->mainDepth(), 1);
    COMPARE(s->paneDepth(), 1);
    s.call_with([](ui::WinShell& x, const dil::Ctx& c) { x.fn_settingsInWindow(c); });
    settle(s);
    COMPARE(s->paneDepth(), 2);
    COMPARE(s->mainDepth(), 1);
    s.call_with([](ui::WinShell& x, const dil::Ctx& c) { x.fn_settingsHere(c); });
    settle(s);
    COMPARE(s->mainDepth(), 2);   // nothing pressed in the window: the main window's
    COMPARE(s->paneDepth(), 2);
}
