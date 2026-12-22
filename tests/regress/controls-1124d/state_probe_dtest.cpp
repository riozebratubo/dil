// Controls review 2026-11-24d (pass 42): the state matrix. Every control is
// drawn at rest, under a resting mouse, held by the mouse, held and dragged
// off, held by a finger, with the keyboard on it, and disabled -- unchecked and
// checked. Prints how many pixels each state changes; a tool.
//   STATE_OUT=<dir> writes sheets of the cells as PNGs, STATE_TAG names them.
#include "state-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil_encode.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

using dil::test::Bitmap;
using dil::test::Screen;
using dil::PointerDevice;

namespace s1124d {

using P = ui::State1124d;
using S = Screen<P>;

struct Row { const char* name; bool checkable; };
static const Row kRows[] = {
#include "rows.txt"
};
static const int kRowCount = (int)(sizeof kRows / sizeof kRows[0]);
static const int kCw = 170, kCh = 64;

static dil::font::Face* face()
{
    static bool             tried = false;
    static dil::font::Face* f     = nullptr;
    if (!tried)
    {
        tried           = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 4; ++up)
            dir = dir.substr(0, dir.find_last_of("/\\"));
        f = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
    }
    return f;
}

static const uint8_t* px(const Bitmap& b, int x, int y) { return b.rgba.data() + ((size_t)y * b.w + x) * 4; }

// Pixels of cell (r, c) of `a` that differ from cell (r2, c2) of `b`.
static int cell_diff(const Bitmap& a, int r, int c, const Bitmap& b, int r2, int c2, int* worst = nullptr)
{
    int n = 0, w = 0;
    for (int y = 0; y < kCh; ++y)
        for (int x = 0; x < kCw; ++x)
        {
            const uint8_t* p = px(a, 20 + c * kCw + x, 10 + r * kCh + y);
            const uint8_t* q = px(b, 20 + c2 * kCw + x, 10 + r2 * kCh + y);
            int            m = 0;
            for (int k = 0; k < 3; ++k)
                m = std::max(m, abs((int)p[k] - (int)q[k]));
            if (m > 1) ++n;
            w = std::max(w, m);
        }
    if (worst) *worst = w;
    return n;
}

struct Sheet
{
    int                  cols, w, h;
    std::vector<uint8_t> rgba;
    explicit Sheet(int cols_) : cols(cols_), w(cols_ * kCw), h(kRowCount * kCh), rgba((size_t)w * h * 4, 255) {}
    void put(int r, int col, const Bitmap& b, int c)
    {
        for (int y = 0; y < kCh; ++y)
            memcpy(rgba.data() + ((size_t)(r * kCh + y) * w + col * kCw) * 4, px(b, 20 + c * kCw, 10 + r * kCh + y),
                   (size_t)kCw * 4);
    }
    void save(const char* what, bool dark)
    {
        const char* out = getenv("STATE_OUT");
        if (!out) return;
        const int half = (kRowCount + 1) / 2;
        for (int part = 0; part < 2; ++part)
        {
            const int            r0 = part * half, r1 = std::min(kRowCount, r0 + half);
            std::vector<uint8_t> png = dil::encode_png(rgba.data() + (size_t)r0 * kCh * w * 4, w, (r1 - r0) * kCh);
            char                 path[512];
            snprintf(path, sizeof path, "%s/%s-%s-%s-%d.png", out, getenv("STATE_TAG") ? getenv("STATE_TAG") : "x",
                     dark ? "dark" : "light", what, part);
            if (FILE* f = fopen(path, "wb"))
            {
                fwrite(png.data(), 1, png.size(), f);
                fclose(f);
            }
        }
    }
};

static dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 720.0f;
    o.height = (float)(10 + kRowCount * kCh + 10);
    o.scale  = 1.0f;
    return o;
}

static std::string id_of(int r, int c) { return "#r" + std::to_string(r) + "c" + std::to_string(c); }

static void one_theme(bool dark)
{
    ui::Theme::set_dark(dark);
    if (face())
        dil::font::set_default(face(), 16.0f);
    const char* th = dark ? "dark" : "light";
    Sheet off(7), on(5);   // rest hover press out touch focus disabled | rest hover press focus disabled
    Bitmap base;
    {
        S s(opts());
        s.frames(10);
        s.idle(3000);
        s.frames(10);
        base = s.grab();
        for (int r = 0; r < kRowCount; ++r)
        {
            off.put(r, 0, base, 0);
            off.put(r, 6, base, 1);
            int w = 0;
            printf("D %-5s %-13s disabled-vs-rest=%d", th, kRows[r].name, cell_diff(base, r, 1, base, r, 0, &w));
            printf("(%d)", w);
            if (kRows[r].checkable)
            {
                on.put(r, 0, base, 2);
                on.put(r, 4, base, 3);
                printf(" checked-vs-rest=%d checkedDisabled-vs-checked=%d checkedDisabled-vs-disabled=%d",
                       cell_diff(base, r, 2, base, r, 0), cell_diff(base, r, 3, base, r, 2),
                       cell_diff(base, r, 3, base, r, 1));
            }
            printf("\n");
        }
        // The keyboard walks the page: which cell lights up at each Tab.
        std::vector<int> seen((size_t)kRowCount * 4, 0);
        for (int i = 0; i < kRowCount * 3 + 6; ++i)
        {
            s.key(dil::keys::Key_Tab);
            s.advance(400);
            const Bitmap g = s.grab();
            int          hits = 0, hr = -1, hc = -1, hn = 0, hw = 0;
            for (int r = 0; r < kRowCount; ++r)
                for (int c = 0; c < 4; ++c)
                {
                    int wf = 0; const int n = cell_diff(g, r, c, base, r, c, &wf);
                    if (n > 0)
                    {
                        ++hits;
                        hr = r; hc = c; hn = n; hw = wf;
                    }
                }
            if (hits == 1)
            {
                if (!seen[(size_t)hr * 4 + hc])
                    printf("F %-5s %-13s c%d focus=%d/%d (tab %d)\n", th, kRows[hr].name, hc, hn, hw, i + 1);
                seen[(size_t)hr * 4 + hc] = 1;
                if (hc == 0) off.put(hr, 5, g, 0);
                if (hc == 2) on.put(hr, 3, g, 2);
            }
            else
                printf("F %-5s tab %d changed %d cells (last %s c%d)\n", th, i + 1, hits, hr >= 0 ? kRows[hr].name : "-", hc);
        }
        for (int r = 0; r < kRowCount; ++r)
            for (int c = 0; c < 4; c += 2)
                if ((c == 0 || kRows[r].checkable) && !seen[(size_t)r * 4 + c])
                    printf("F %-5s %-13s c%d NEVER showed the keyboard\n", th, kRows[r].name, c);
    }
    for (int r = 0; r < kRowCount; ++r)
        for (int c = 0; c < 4; c += 2)
        {
            if (c == 2 && !kRows[r].checkable) continue;
            const PointerDevice m = PointerDevice::Mouse;
            int hov = 0, prs = 0, prsH = 0, outB = 0, rel = 0, tch = 0, trel = 0, wh = 0, wp = 0, wph = 0, wt = 0;
            std::string chk0, chk1, chk2, downOut;
            float cx = 0, cy = 0;
            {
                S s(opts());
                s.frames(10);
                s.idle(3000);
                s.frames(10);
                const dil::Rect rc = s.find(id_of(r, c)).rect();
                cx = rc.x + rc.w * (std::string(kRows[r].name) == "TabBar" ? 0.75f : 0.5f);
                cy = rc.y + rc.h * 0.5f;
                chk0 = s.find(id_of(r, c)).prop("checked");
                s.hover(cx, cy);
                s.advance(500);
                Bitmap h = s.grab();
                hov = cell_diff(h, r, c, base, r, c, &wh);
                (c == 0 ? off : on).put(r, 1, h, c);
                s.press(0, cx, cy, m);
                s.advance(500);
                Bitmap p = s.grab();
                prs  = cell_diff(p, r, c, base, r, c, &wp);
                prsH = cell_diff(p, r, c, h, r, c, &wph);
                (c == 0 ? off : on).put(r, 2, p, c);
                // Dragged off, to the page's left margin.
                for (int k = 1; k <= 8; ++k)
                    s.move(0, cx + (5.0f - cx) * k / 8.0f, cy, m);
                s.advance(400);
                Bitmap o = s.grab();
                outB    = cell_diff(o, r, c, base, r, c);
                downOut = s.find(id_of(r, c)).prop("down");
                if (c == 0) off.put(r, 3, o, c);
                s.release(0, 5.0f, cy, m);
                s.hover(5.0f, 5.0f);
                s.advance(900);
                Bitmap e = s.grab();
                rel  = cell_diff(e, r, c, base, r, c);
                chk1 = s.find(id_of(r, c)).prop("checked");
            }
            {
                S s(opts());
                s.frames(10);
                s.idle(3000);
                s.frames(10);
                s.press(1, cx, cy);
                s.advance(500);
                Bitmap p = s.grab();
                tch = cell_diff(p, r, c, base, r, c, &wt);
                if (c == 0) off.put(r, 4, p, c);
                for (int k = 1; k <= 8; ++k)
                    s.move(1, cx + (5.0f - cx) * k / 8.0f, cy);
                s.release(1, 5.0f, cy);
                s.advance(900);
                Bitmap e = s.grab();
                trel = cell_diff(e, r, c, base, r, c);
                chk2 = s.find(id_of(r, c)).prop("checked");
            }
            printf("P %-5s %-13s c%d hover=%d/%d press=%d/%d press-vs-hover=%d/%d heldOutside=%d(down=%s) afterRelease=%d "
                   "touch=%d/%d afterTouch=%d checked %s>%s/%s\n",
                   th, kRows[r].name, c, hov, wh, prs, wp, prsH, wph, outB, downOut.c_str(), rel, tch, wt, trel, chk0.c_str(),
                   chk1.c_str(), chk2.c_str());
            fflush(stdout);
        }
    off.save("off", dark);
    on.save("on", dark);
}

DIL_TEST(State1124d, all)
{
    one_theme(false);
    one_theme(true);
    ui::Theme::set_dark(false);
}

} // namespace s1124d

// Held, dragged off, dragged back on, let go: a click (AbstractButton).
namespace s1124d {
DIL_TEST(State1124d, off_and_back)
{
    ui::Theme::set_dark(false);
    for (int dev = 0; dev < 2; ++dev)
        for (int r = 0; r < kRowCount; ++r)
        {
            if (!kRows[r].checkable) continue;
            for (int c = 0; c < 4; c += 2)
            {
                S s(opts());
                s.frames(5);
                const PointerDevice d  = dev ? PointerDevice::Mouse : PointerDevice::Touch;
                const dil::Rect     rc = s.find(id_of(r, c)).rect();
                const float         cx = rc.x + rc.w * 0.5f, cy = rc.y + rc.h * 0.5f;
                const std::string   a  = s.find(id_of(r, c)).prop("checked");
                s.press(dev ? 0 : 1, cx, cy, d);
                for (int k = 1; k <= 6; ++k) s.move(dev ? 0 : 1, cx, cy + (rc.h * 0.5f + 30.0f) * k / 6.0f, d);
                const std::string downOut = s.find(id_of(r, c)).prop("down");
                for (int k = 5; k >= 0; --k) s.move(dev ? 0 : 1, cx, cy + (rc.h * 0.5f + 30.0f) * k / 6.0f, d);
                const std::string downBack = s.find(id_of(r, c)).prop("down");
                s.release(dev ? 0 : 1, cx, cy, d);
                s.advance(300);
                printf("B %s %-13s c%d checked %s>%s downOut=%s downBack=%s\n", dev ? "mouse" : "touch", kRows[r].name, c,
                       a.c_str(), s.find(id_of(r, c)).prop("checked").c_str(), downOut.c_str(), downBack.c_str());
            }
        }
}
}
