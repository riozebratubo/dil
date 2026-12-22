// view-runtime-test.cpp ported onto dil/test. Same
// dil::ListView/dil::GridView checks against a hand-written delegate -- no
// .dil, no dilc -- just DIL_TESTs instead of a hand-rolled check()/main().
//
//   .\tests\runtime-models-views\view-runtime-dtest.ps1
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_view.h"
#include "dil/test/dil_test.h"

#include <math.h>

#include <memory>
#include <string>
#include <vector>

namespace {

void check(bool ok, const std::string& what)
{
    EXPECT2(ok, what);
}

void same(long got, long want, const std::string& what)
{
    check(got == want, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

// One copy of the delegate.
struct Copy
{
    dil::Rectangle item;
    int            row     = 0;
    int            label   = 0;     // what the row showed when it was bound: a model value
    int            changes = 0;
};

// Along a horizontal view a row's size is its width.
bool g_wide = false;

struct Sections;
Sections* g_sections = nullptr;

// The generated scope, by hand.
struct Scope
{
    std::vector<int>                   model;   // row values
    std::vector<std::unique_ptr<Copy>> copies;  // live and pooled
    int made = 0, dropped = 0, pooled = 0, reused = 0;
    bool uniform = false;
    float forced = 0.0f;   // > 0: every copy made is this tall

    float height_of(int row) const
    {
        if (forced > 0.0f)
            return forced;
        return uniform ? 30.0f : 20.0f + (float)(row % 3) * 10.0f;
    }

    static int count(void* s) { return (int)static_cast<Scope*>(s)->model.size(); }

    static void* make(void* s, int row, const dil::Ctx*)
    {
        Scope& sc = *static_cast<Scope*>(s);
        auto   cp = std::make_unique<Copy>();
        cp->row   = row;
        cp->label = sc.model[(size_t)row];
        cp->item.h_mode = dil::SizeMode::Affine;
        cp->item.h_off  = sc.height_of(row);
        if (g_wide)
        {
            cp->item.w_mode = dil::SizeMode::Affine;
            cp->item.w_off  = sc.height_of(row);
        }
        Copy* raw = cp.get();
        sc.copies.push_back(std::move(cp));
        ++sc.made;
        return raw;
    }

    static void drop(void* s, void* copy)
    {
        Scope& sc = *static_cast<Scope*>(s);
        for (size_t i = 0; i < sc.copies.size(); ++i)
            if (sc.copies[i].get() == copy)
            {
                sc.copies.erase(sc.copies.begin() + (long)i);
                ++sc.dropped;
                return;
            }
    }

    static dil::Item* item(void* copy) { return &static_cast<Copy*>(copy)->item; }

    static void index(void* copy, int row) { static_cast<Copy*>(copy)->row = row; }

    static void changed(void* copy, uint64_t) { ++static_cast<Copy*>(copy)->changes; }

    static void pool(void* s, void*) { ++static_cast<Scope*>(s)->pooled; }

    static void reuse(void* s, void* copy, int row, const dil::Ctx*)
    {
        Scope& sc = *static_cast<Scope*>(s);
        Copy&  cp = *static_cast<Copy*>(copy);
        cp.row    = row;
        cp.label  = sc.model[(size_t)row];
        cp.item.h_off = sc.height_of(row);
        ++sc.reused;
    }

    dil::ViewDelegate hooks(bool with_pool)
    {
        dil::ViewDelegate d;
        d.scope   = this;
        d.count   = &count;
        d.make    = &make;
        d.drop    = &drop;
        d.item    = &item;
        d.index   = &index;
        d.changed = &changed;
        if (with_pool)
        {
            d.pooled = &pool;
            d.reused = &reuse;
        }
        return d;
    }
};

const float kDt   = 0.016f;
double      g_now = 0.0;

// One frame: the view laid out at 200 x 300 at the origin, and ticked.
void frame(dil::ListView& v)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f);
    dil::route_input(f.ctx, v);
    v.measure(f.ctx, dil::Constraints{ 0.0f, 200.0f, 0.0f, 300.0f });
    v.resolve_mirror(false, false);   // as a root is
    v.arrange(f.ctx, dil::Rect{ 0.0f, 0.0f, 200.0f, 300.0f });
    v.tick(f.ctx);
    dil::end(f);
}

void frames(dil::ListView& v, int n)
{
    for (int i = 0; i < n; ++i)
        frame(v);
}

std::vector<int> model(int n)
{
    std::vector<int> m;
    for (int i = 0; i < n; ++i)
        m.push_back(i * 10);
    return m;
}

// The rows that have a copy, in order, as "first..last" or "none".
std::string window(const dil::ListView& v)
{
    int first = -1, last = -1;
    for (int r = 0; r < v.rows; ++r)
        if (v.copy_at(r))
        {
            if (first < 0)
                first = r;
            last = r;
        }
    return first < 0 ? std::string("none") : std::to_string(first) + ".." + std::to_string(last);
}

} // namespace

DIL_TEST(ViewRuntime, placement)
{
    Scope s;
    s.model   = model(1000);
    s.uniform = true;
    dil::ListView v;
    v.cache_buffer = 60.0f;
    v.delegate     = s.hooks(false);
    frame(v);

    same(v.rows, 1000, "a thousand rows");
    // 300 px of 30 px rows, and 60 px of cache below: rows 0 to 11. Row 12
    // starts where the cache ends.
    check(window(v) == "0..11", "only the rows in view and the cache have copies: " + window(v));
    same(s.made, 12, "twelve copies made");
    same((long)v.content_size().h, 30000, "content is every row, measured by the estimate");
    same((long)v.item_at_index(3)->frame.y, 90, "row 3 is placed at 90");
    same((long)v.item_at_index(3)->frame.w, 200, "and fills the width");

    // Scrolled half way: the window moves with it, and what left is dropped.
    v.set_content_y(15000.0f);
    frame(v);
    check(window(v) == "498..511", "the window follows the content: " + window(v));
    same(v.live_count(), 14, "copies stay bounded");
    same((long)v.item_at_index(500)->frame.y, 0, "row 500 at the top of the viewport");
    check(s.dropped >= 12, "the rows scrolled away were dropped");

    // A fling to the end, frame by frame: the count stays bounded all the way.
    int most = 0;
    v.set_content_y(29700.0f);
    for (int i = 0; i < 20; ++i)
    {
        frame(v);
        most = v.live_count() > most ? v.live_count() : most;
    }
    check(most <= 16, "never more than the viewport and cache hold: " + std::to_string(most));
    check(v.copy_at(999) != nullptr, "the last row has a copy at the end");
}

DIL_TEST(ViewRuntime, estimates)
{
    Scope s;
    s.model = model(300);   // rows of 20, 30 and 40 px
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.spacing      = 2.0f;
    v.delegate     = s.hooks(false);
    frame(v);
    // 20+2, 30+2, 40+2 ... fill 300 px: rows 0 to 9 start before 300.
    check(window(v) == "0..9", "rows measured one by one fill the viewport: " + window(v));
    same((long)v.item_at_index(1)->frame.y, 22, "row 1 after row 0 and the spacing");
    same((long)v.item_at_index(2)->frame.h, 40, "row 2 is 40 tall");
    // The content is an estimate: ten rows measured, averaging 29 px, and 300 rows.
    const long h = (long)v.content_size().h;
    check(h > 8000 && h < 10000, "the content estimates the rows not seen: " + std::to_string(h));

    // Jumping into rows never measured, then measuring them, keeps the row at
    // the top of the viewport where it is.
    v.set_content_y(4000.0f);
    frame(v);
    const int   top = v.index_at(0.0f, v.content_y());
    check(top >= 0, "a row at the new position");
    const dil::Item* it = v.item_at_index(top);
    check(it && it->frame.y <= 0.0f && it->frame.y + it->frame.h > 0.0f,
          "the row at the top of the viewport covers its first pixel");
}

// Rows measured once too tall and then left out of view keep that size, and the
// average with them. Found on a phone (an app P6's news list): a delegate
// whose text width was bound to the list's read 0 for a layout, every row
// measured as a column of words, and once the text had its width the list
// showed its first rows and nothing under them until scrolled -- a clamp meant
// for an estimate of 0 counted the measured rows by the too-large average and
// stopped the window before a row it plainly reached, which, never copied,
// was never measured again.
DIL_TEST(ViewRuntime, stale_tall_rows)
{
    Scope s;
    s.model  = model(40);
    s.forced = 400.0f;   // every copy made is 400 tall for now
    dil::ListView v;
    v.cache_buffer = 60.0f;
    v.delegate     = s.hooks(false);

    // The first rows measured tall, then rows further down, then back.
    frame(v);
    v.set_content_y(2400.0f);
    frame(v);
    frame(v);
    v.set_content_y(0.0f);
    frame(v);

    // Every row, made or still to be made, 30 tall now.
    s.forced = 30.0f;
    for (auto& cp : s.copies)
    {
        cp->item.h_off = 30.0f;
        dil::relayout(&cp->item);   // as the binding writing it would
    }
    for (int i = 0; i < 6; ++i)
        frame(v);

    // 300 px of view and 60 of cache: rows 0 to 11 at 30 px each.
    check(window(v) == "0..11", "the window reaches rows once measured tall: " + window(v));
    const dil::Item* last = v.item_at_index(9);
    check(last && (long)last->frame.h == 30, "a row once measured tall is measured again");
}

DIL_TEST(ViewRuntime, notices)
{
    Scope s;
    s.model   = model(100);
    s.uniform = true;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.delegate     = s.hooks(false);
    frame(v);
    check(window(v) == "0..9", "ten rows show");
    Copy* row3 = static_cast<Copy*>(v.copy_at(3));

    // Two rows inserted at the top: the copies after keep their objects, one
    // row further down each.
    s.model.insert(s.model.begin(), { -1, -2 });
    dil::ModelOp ins;
    ins.kind  = dil::ModelOp::Insert;
    ins.first = 0;
    ins.last  = 1;
    v.model_ops(&ins, 1, (int)s.model.size());
    same(v.rows, 102, "the count follows");
    check(v.copy_at(5) == row3 && row3->row == 5, "row 3's copy is row 5 now");
    frame(v);
    check(window(v) == "0..9", "the window is the first ten rows again");
    check(v.copy_at(5) == row3, "and the copy kept");
    same((long)row3->item.frame.y, 150, "placed as row 5");

    // Row 5 removed: its copy goes, the rows after move up.
    const int dropped = s.dropped;
    s.model.erase(s.model.begin() + 5);
    dil::ModelOp rem;
    rem.kind  = dil::ModelOp::Remove;
    rem.first = 5;
    rem.last  = 5;
    v.model_ops(&rem, 1, (int)s.model.size());
    same(s.dropped, dropped + 1, "the removed row's copy was dropped");
    frame(v);
    same(v.rows, 101, "101 rows");
    check(window(v) == "0..9", "ten rows show after a removal");

    // Row 0 moved to 4: its copy moves with it.
    Copy* row0 = static_cast<Copy*>(v.copy_at(0));
    dil::ModelOp mov;
    mov.kind  = dil::ModelOp::Move;
    mov.first = 0;
    mov.last  = 0;
    mov.to    = 4;
    v.model_ops(&mov, 1, v.rows);
    check(v.copy_at(4) == row0 && row0->row == 4, "a moved row takes its copy");
    frame(v);
    same((long)row0->item.frame.y, 120, "placed at its new row");

    // A change tells only the copies in its range.
    dil::ModelOp chg;
    chg.kind  = dil::ModelOp::Change;
    chg.first = 2;
    chg.last  = 3;
    v.model_ops(&chg, 1, v.rows);
    same(static_cast<Copy*>(v.copy_at(2))->changes + static_cast<Copy*>(v.copy_at(3))->changes, 2,
         "rows 2 and 3 heard the change");
    same(static_cast<Copy*>(v.copy_at(1))->changes, 0, "row 1 did not");

    // A count on its own.
    v.set_count(3);
    s.model.resize(3);
    frame(v);
    check(window(v) == "0..2", "three rows: " + window(v));
    same((long)v.content_size().h, 90, "90 px of content");
}

DIL_TEST(ViewRuntime, reuse)
{
    Scope s;
    s.model   = model(500);
    s.uniform = true;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.reuse_items  = true;
    v.delegate     = s.hooks(true);
    frame(v);
    const int made = s.made;
    same(made, 10, "ten copies to start");
    for (int step = 1; step <= 40; ++step)
    {
        v.set_content_y((float)step * 90.0f);
        frame(v);
    }
    same(s.made, made, "scrolling a long way makes no more copies: they are reused");
    check(s.reused > 100, "copies were rebound to new rows: " + std::to_string(s.reused));
    same(s.dropped, 0, "none was destroyed");
    Copy* shown = static_cast<Copy*>(v.copy_at(125));
    check(shown && shown->label == 1250 && shown->row == 125, "a reused copy shows its new row's value");
}

DIL_TEST(ViewRuntime, positioning)
{
    Scope s;
    s.model   = model(200);
    s.uniform = true;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.delegate     = s.hooks(false);
    frame(v);
    v.position_view_at_index(50, dil::ListView::Beginning);
    frame(v);
    same((long)v.content_y(), 1500, "row 50 at the beginning");
    v.position_view_at_index(50, dil::ListView::Center);
    frame(v);
    same((long)v.content_y(), 1365, "row 50 centred: 1500 + 15 - 150");
    v.position_view_at_index(50, dil::ListView::End);
    frame(v);
    same((long)v.content_y(), 1230, "row 50 at the end: 1530 - 300");
    v.position_view_at_index(55, dil::ListView::Contain);
    frame(v);
    same((long)v.content_y(), 1380, "row 55 contained: moved just enough, 1680 - 300");
    v.position_view_at_index(52, dil::ListView::Visible);
    frame(v);
    same((long)v.content_y(), 1380, "row 52 already visible: no move");
    v.position_view_at_end();
    frame(v);
    same((long)v.content_y(), 5700, "the end: 6000 - 300");
    v.position_view_at_beginning();
    frame(v);
    same((long)v.content_y(), 0, "the beginning");
    same(v.index_at(10.0f, 95.0f), 3, "index at 95 px is row 3");
}

DIL_TEST(ViewRuntime, horizontal)
{
    Scope s;
    s.model   = model(100);
    s.uniform = true;
    dil::ListView v;
    v.vertical     = false;
    v.cache_buffer = 0.0f;
    v.delegate     = s.hooks(false);
    g_wide = true;
    frame(v);
    // 200 px across, rows 30 wide: rows 0 to 6, the last one cut.
    check(window(v) == "0..6", "a horizontal view's window runs across: " + window(v));
    same((long)v.item_at_index(2)->frame.x, 60, "row 2 at x 60");
    same((long)v.item_at_index(2)->frame.h, 30, "and as tall as it measures across");
    same((long)v.content_size().w, 3000, "content is the rows' width");
    v.set_content_x(1500.0f);
    frame(v);
    check(window(v) == "50..56", "scrolled across: " + window(v));
    g_wide = false;
}

DIL_TEST(ViewRuntime, current_row)
{
    Scope s;
    s.model   = model(100);
    s.uniform = true;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.delegate     = s.hooks(false);
    frame(v);
    same(v.current_index(), 0, "rows and no currentIndex written: the first is current");

    // Rows inserted before it: it follows its row.
    s.model.insert(s.model.begin(), { -1, -2, -3 });
    dil::ModelOp ins;
    ins.kind  = dil::ModelOp::Insert;
    ins.first = 0;
    ins.last  = 2;
    v.model_ops(&ins, 1, (int)s.model.size());
    same(v.current_index(), 3, "the current row moved down with its row");

    // Made current far below: the view glides until it shows, then stops.
    v.set_current_index(60);
    frame(v);
    check(v.content_y() > 0.0f && v.content_y() < 1530.0f, "on its way");
    frames(v, 200);
    same((long)v.content_y(), 1530, "row 60 shows at the bottom: 1830 - 300");
    check(v.copy_at(60) != nullptr, "and has a copy");

    // Keys, with the view focused.
    v.force_active_focus();
    dil::input::key(true, dil::keys::Key_Down, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 61, "Down moves to the next row");
    dil::input::key(true, dil::keys::Key_Up, 0, "", false, g_now);
    dil::input::key(true, dil::keys::Key_Up, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 59, "Up twice");
    v.set_current_index(102);
    frame(v);
    dil::input::key(true, dil::keys::Key_Down, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 102, "the last row stays current without wrapping");
    v.key_navigation_wraps = true;
    dil::input::key(true, dil::keys::Key_Down, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 0, "and wraps when asked");
    frames(v, 200);
    same((long)v.content_y(), 0, "which brings the view back to the top");

    // Written as none, it stays none when rows change.
    v.set_current_index(-1);
    dil::ModelOp more;
    more.kind  = dil::ModelOp::Insert;
    more.first = 0;
    more.last  = 0;
    s.model.insert(s.model.begin(), -9);
    v.model_ops(&more, 1, (int)s.model.size());
    same(v.current_index(), -1, "currentIndex -1 written stays -1");
}

DIL_TEST(ViewRuntime, extras)
{
    Scope s;
    s.model   = model(50);
    s.uniform = true;
    dil::Rectangle head, foot, mark;
    head.h_mode = dil::SizeMode::Affine;
    head.h_off  = 40.0f;
    foot.h_mode = dil::SizeMode::Affine;
    foot.h_off  = 20.0f;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.header       = &head;
    v.footer       = &foot;
    v.highlight    = &mark;
    v.highlight_move_duration = 0;
    v.delegate     = s.hooks(false);
    frame(v);
    same((long)head.frame.y, 0, "the header is first");
    same((long)v.item_at_index(0)->frame.y, 40, "the rows start after it");
    same((long)v.content_size().h, 40 + 1500 + 20, "content is header, rows and footer");
    same((long)mark.frame.y, 40, "the highlight is under the current row");
    same((long)mark.frame.h, 30, "and as tall as it");
    same((long)mark.frame.w, 200, "and as wide");

    v.set_current_index(3);
    frame(v);
    frame(v);
    same((long)mark.frame.y, 130, "the highlight jumps to row 3 with a zero duration");

    // With a velocity, it moves there over frames.
    v.highlight_move_duration = -1;
    v.highlight_move_velocity = 100.0f;
    v.set_current_index(5);
    frame(v);
    check(mark.frame.y > 130.0f && mark.frame.y < 190.0f, "on its way to row 5: " + std::to_string(mark.frame.y));
    frames(v, 100);
    same((long)mark.frame.y, 190, "at row 5");

    // The end: the footer after the last row.
    v.position_view_at_end();
    frame(v);
    same((long)v.content_y(), 1560 - 300, "the end includes the footer");
    same((long)foot.frame.y, 280, "the footer at the bottom");

    // Overlay: pinned to the viewport's edges.
    v.header_positioning = dil::ListView::Overlay;
    v.footer_positioning = dil::ListView::Overlay;
    v.set_content_y(700.0f);
    frame(v);
    same((long)head.frame.y, 0, "an overlay header stays at the top");
    same((long)foot.frame.y, 280, "an overlay footer at the bottom");

    // PullBack: goes as the rows move on, comes back as they move back.
    v.header_positioning = dil::ListView::PullBack;
    v.set_content_y(800.0f);
    frame(v);
    same((long)head.frame.y, -40, "moving on pulls the header back");
    v.set_content_y(780.0f);
    frame(v);
    same((long)head.frame.y, -20, "moving back brings it half way");
    v.set_content_y(700.0f);
    frame(v);
    same((long)head.frame.y, 0, "and all the way");
}

namespace {

// Drags the view from y0 to y1 over `steps` frames, then lets go.
void drag(dil::ListView& v, float y0, float y1, int steps)
{
    dil::input::press(1, 100.0f, y0, g_now);
    frame(v);
    for (int i = 1; i <= steps; ++i)
    {
        dil::input::move(1, 100.0f, y0 + (y1 - y0) * (float)i / (float)steps, g_now);
        frame(v);
    }
    dil::input::release(1, 100.0f, y1, g_now);
    frame(v);
}

// v9 stage 6: with reuseItems, a removed row's copy is set aside once its
// removal is over, and comes back as it was before it went.
struct FadeOut final : dil::ListTransitions
{
    std::vector<dil::Item*> playing;
    bool has(int kind) const override { return kind == Remove; }
    void start(dil::Item* it, int, int, dil::Vec2, dil::Vec2, float) override
    {
        it->opacity = 0.0f;   // what a remove transition leaves behind
        playing.push_back(it);
    }
    bool shown(dil::Item*, dil::Vec2, dil::Vec2&) override { return false; }
    bool running(const dil::Item* it) const override
    {
        for (const dil::Item* p : playing)
            if (p == it)
                return true;
        return false;
    }
    void forget(const dil::Item*) override {}
    bool advance(float) override
    {
        playing.clear();   // over in one frame
        return false;
    }
    void swap_shown() override {}
};

} // namespace

DIL_TEST(ViewRuntime, pooled_removals)
{
    Scope s;
    s.model   = model(100);
    s.uniform = true;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.reuse_items  = true;
    v.delegate     = s.hooks(true);
    v.delegate.removing = [](void*) {};
    FadeOut fade;
    v.transitions = &fade;
    frame(v);
    const int made = s.made;
    for (int i = 0; i < 10; ++i)
    {
        s.model.erase(s.model.begin() + 3);
        dil::ModelOp rem;
        rem.kind  = dil::ModelOp::Remove;
        rem.first = 3;
        rem.last  = 3;
        v.model_ops(&rem, 1, (int)s.model.size());
        v.run_events();
        frame(v);
        frame(v);
        s.model.insert(s.model.begin() + 3, 5);
        dil::ModelOp ins;
        ins.kind  = dil::ModelOp::Insert;
        ins.first = 3;
        ins.last  = 3;
        v.model_ops(&ins, 1, (int)s.model.size());
        frame(v);
        frame(v);
    }
    same(v.dying_count(), 0, "nothing left on its way out");
    check(s.pooled >= 10, "removed rows' copies were set aside: " + std::to_string(s.pooled));
    same(s.made, made + 1, "and reused for the inserted rows: one copy made, while the first was playing");
    for (int r = 0; r < 10; ++r)
        if (dil::Item* it = v.item_at_index(r))
            check(it->opacity == 1.0f, "row " + std::to_string(r) + " is not faded out");
}

DIL_TEST(ViewRuntime, snapping)
{
    Scope s;
    s.model   = model(100);
    s.uniform = true;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.snap_mode    = dil::ListView::SnapToItem;
    v.delegate     = s.hooks(false);
    frame(v);

    // A slow drag of 50 px: it comes to rest on a row.
    drag(v, 250.0f, 200.0f, 25);
    frames(v, 120);
    const long y = (long)v.content_y();
    check(y % 30 == 0, "snapped to a row: " + std::to_string(y));

    // A flick: further, still on a row.
    drag(v, 280.0f, 80.0f, 4);
    frames(v, 200);
    const long y2 = (long)v.content_y();
    check(y2 > y && y2 % 30 == 0, "a flick comes to rest on a row further on: " + std::to_string(y2));

    // One item at a time.
    v.snap_mode = dil::ListView::SnapOneItem;
    const long y3 = (long)v.content_y();
    drag(v, 280.0f, 80.0f, 4);
    frames(v, 200);
    same((long)v.content_y(), y3 + 30, "SnapOneItem moves one row however hard the flick");

    // StrictlyEnforceRange: the row at the range is current, and a flick rests there.
    v.snap_mode                 = dil::ListView::NoSnap;
    v.highlight_range_mode      = dil::ListView::StrictlyEnforceRange;
    v.preferred_highlight_begin = 60.0f;
    v.preferred_highlight_end   = 90.0f;
    v.set_current_index(10);
    frames(v, 200);
    same((long)v.content_y(), 300 + 60 - 60, "row 10 at the range's beginning: the range is added before row 0");
    same((long)(v.item_at_index(10)->frame.y), 60, "row 10 sits at 60 px");
    drag(v, 250.0f, 150.0f, 20);
    frames(v, 200);
    check(v.item_at_index(v.current_index()) != nullptr &&
              (long)v.item_at_index(v.current_index())->frame.y == 60,
          "after a drag the current row rests at the range: row " + std::to_string(v.current_index()));
    check(v.current_index() > 10, "and it is a later row");
}

namespace {

// Section labels by hand: a Rectangle 12 tall with the label it was given.
struct Label
{
    dil::Rectangle item;
    std::string    text;
};

struct Sections
{
    std::vector<std::unique_ptr<Label>> labels;
    int made = 0, dropped = 0;

    static std::string section(void*, int row) { return std::string(1, (char)('A' + row / 5)); }

    static void* make(void* s, const std::string& text, const dil::Ctx*)
    {
        Sections& sc = *static_cast<Sections*>(s);
        auto l = std::make_unique<Label>();
        l->text        = text;
        l->item.h_mode = dil::SizeMode::Affine;
        l->item.h_off  = 12.0f;
        Label* raw = l.get();
        sc.labels.push_back(std::move(l));
        ++sc.made;
        return raw;
    }

    static void drop(void* s, void* copy)
    {
        Sections& sc = *static_cast<Sections*>(s);
        for (size_t i = 0; i < sc.labels.size(); ++i)
            if (sc.labels[i].get() == copy)
            {
                sc.labels.erase(sc.labels.begin() + (long)i);
                ++sc.dropped;
                return;
            }
    }

    static dil::Item* item(void* copy) { return &static_cast<Label*>(copy)->item; }
    static void text(void* copy, const std::string& t) { static_cast<Label*>(copy)->text = t; }
};

// The label shown at a y, or "".
std::string label_at(const Sections& sc, float y)
{
    for (const auto& l : sc.labels)
        if ((long)l->item.frame.y == (long)y)
            return l->text;
    return std::string();
}

} // namespace

// Review 2026-12-11 B1: a row inserted out of the window is not "added"
// when it is scrolled to later, and does not stay waiting to be.
namespace {
int g_added_said = 0;
}

DIL_TEST(ViewRuntime, rows_added_out_of_view_are_not_added_later)
{
    Scope s;
    s.model   = model(100);
    s.uniform = true;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.delegate     = s.hooks(false);
    g_added_said   = 0;
    v.delegate.added = [](void*) { ++g_added_said; };
    frame(v);
    check(window(v) == "0..9", "ten rows show");

    // Five rows appended, far under the window.
    s.model.insert(s.model.end(), { -1, -2, -3, -4, -5 });
    dil::ModelOp ins;
    ins.kind  = dil::ModelOp::Insert;
    ins.first = 100;
    ins.last  = 104;
    v.model_ops(&ins, 1, (int)s.model.size());
    frame(v);
    v.run_events();
    same(g_added_said, 0, "nothing in view was added");

    // Scrolled to them: they are rows like any other.
    v.position_view_at_end();
    frame(v);
    frame(v);
    v.run_events();
    check(v.copy_at(104) != nullptr, "the last row shows");
    same(g_added_said, 0, "rows added out of view say no onAdd when scrolled to");

    // One inserted in view says so, once.
    s.model.insert(s.model.begin() + 103, -6);
    ins.first = ins.last = 103;
    v.model_ops(&ins, 1, (int)s.model.size());
    frame(v);
    v.run_events();
    same(g_added_said, 1, "a row inserted in view says onAdd");
    frame(v);
    v.run_events();
    same(g_added_said, 1, "once");
}

DIL_TEST(ViewRuntime, sections)
{
    Scope    s;
    Sections sc;
    s.model   = model(100);
    s.uniform = true;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.delegate     = s.hooks(false);
    // Rows share the scope as their section source: the hooks ignore it.
    v.delegate.section      = &Sections::section;
    v.delegate.make_section = [](void*, const std::string& t, const dil::Ctx* c) -> void* {
        return Sections::make(g_sections, t, c);
    };
    v.delegate.drop_section = [](void*, void* copy) { Sections::drop(g_sections, copy); };
    v.delegate.section_item = &Sections::item;
    v.delegate.section_text = &Sections::text;
    g_sections = &sc;
    frame(v);

    check(v.section_of(7) == "B", "row 7 is in section B");
    // Rows of five: A's label (12) then rows 0-4 (150), B's label, rows 5-9...
    same((long)v.item_at_index(0)->frame.y, 12, "row 0 after its section's label");
    same((long)v.item_at_index(5)->frame.y, 12 + 150 + 12, "row 5 after A's rows and B's label");
    check(label_at(sc, 0.0f) == "A" && label_at(sc, 162.0f) == "B", "labels where their sections start");
    same((long)lround(v.content_size().h), 100 * 30 + 20 * 12, "content: every row and every label");
    same(v.section_count(), 2, "two labels in a 300 px window");

    // Scrolled into section C, with its label held at the top.
    v.section_labels = dil::ListView::InlineLabels | dil::ListView::CurrentLabelAtStart;
    v.set_content_y(340.0f);
    frame(v);
    // C starts at 324: its label at -16 inline, the held one at 0.
    check(label_at(sc, 0.0f) == "C", "the current section's label is held at the top");
    // D's label comes at 486 - 340 = 146; nearer than the held label's height
    // it pushes the held one up.
    v.set_content_y(480.0f);
    frame(v);
    check(label_at(sc, -6.0f) == "C", "D's label pushes C's up: " + label_at(sc, -6.0f));
    check(label_at(sc, 6.0f) == "D", "D's inline label below it");

    // The next section's label at the end.
    v.section_labels = dil::ListView::NextLabelAtEnd;
    v.set_content_y(0.0f);
    frame(v);
    check(label_at(sc, 288.0f) == "C", "the next section beyond the viewport, at its end: " + label_at(sc, 288.0f));
    same(v.item_at_index(0)->frame.y == 0.0f ? 1 : 0, 1, "no inline labels without InlineLabels");

    // v9 stage 6: rows inserted and removed far below the window keep every
    // label that shows; none is made again.
    v.section_labels = dil::ListView::InlineLabels | dil::ListView::CurrentLabelAtStart;
    frame(v);
    const int labels_made = sc.made;
    for (int i = 0; i < 20; ++i)
    {
        s.model.insert(s.model.begin() + 80, 999);
        dil::ModelOp ins;
        ins.kind  = dil::ModelOp::Insert;
        ins.first = 80;
        ins.last  = 80;
        v.model_ops(&ins, 1, (int)s.model.size());
        frame(v);
        s.model.erase(s.model.begin() + 90);
        dil::ModelOp rem;
        rem.kind  = dil::ModelOp::Remove;
        rem.first = 90;
        rem.last  = 90;
        v.model_ops(&rem, 1, (int)s.model.size());
        frame(v);
    }
    same(sc.made, labels_made, "twenty inserts and removals below the window made no label");
    check(label_at(sc, 0.0f) == "A", "the labels still where they were");

    // A row inserted at the top. The section here follows the row's index, so
    // every section now starts a row earlier than the labels, which moved down
    // with their rows: each label in view is replaced, and they end up where
    // the sections start.
    s.model.insert(s.model.begin(), 998);
    dil::ModelOp top;
    top.kind  = dil::ModelOp::Insert;
    top.first = 0;
    top.last  = 0;
    v.model_ops(&top, 1, (int)s.model.size());
    frame(v);
    check(label_at(sc, 0.0f) == "A" && label_at(sc, 162.0f) == "B", "labels where the sections start");
    check(sc.made - labels_made <= 2, "no more labels made than show: " + std::to_string(sc.made - labels_made));

    // Rows whose labels show are removed, and the view is painted before it is
    // ticked: no dropped label may still be among its children.
    std::vector<const dil::Item*> shown_labels;
    for (const auto& l : sc.labels)
        shown_labels.push_back(&l->item);
    const int dropped_before = sc.dropped;
    s.model.erase(s.model.begin(), s.model.begin() + 10);
    dil::ModelOp gone;
    gone.kind  = dil::ModelOp::Remove;
    gone.first = 0;
    gone.last  = 9;
    v.model_ops(&gone, 1, (int)s.model.size());
    check(sc.dropped > dropped_before, "the removed rows' labels were dropped");
    int dangling = 0;
    for (const dil::Item* it : v.children)
    {
        bool alive = false;
        for (const auto& l : sc.labels)
            alive = alive || &l->item == it;
        bool was_label = false;
        for (const dil::Item* p : shown_labels)
            was_label = was_label || p == it;
        if (was_label && !alive)
            ++dangling;
    }
    same(dangling, 0, "no dropped label left among the children");
    {
        g_now += kDt;
        dil::set_frame_time(kDt, g_now);
        dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f);
        v.render(f.ctx);   // painted before any tick: placed first
        dil::end(f);
    }
    same((long)v.item_at_index(0)->frame.y, 12, "painted where the rows are now");
    g_sections = nullptr;
}

DIL_TEST(ViewRuntime, grid)
{
    Scope s;
    s.model = model(100);
    g_wide  = true;   // cells size themselves; the grid places them
    dil::GridView v;
    v.cache_buffer = 0.0f;
    v.cell_width   = 50.0f;
    v.cell_height  = 60.0f;
    v.delegate     = s.hooks(false);
    frame(v);
    same(v.columns(), 4, "200 px across, 50 px cells: four to a line");
    // 300 px of 60 px lines: five lines, twenty cells.
    check(window(v) == "0..19", "five lines of cells: " + window(v));
    same((long)v.item_at_index(6)->frame.x, 100, "cell 6 is the third in its line");
    same((long)v.item_at_index(6)->frame.y, 60, "and in the second line");
    same((long)v.content_size().h, 25 * 60, "twenty-five lines of content");
    same(v.index_at(120.0f, 130.0f), 10, "the cell under 120, 130 is 10");
    same(v.index_at(210.0f, 130.0f), -1, "past the last column, none");

    // Scrolled: whole lines come and go.
    v.set_content_y(610.0f);
    frame(v);
    check(window(v) == "40..63", "lines 10 to 15 show: " + window(v));

    // Keys: along a line, and a line at a time.
    v.set_current_index(41);
    frame(v);
    v.force_active_focus();
    dil::input::key(true, dil::keys::Key_Right, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 42, "Right: the next cell");
    dil::input::key(true, dil::keys::Key_Down, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 46, "Down: the cell below, a line on");
    dil::input::key(true, dil::keys::Key_Up, 0, "", false, g_now);
    dil::input::key(true, dil::keys::Key_Up, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 38, "Up twice");

    // Right to left: the first cell at the right.
    v.mirror = 1;
    frame(v);
    same((long)v.item_at_index(40)->frame.x, 150, "mirrored, a line starts at the right");
    v.mirror = -1;

    // Flowing top to bottom: columns of cells, scrolling sideways.
    dil::GridView h;
    h.cache_buffer = 0.0f;
    h.cell_width   = 50.0f;
    h.cell_height  = 60.0f;
    h.flow         = dil::GridView::FlowTopToBottom;
    h.delegate     = s.hooks(false);
    frame(h);
    same(h.columns(), 5, "300 px down, 60 px cells: five to a column");
    check(window(h) == "0..19", "four columns of 50 px fill 200 px: " + window(h));
    check(h.item_at_index(7) != nullptr, "cell 7 has a copy");
    if (!h.item_at_index(7))
        return;
    same((long)h.item_at_index(7)->frame.x, 50, "cell 7 in the second column");
    same((long)h.item_at_index(7)->frame.y, 120, "third down");
    same((long)h.content_size().w, 20 * 50, "twenty columns of content");
    g_wide = false;
}

// GridView with SnapOneItem (review 2026-11-05c): a flick moves one line of
// cells either way. The step was one cell, so a flick back from a line went
// to the cell before it -- in the same line -- and the grid snapped straight
// back to where it was; a flick forward reached the next line only because
// the row it counted from was the line's last cell.
DIL_TEST(ViewRuntime, grid_snaps_one_line_either_way)
{
    Scope s;
    s.model = model(100);
    g_wide  = true;
    dil::GridView v;
    v.cache_buffer = 0.0f;
    v.cell_width   = 50.0f;
    v.cell_height  = 60.0f;
    v.snap_mode    = dil::ListView::SnapOneItem;
    v.delegate     = s.hooks(false);
    frame(v);
    v.set_content_y(600.0f);
    frames(v, 2);
    same((long)v.content_y(), 600, "at line 10");

    drag(v, 80.0f, 200.0f, 4);   // a quick flick down: the content goes back
    frames(v, 200);
    same((long)v.content_y(), 540, "a flick back rests one line back");

    drag(v, 200.0f, 80.0f, 4);
    frames(v, 200);
    same((long)v.content_y(), 600, "a flick on rests one line on");
    g_wide = false;
}

// positionViewAtIndex() while the list coasts (review 2026-11-02): it stops
// the coast, as the cancelFlick() does. Only the velocity was zeroed, and
// the fling went on along its curve from the next frame, taking the list
// straight back from the row it was put at.
DIL_TEST(ViewRuntime, positioning_stops_a_coast)
{
    Scope s;
    s.model   = model(500);
    s.uniform = true;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.delegate     = s.hooks(false);
    frame(v);
    drag(v, 280.0f, 40.0f, 6);   // thrown up the list
    frames(v, 3);
    check(v.flicking_v(), "the throw left it coasting");
    v.position_view_at_index(50, dil::ListView::Beginning);
    frames(v, 40);
    same((long)v.content_y(), 1500, "it stays at row 50");
    check(!v.moving(), "and has stopped");
}

// 2026-11-02 review (dil-framework-review-1102c): the frame that ends an idle
// spell -- a key pressed after two still seconds -- has the whole spell for its
// dt, and taken whole it put the highlight on the new row at once. It moves no
// further in that frame than in one at 30 Hz, by a duration or a velocity.
DIL_TEST(ViewRuntime, the_highlight_eases_after_an_idle_spell)
{
    Scope s;
    s.model   = model(20);
    s.uniform = true;
    dil::Rectangle mark;
    dil::ListView  v;
    v.highlight               = &mark;
    v.highlight_move_duration = 300;
    v.delegate                = s.hooks(false);
    frames(v, 3);
    same((long)mark.frame.y, 0, "the highlight is on row 0");

    auto after_idle = [&]() {
        g_now += 2.0;
        dil::set_frame_time(2.0f, g_now);
        dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f);
        dil::route_input(f.ctx, v);
        v.measure(f.ctx, dil::Constraints{ 0.0f, 200.0f, 0.0f, 300.0f });
        v.resolve_mirror(false, false);
        v.arrange(f.ctx, dil::Rect{ 0.0f, 0.0f, 200.0f, 300.0f });
        v.tick(f.ctx);
        dil::end(f);
    };

    v.set_current_index(4);   // 120 px on
    after_idle();
    check(mark.frame.y > 0.0f && mark.frame.y < 60.0f, "by a duration: on its way after the idle frame (" +
                                                           std::to_string(mark.frame.y) + ")");
    frames(v, 100);
    same((long)mark.frame.y, 120, "and at row 4 in the end");

    v.highlight_move_duration = -1;
    v.highlight_move_velocity = 400.0f;
    v.set_current_index(0);
    after_idle();
    check(mark.frame.y > 60.0f && mark.frame.y < 120.0f, "by a velocity: on its way after the idle frame (" +
                                                            std::to_string(mark.frame.y) + ")");
    frames(v, 100);
    same((long)mark.frame.y, 0, "and back at row 0 in the end");
}
