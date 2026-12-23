// Checks the fixes from the second 2026-09-23 DIL review that need a program
// of their own (the glyph atlas has its own, review2_atlas_test.cpp): the
// picture decode pool's bound and its skipping of pictures nobody wants any more,
// dil::doc staying fast and on its feet with markup built to hurt it, and
// plural_index() with the one int that has no negative.
//
//   tests\regress\review2-test.ps1
//
// Built against every runtime and render translation unit and dil::doc, no GL
// and no window, like runtime-fixes-test.ps1.
#include "dil/doc/dil_doc.h"
#include "dil/render/dil_font.h"
#include "dil/render/dil_path.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_builtins.h"
#include "dil/runtime/dil_canvas.h"
#include "dil/runtime/dil_jpeg.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

int checks   = 0;
int failures = 0;

void check(bool ok, const char* what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL: %s\n", what);
    }
    else
        printf("ok   %s\n", what);
}

double seconds_since(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

//-----------------------------------------------------------------------------
// The decode pool
//-----------------------------------------------------------------------------

std::atomic<int> g_running{ 0 };
std::atomic<int> g_peak{ 0 };
std::atomic<int> g_calls{ 0 };

bool slow_provider(const char*, std::vector<uint8_t>& rgba, int& w, int& h)
{
    const int now = ++g_running;
    int peak = g_peak.load();
    while (now > peak && !g_peak.compare_exchange_weak(peak, now))
    {
    }
    ++g_calls;
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    w = h = 4;
    rgba.assign(4 * 4 * 4, 200);
    --g_running;
    return true;
}

double g_now = 0.0;

void frame(const std::vector<dil::Image*>& images)
{
    g_now += 1.0 / 60.0;
    const dil::Rect screen{ 0.0f, 0.0f, 400.0f, 800.0f };
    dil::set_display(screen);
    dil::set_frame_time(1.0f / 60.0f, g_now);
    dil::Frame f = dil::begin_fullscreen(1.0f, screen);
    for (dil::Image* i : images)
        i->tick(f.ctx);
    dil::end(f);
}

void test_pool()
{
    dil::add_image_provider("slow", &slow_provider);
    const unsigned cores = std::thread::hardware_concurrency();
    const int limit = cores > 1 ? ((int)cores - 1 > 4 ? 4 : (int)cores - 1) : 1;

    std::vector<std::unique_ptr<dil::Image>> owned;
    std::vector<dil::Image*> images;
    for (int i = 0; i < 24; ++i)
    {
        owned.emplace_back(new dil::Image());
        owned.back()->asynchronous = true;
        owned.back()->set_source("image://slow/a" + std::to_string(i));
        images.push_back(owned.back().get());
    }
    bool all = false;
    for (int t = 0; t < 2000 && !all; ++t)
    {
        frame(images);
        all = true;
        for (dil::Image* i : images)
            all = all && i->status() == (int)dil::ImageStatus::Ready;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    check(all, "24 asynchronous pictures all arrive");
    printf("     decode workers at once: %d (limit %d, %u cores)\n", g_peak.load(), limit, cores);
    check(g_peak.load() <= limit, "no more decodes at once than the pool's workers");
    check(g_peak.load() >= 1, "...and at least one");

    // Asked for and let go of at once, as a fling past a grid does: the pool
    // skips most of them instead of decoding every one.
    const int calls_before = g_calls.load();
    for (int i = 0; i < 40; ++i)
    {
        std::unique_ptr<dil::Image> img(new dil::Image());
        img->asynchronous = true;
        img->set_source("image://slow/b" + std::to_string(i));
        frame(std::vector<dil::Image*>{ img.get() });
    }
    // Something still ticking, which is where the abandoned ones are swept.
    dil::Image keeper;
    keeper.set_source("image://slow/keeper");
    const int base_pictures = dil::image_cache_pictures();
    // Ticked until the sweep shows, up to 20 s: a decode still running when
    // they were let go has to land first, which on a loaded machine (the full
    // run builds and runs suites side by side) takes longer than the 2 s this
    // once allowed.
    for (int t = 0; t < 4000 && dil::image_cache_pictures() >= base_pictures; ++t)
    {
        frame(std::vector<dil::Image*>{ &keeper });
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const int decoded = g_calls.load() - calls_before;
    printf("     of 40 pictures let go at once, %d were decoded\n", decoded);
    check(decoded < 40, "pictures let go of before their turn are skipped");
    check(dil::image_cache_pictures() < base_pictures, "...and swept from the cache once over");
}

//-----------------------------------------------------------------------------
// dil::doc against hostile markup
//-----------------------------------------------------------------------------

double lay_out(const std::string& html, int* pages = nullptr)
{
    const auto t0 = std::chrono::steady_clock::now();
    dil::doc::Document d;
    d.set_html(html.data(), html.data() + html.size());
    d.layout();
    const int n = d.page_count();
    if (pages)
        *pages = n;
    dil::DrawList dl;
    dl.begin(dil::ClipRect{ 0.0f, 0.0f, 4000.0f, 4000.0f });
    d.draw_page(&dl, 0, dil::Vec2(0.0f, 0.0f), 1.0f);
    return seconds_since(t0);
}

void test_doc()
{
    // CSS function values nested far past any real stylesheet: the parser and
    // the value's destructor both recurse, in a sheet and in a style attribute.
    {
        std::string nest;
        for (int i = 0; i < 200000; ++i)
            nest += "f(";
        lay_out("<html><head><style>p { color: " + nest + " }</style></head><body><p>x</p></body></html>");
        int pages = 0;
        lay_out("<p style=\"color: " + nest + "\">x</p>", &pages);
        check(pages >= 1, "deeply nested CSS functions lay out without overflowing the stack");
        std::string shallow;
        for (int i = 0; i < 8; ++i)
            shallow += "f(";
        shallow += "rgb(1,2,3)";
        for (int i = 0; i < 8; ++i)
            shallow += ")";
        pages = 0;
        lay_out("<p style=\"color: " + shallow + "; margin-top: 4px\">x</p>", &pages);
        check(pages >= 1, "...and ordinary nesting still parses");
    }

    // Twelve descendant parts against sixty nested divs, the leftmost of which
    // (a section) is not there: before it gives up, a backtracking matcher
    // tries every one of C(60, 11) ways to place the divs.
    {
        std::string h = "<html><head><style>section div div div div div div div div div div div p "
                        "{ color: red }</style></head><body>";
        for (int i = 0; i < 60; ++i)
            h += "<div class=\"d\">";
        h += "<p>deep</p><p>deeper</p>";
        for (int i = 0; i < 60; ++i)
            h += "</div>";
        h += "</body></html>";
        const double s = lay_out(h);
        printf("     descendant chain over nested divs: %.3f s\n", s);
        check(s < 2.0, "a long descendant selector over deep divs lays out at once");
    }

    // Thousands of tags that are never closed: each is an ancestor of every
    // later one.
    {
        std::string h = "<html><head><style>span { font-style: italic } font { color: blue }</style>"
                        "</head><body><p>";
        for (int i = 0; i < 4000; ++i)
            h += "<font><span>w ";
        h += "</p></body></html>";
        const double s = lay_out(h);
        printf("     4000 unclosed <font><span>: %.3f s\n", s);
        check(s < 5.0, "thousands of unclosed tags lay out in reasonable time");
    }

    // Tables nested far past the cap: no stack overflow, and the text is kept.
    {
        std::string h = "<html><body>";
        for (int i = 0; i < 5000; ++i)
            h += "<table><tr><td>";
        h += "innermost";
        for (int i = 0; i < 5000; ++i)
            h += "</td></tr></table>";
        h += "</body></html>";
        int pages = 0;
        const double s = lay_out(h, &pages);
        printf("     5000 nested tables: %.3f s, %d page(s)\n", s, pages);
        check(pages >= 1, "5000 nested tables lay out without overflowing the stack");
        check(s < 5.0, "...and in reasonable time: the tables past the cap are blocks");
    }

    // Colspans adding up (review 2026-11-02). Each is capped at 20480
    // caps it, but 10 KB of them made a grid of 2^32 slots: rows * columns
    // wrapped an int to 0 and the importer read an empty vector (an access
    // violation). Past the grid cap the table is read as no table.
    {
        std::string h = "<html><body><table><tr>";
        for (int i = 0; i < 102; ++i)
            h += "<td colspan=20480>x";
        h += "<td colspan=8192>last cell";
        for (int i = 0; i < 2047; ++i)
            h += "<tr>";
        h += "</table><p>after</p></body></html>";
        int pages = 0;
        const double s = lay_out(h, &pages);
        printf("     a grid of 2^32 slots: %.3f s, %d page(s)\n", s, pages);
        check(pages >= 1, "colspans that wrap rows * columns lay out");
        check(s < 2.0, "...at once: past the grid cap the table is blocks");
    }
    {
        // Below the wrap, only huge: 20 cells of 20480 over 11 rows was 4.5
        // million slots, each a cell with a block, and minutes to lay out.
        std::string h = "<html><body><table><tr>";
        for (int i = 0; i < 20; ++i)
            h += "<td colspan=20480>x";
        for (int i = 0; i < 10; ++i)
            h += "<tr><td>y";
        h += "</table></body></html>";
        const double s = lay_out(h);
        printf("     4.5 million grid slots: %.3f s\n", s);
        // (Seconds, where it was minutes: 2.5 of them with six other suites building
        // beside it, so the line is drawn well clear of a busy machine.)
        check(s < 15.0, "a grid past the cap lays out at once");
    }

    // A length past anything the reference can hold (review 2026-11-02): its fixed-point
    // lengths top out at ~3.3e7 px, DIL's double did not, and paginating walked to it a page
    // at a time -- a 60-byte chapter with cellpadding=1e12 was ~1e10 steps,
    // 1e30 never ended. Lengths are clamped to that range as read, and
    // the walk skips whole pages.
    {
        const char* const kHuge[] = {
            "<table cellpadding=1e12><tr><td>x</td></tr></table><p>after</p>",
            "<table cellspacing=1e13><tr><td>x</td></tr></table><p>after</p>",
            "<table cellpadding=1e30><tr><td>x</td></tr><tr><td>y</td></tr></table><p>after</p>",
            "<p style=\"margin-top:1e13px\">x</p><p style=\"margin-bottom:-1e13px\">y</p><p>after</p>",
            "<p style=\"text-indent:1e30px; margin-top:1e3em\">x</p><img src=a height=1e20><p>after</p>",
        };
        for (const char* body : kHuge)
        {
            const std::string h = std::string("<html><body>") + body + "</body></html>";
            int pages = 0;
            const double s = lay_out(h, &pages);
            printf("     %.40s...: %.3f s, %d page(s)\n", body, s, pages);
            check(pages >= 1 && s < 2.0, (std::string("a huge length lays out at once: ") + body).c_str());
        }
        // And when the page is smaller than its margins (a page that never
        // holds a line), which made the walk take every page there is.
        dil::doc::Document d;
        dil::doc::Options o;
        o.page_h = 40.0f;
        o.margin = 24.0f;
        d.set_options(o);
        const std::string h = "<html><body><table cellpadding=1e9><tr><td>x</td></tr></table>"
                              "<p>after</p></body></html>";
        const auto t0 = std::chrono::steady_clock::now();
        d.set_html(h.data(), h.data() + h.size());
        d.layout();
        const int pages = d.page_count();
        const double s = seconds_since(t0);
        printf("     pages smaller than their margins: %.3f s, %d page(s)\n", s, pages);
        check(pages >= 1 && s < 2.0, "a page that holds no line still lays out at once");
    }

    // Room shared out among thousands of columns (review 2026-11-03): the reference's
    // rounds, in doubles rather than fixed point, shrank geometrically for some
    // 37 rounds a column, each round over every column -- this 120-byte
    // chapter did not finish in a minute.
    {
        const std::string h = "<html><body><td><table><tr><td><table><tr><td>/><td colspan=\"20480\"><table><tr>"
                              "<td><table><tr><td colspan=10240>x</body></html>";
        int pages = 0;
        const double s = lay_out(h, &pages);
        printf("     width shared among 20480 columns: %.3f s, %d page(s)\n", s, pages);
        check(pages >= 1 && s < 2.0, "room is shared among thousands of columns at once");
    }

    // Tables that are siblings in the markup nest as laid out (review
    // 2026-11-03): each `</table><td>` opens another table inside the last
    // cell of the one before, past the parser's depth cap, and every level
    // doubled the layout -- 14 of them took 9 s.
    {
        std::string h = "<html><body>";
        for (int i = 0; i < 40; ++i)
            h += "<table><td></table><td>";
        for (int i = 0; i < 12; ++i)
            h += "<table><tr><td>";
        h += "innermost</body></html>";
        int pages = 0;
        const double s = lay_out(h, &pages);
        printf("     40 sibling tables nesting as laid out: %.3f s, %d page(s)\n", s, pages);
        check(pages >= 1 && s < 2.0, "tables nesting through sibling markup are capped as laid out");
    }

    // Pages shorter than a line (a reader window dragged small) make every
    // table restart on the next page and drop each row to it, laying all its
    // cells out again, nested tables and all: this markup twice was 13 s
    // (review 2026-11-03), a 20 KB chapter of it minutes. Past a budget the
    // retries are left out.
    {
        const std::string one = "><td></tr><td></tr<><td><table><tr><td colspan=\"67296\">he"
                                "<td colspan=\"4267296\"r><tr>d><tr>";
        const std::string h   = one + one;
        dil::doc::Document d;
        dil::doc::Options  o;
        o.font_px     = 12.0f;
        o.margin      = 7.0f;
        o.line_height = 3.0f;
        o.justify     = true;
        o.page_h      = 22.0f;
        d.set_options(o);
        const auto t0 = std::chrono::steady_clock::now();
        d.set_html(h.data(), h.data() + h.size());
        d.layout();
        const int    pages = d.page_count();
        const double s     = seconds_since(t0);
        printf("     wide tables on a page shorter than a line: %.3f s, %d page(s)\n", s, pages);
        check(pages >= 1 && s < 2.0, "tables on pages shorter than a line lay out in bounded time");
    }

    // rowspan="2147483647" in a later row (review 2026-11-03): the span is held
    // to the rows there are, so "e" in the third row starts one column on.
    {
        const std::string h = "<table><tr><td>a</td><td>b</td></tr>"
                              "<tr><td rowspan=\"2147483647\">c</td><td>d</td></tr>"
                              "<tr><td>e</td></tr></table>";
        dil::doc::Document d;
        d.set_html(h.data(), h.data() + h.size());
        std::vector<float> x;   // of each cell's line: a b c d e
        for (const dil::doc::BlockInfo& b : d.dump())
            if (b.len > 1)
                for (const dil::doc::LineInfo& l : b.lines)
                    x.push_back(l.x);
        check(x.size() == 5 && x[4] == x[3] && x[4] > x[2],
              "rowspan=\"2147483647\" past the first row spans the rows below it");
    }
    // A padding-* written with no value (review 2026-11-04b) is left alone.
    {
        const std::string h = "<p style=\"padding-left:; padding-top:; margin-left:; padding:\">x</p>"
                              "<p style=\"padding-left:4px\">y</p>";
        dil::doc::Document d;
        d.set_html(h.data(), h.data() + h.size());
        check(d.dump().size() >= 2, "padding-* with no value parses, and the paragraphs after it too");
    }
    // rgb() with a channel past any int (review 2026-11-04b). Seen in the
    // underline: with no GPU there is no glyph atlas, so no text is drawn.
    {
        const std::string h = "<span style=\"color: rgb(1e30, -1e30, 0); text-decoration: underline\">x</span>";
        dil::doc::Document d;
        d.set_html(h.data(), h.data() + h.size());
        dil::DrawList dl;
        dl.begin(dil::ClipRect{ 0.0f, 0.0f, 4000.0f, 4000.0f });
        d.draw_page(&dl, 0, dil::Vec2(0.0f, 0.0f), 1.0f);
        bool red = false;
        for (const dil::DrawVert& v : dl.vertices())
            red = red || v.col == 0xFF0000FFu;
        check(red, "rgb(1e30, -1e30, 0) is full red, the channels held to a byte");
    }
    // <font size> past an int (review 2026-11-04b): the largest and the smallest
    // size, not an overflow or "no size given".
    {
        const std::string h = "<p><font size=\"+99999999999\">a</font></p><p><font size=\"-255\">b</font></p>";
        dil::doc::Document d;
        d.set_html(h.data(), h.data() + h.size());
        std::vector<float> tall;
        for (const dil::doc::BlockInfo& b : d.dump())
            tall.push_back(b.bottom - b.top);
        check(tall.size() == 2 && tall[0] > 2.0f * tall[1],
              "<font size> past an int is held to the sizes there are");
    }
}

//-----------------------------------------------------------------------------
// The 2026-11-03 full pass: JPEG Huffman tables, the Canvas clip, hsla()
//-----------------------------------------------------------------------------

void test_review_1103b()
{
    // A DHT whose counts claim more codes than its lengths hold (255 codes of
    // one bit): the canonical codes ran past 2^len, and the fast table was
    // indexed past its end, into the table's other fields. Refused now.
    {
        std::vector<uint8_t> j = { 0xFF, 0xD8, 0xFF, 0xC4 };
        const int            len = 2 + 1 + 16 + 255;
        j.push_back((uint8_t)(len >> 8));
        j.push_back((uint8_t)len);
        j.push_back(0x00);   // DC table 0
        j.push_back(255);    // 255 codes of length 1
        for (int i = 1; i < 16; ++i)
            j.push_back(0);
        for (int i = 0; i < 255; ++i)
            j.push_back((uint8_t)i);
        j.push_back(0xFF);
        j.push_back(0xD9);
        std::vector<uint8_t> rgba;
        int                  w = 0, h = 0;
        std::string          error;
        const bool           ok = dil::decode_jpeg(j.data(), j.size(), rgba, w, h, error);
        check(!ok && error.find("Huffman") != std::string::npos,
              "a JPEG whose Huffman table holds more codes than fit is refused");
    }

    // An onPaint that clears and clips each frame and never restores: the clip
    // in force written again is the same clip, and a whole clear under it
    // drops what was drawn inside it. The clip chain grew by one a frame and
    // the ops by a frame's worth, all drawn again each time.
    {
        dil::Canvas        cv;
        dil::CanvasContext ctx = cv.getContext("2d");
        for (int frame = 0; frame < 50; ++frame)
        {
            ctx.clearRect(0, 0, 100, 100);
            ctx.beginPath();
            ctx.rect(10, 10, 50, 50);
            ctx.clip();
            ctx.fillRect(0, 0, 100, 100);
            ctx.fillRect(5, 5, 20, 20);
        }
        printf("     50 frames of clear, clip, fill: %d clip(s), %d op(s)\n", (int)cv.clip_count(),
               (int)cv.op_count());
        check(cv.clip_count() == 1, "a clip written again each frame stays one clip");
        check(cv.op_count() <= 3, "a whole clear under a clip drops what was drawn inside it");

        // Saved and restored, a narrower clip inside it, and the clear under
        // the outer one: everything goes but the clear itself.
        ctx.save();
        ctx.beginPath();
        ctx.rect(20, 20, 10, 10);
        ctx.clip();
        ctx.fillRect(0, 0, 100, 100);
        ctx.restore();
        ctx.clearRect(0, 0, 100, 100);
        check(cv.op_count() == 1, "a clear under a clip drops what a narrower clip inside it drew");
    }

    // hsla() of a hue past an int's reach, and of NaN: (int)h was undefined
    // there. Whole turns are red, as hue 0 is; NaN is taken as 0.
    {
        const dil::Color red = dil::hsla(0.0f, 1.0f, 0.5f, 1.0f);
        check(dil::hsla(1e10f, 1.0f, 0.5f, 1.0f).u32() == red.u32(), "hsla() of a hue of 1e10 turns is red");
        check(dil::hsla(-3.0f, 1.0f, 0.5f, 1.0f).u32() == red.u32(), "hsla() of -3 turns is red");
        check(dil::hsla(NAN, 1.0f, 0.5f, 1.0f).u32() == red.u32(), "hsla() of a NaN hue is hue 0");
        check(dil::hsla(0.0f, NAN, NAN, NAN).u32() == dil::Color::rgba(0, 0, 0, 0).u32(),
              "hsla() of NaN parts is transparent black, not undefined bytes");
    }
}

// A flattened curve stays within the path's tolerance. A quadratic's bound was
// half what it is: the polyline was up to twice as far from the curve as asked.
void test_curve_tolerance()
{
    dil::Path p;
    const dil::Vec2 a(0.0f, 0.0f), c(1000.0f, 2000.0f), e(2000.0f, 0.0f);
    p.move_to(a);
    p.quad_to(c, e);
    const dil::Vec2* line = p.contour(0);
    const int        n    = p.contour_size(0);
    double           worst = 0.0;
    for (int s = 0; s <= 4000; ++s)
    {
        const double t = s / 4000.0, u = 1.0 - t;
        const double x = u * u * a.x + 2.0 * u * t * c.x + t * t * e.x;
        const double y = u * u * a.y + 2.0 * u * t * c.y + t * t * e.y;
        double       best = 1e30;
        for (int i = 0; i + 1 < n; ++i)
        {
            const double ax = line[i].x, ay = line[i].y;
            const double dx = line[i + 1].x - ax, dy = line[i + 1].y - ay;
            double       k  = ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy);
            k = k < 0.0 ? 0.0 : (k > 1.0 ? 1.0 : k);
            const double ex = ax + dx * k - x, ey = ay + dy * k - y;
            best = fmin(best, sqrt(ex * ex + ey * ey));
        }
        worst = fmax(worst, best);
    }
    check(worst <= p.tolerance() * 1.05, "a flattened quadratic stays within the path's tolerance");
}

} // namespace

int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);

    // `probe <kind> <n>`: one hostile document, timed by phase, for finding
    // where the time goes. kind: tables, unclosed.
    if (argc == 4 && strcmp(argv[1], "probe") == 0)
    {
        dil::font::Face* f = dil::font::load_file("C:\\Windows\\Fonts\\arial.ttf");
        dil::font::set_default(f, 16.0f);
        dil::font::set_em_sizes(true);
        const int n = atoi(argv[3]);
        std::string h = "<html><body>";
        if (strcmp(argv[2], "tables") == 0)
        {
            for (int i = 0; i < n; ++i)
                h += "<table><tr><td>";
            h += "innermost";
        }
        else
        {
            h += "<p>";
            for (int i = 0; i < n; ++i)
                h += "<font><span>w ";
        }
        h += "</body></html>";
        dil::doc::Document d;
        d.set_html(h.data(), h.data() + h.size());
        const auto t1 = std::chrono::steady_clock::now();
        d.layout();
        printf("layout   %.3f s, %d page(s)\n", seconds_since(t1), d.page_count());
        return 0;
    }

    dil::font::Face* face = dil::font::load_file("C:\\Windows\\Fonts\\arial.ttf");
    if (!face)
    {
        printf("FAIL: arial.ttf did not load\n");
        return 1;
    }
    dil::font::set_default(face, 16.0f);

    test_pool();

    dil::font::set_em_sizes(true);
    test_doc();

    check(dil::i18n::plural_index(dil::i18n::PluralRule::OneOther, INT_MIN) == 1,
          "plural_index(INT_MIN) is the plural, not undefined behaviour");

    test_review_1103b();
    test_curve_tolerance();

    printf("\n%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
