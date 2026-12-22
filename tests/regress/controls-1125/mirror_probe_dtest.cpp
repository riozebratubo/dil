// Controls review 2026-11-25 (pass 43): the mirror oracle. Each cell is drawn
// left to right and right to left; the second, turned over, should be the first
// (but for glyphs, which no face draws here). A tool: prints what differs.
//   MIRROR_OUT=<dir> writes each differing cell as a PNG (LTR over RTL).
#include "mirror-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_text_edit.h"

#include <algorithm>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

using dil::test::Bitmap;
using dil::test::Screen;

namespace m1125 {

using P = ui::Mirror1125;
using S = Screen<P>;
static const char* kCells[] = {
#include "cells.txt"
};
static const int kCount = (int)(sizeof kCells / sizeof kCells[0]);
static const int kCw = 300, kCh = 170, kCols = 4;

static dil::font::Face* face()
{
    std::string dir = __FILE__;
    for (int up = 0; up < 4; ++up)
        dir = dir.substr(0, dir.find_last_of("/\\"));
    return dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
}

static dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = (float)(kCw * kCols);
    o.height = (float)(kCh * ((kCount + kCols - 1) / kCols));
    o.scale  = 1.0f;
    return o;
}

static const uint8_t* px(const Bitmap& b, int x, int y) { return b.rgba.data() + ((size_t)y * b.w + x) * 4; }

struct TextRect { float x, y, w, h; std::string what; };

static void walk(dil::Item* it, float cx, std::vector<TextRect>& out, bool rtl)
{
    if (!it || !it->effective_visible()) return;
    const bool text = dynamic_cast<dil::Text*>(it) || dynamic_cast<dil::TextInput*>(it);
    if (text && it->frame.w > 0 && it->frame.h > 0)
    {
        float x = it->frame.x - cx;
        if (rtl) x = kCw - x - it->frame.w;
        out.push_back({ x, it->frame.y, it->frame.w, it->frame.h, dynamic_cast<dil::Text*>(it) ? "Text" : "Input" });
    }
    if (const std::vector<dil::Item*>* kids = it->child_list())
        for (dil::Item* k : *kids)
            walk(k, cx, out, rtl);
}

static void run(bool with_face)
{
    if (with_face) { if (dil::font::Face* f = face()) dil::font::set_default(f, 16.0f); }
    Bitmap g[2];
    std::vector<std::vector<TextRect>> rects[2];
    for (int rtl = 0; rtl < 2; ++rtl)
    {
        S s(opts());
        if (rtl) s.call_with([](P& p, const dil::Ctx&) { p.set_flipped(true); });
        s.settle();
        s.frames(10);
        s.idle(3000);
        s.frames(10);
        g[rtl] = s.grab();
        rects[rtl].resize(kCount);
        for (int i = 0; i < kCount; ++i)
        {
            dil::Item* cell = s.find("#c" + std::to_string(i)).item();
            walk(cell, cell->frame.x, rects[rtl][i], rtl != 0);
        }
    }
    const char* out = getenv("MIRROR_OUT");
    for (int i = 0; i < kCount; ++i)
    {
        const int x0 = (i % kCols) * kCw, y0 = (i / kCols) * kCh;
        int n = 0, minx = kCw, maxx = -1, miny = kCh, maxy = -1;
        for (int y = 0; y < kCh; ++y)
            for (int x = 0; x < kCw; ++x)
            {
                const uint8_t* p = px(g[0], x0 + x, y0 + y);
                const uint8_t* q = px(g[1], x0 + kCw - 1 - x, y0 + y);
                int m = 0;
                for (int k = 0; k < 3; ++k) m = std::max(m, abs((int)p[k] - (int)q[k]));
                if (m > 6) { ++n; minx = std::min(minx, x); maxx = std::max(maxx, x); miny = std::min(miny, y); maxy = std::max(maxy, y); }
            }
        if (!with_face)
        {
            printf("M %-14s pixels=%d", kCells[i], n);
            if (n) printf(" box=(%d,%d)-(%d,%d)", minx, miny, maxx, maxy);
            printf("\n");
            // Text boxes: sorted, compared one to one.
            auto a = rects[0][i], b = rects[1][i];
            auto less = [](const TextRect& l, const TextRect& r) { return l.y != r.y ? l.y < r.y : l.x < r.x; };
            std::sort(a.begin(), a.end(), less);
            std::sort(b.begin(), b.end(), less);
            bool same = a.size() == b.size();
            for (size_t k = 0; same && k < a.size(); ++k)
                same = fabsf(a[k].x - b[k].x) < 0.75f && fabsf(a[k].y - b[k].y) < 0.75f && fabsf(a[k].w - b[k].w) < 0.75f &&
                       fabsf(a[k].h - b[k].h) < 0.75f;
            if (!same)
            {
                printf("T %-14s text boxes differ:\n", kCells[i]);
                for (auto& r : a) printf("    ltr %s %.1f,%.1f %.1fx%.1f\n", r.what.c_str(), r.x, r.y - y0, r.w, r.h);
                for (auto& r : b) printf("    rtl %s %.1f,%.1f %.1fx%.1f (mirrored back)\n", r.what.c_str(), r.x, r.y - y0, r.w, r.h);
            }
        }
        if (out && with_face)
        {
            std::vector<uint8_t> img((size_t)kCw * kCh * 2 * 4, 255);
            for (int y = 0; y < kCh; ++y)
            {
                memcpy(img.data() + (size_t)y * kCw * 4, px(g[0], x0, y0 + y), (size_t)kCw * 4);
                memcpy(img.data() + (size_t)(kCh + y) * kCw * 4, px(g[1], x0, y0 + y), (size_t)kCw * 4);
            }
            std::vector<uint8_t> png = dil::encode_png(img.data(), kCw, kCh * 2);
            char path[512];
            snprintf(path, sizeof path, "%s/%02d-%s.png", out, i, kCells[i]);
            if (FILE* f = fopen(path, "wb")) { fwrite(png.data(), 1, png.size(), f); fclose(f); }
        }
    }
    fflush(stdout);
}

DIL_TEST(Mirror1125, geometry) { run(false); }
DIL_TEST(Mirror1125, pictures) { run(true); }

} // namespace m1125
