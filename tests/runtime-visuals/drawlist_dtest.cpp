// The draw list's bookkeeping, on the CPU: what its commands and passes come
// out as, which is what every backend draws from. Each case is a bug the
// rendering review of 2026-10-25 found.
//
//   tests\runtime-visuals\drawlist-dtest.ps1
//
// Built against dil_draw.cpp, dil_gradient.cpp and dil_box_shadow.cpp with the GPU stubbed below:
// nothing is drawn, a texture is a number.
#include "dil/test/dil_test.h"

#include "dil/render/dil_box_shadow.h"
#include "dil/render/dil_draw.h"
#include "dil/render/dil_gpu.h"
#include "dil/render/dil_gradient.h"

#include <math.h>

#include <algorithm>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace dil {
namespace gpu {

int generation() { return 1; }

static TextureId g_next = 1;
TextureId create_texture(int, int, Format, const void*) { return g_next++; }
void update_texture(TextureId, int, int, int, int, Format, const void*) {}

} // namespace gpu
} // namespace dil

using namespace dil;

namespace {

const ClipRect kScreen{ 0.0f, 0.0f, 500.0f, 500.0f };

// The pass the command drawing `pass` back belongs to, and that command.
const DrawCmd* drawn_back(const DrawList& dl, int pass)
{
    for (const DrawCmd& c : dl.commands())
        if (c.tex_pass == pass)
            return &c;
    return nullptr;
}

} // namespace

// A recording made and replayed right after a span replay_fixed() wrote -- a
// Text drawn after a sliding page -- gets a command of its own: joined to the
// span's last one, move_replayed() moved its clip along with the page's and
// cut the Text off.
DIL_TEST(DrawList, recording_after_a_fixed_replay_keeps_its_own_command)
{
    DrawList dl;
    dl.begin(kScreen);

    DrawRecording page;
    {
        const RecordMark m = dl.record_begin();
        dl.push_clip(ClipRect{ 0.0f, 0.0f, 600.0f, 600.0f });   // the page's own clip, past the screen
        dl.add_rect_filled(Vec2(10.0f, 10.0f), Vec2(20.0f, 20.0f), 0xFF0000FFu);
        dl.pop_clip();
        VERIFY2(dl.record_end(m, Vec2(0.0f, 0.0f), page), "the page records");
    }
    const DrawList::ReplaySpan span = dl.replay_fixed(page, Vec2(0.0f, 0.0f));

    DrawRecording text;
    {
        const RecordMark m = dl.record_begin();
        dl.add_rect_filled(Vec2(450.0f, 10.0f), Vec2(470.0f, 20.0f), 0xFF00FF00u);
        VERIFY2(dl.record_end(m, Vec2(0.0f, 0.0f), text), "what follows records");
    }
    dl.replay(text, Vec2(0.0f, 0.0f));

    VERIFY2(span.ncmd == 1, "the page is one run");
    EXPECT2(dl.commands()[span.c0].elem_count == 6, "the page's command holds the page alone: " +
                                                       std::to_string(dl.commands()[span.c0].elem_count));

    // The page slides 200 px left: what came after it is not clipped with it.
    dl.move_replayed(page, span, Vec2(-200.0f, 0.0f));
    const DrawCmd& last = dl.commands().back();
    EXPECT2(last.elem_count == 6 && last.clip.x1 >= 470.0f,
            "what was drawn after the page keeps the screen's clip, x1 " + std::to_string(last.clip.x1));
}

namespace {

// Each triangle's clip, in the order drawn: what a backend draws, however the
// commands happen to be split.
std::vector<ClipRect> clip_per_triangle(const DrawList& dl)
{
    std::vector<ClipRect> out;
    for (const DrawCmd& c : dl.commands())
        for (uint32_t i = 0; i + 3 <= c.elem_count; i += 3)
            out.push_back(c.clip);
    return out;
}

// A container's paint: a background, then a child that clips itself.
void paint_card(DrawList& dl)
{
    dl.add_rect_filled(Vec2(40.0f, 40.0f), Vec2(300.0f, 300.0f), 0xFF202020u);
    dl.push_clip(ClipRect{ 100.0f, 100.0f, 400.0f, 400.0f });
    dl.add_rect_filled(Vec2(80.0f, 80.0f), Vec2(380.0f, 380.0f), 0xFF00FF00u);
    dl.pop_clip();
    dl.add_rect_filled(Vec2(10.0f, 260.0f), Vec2(290.0f, 290.0f), 0xFFFF0000u);
}

} // namespace

// A recording given up (the paint cache's record_drop(): one under it was
// made the same frame, or it is too big) leaves the list as painting it would
// have: the same vertices and indices, each triangle under the clip in force
// then -- not under the lifted clip the recording was painted beneath.
DIL_TEST(DrawList, a_recording_given_up_is_drawn_as_painting_it_draws)
{
    const ClipRect around{ 50.0f, 50.0f, 250.0f, 250.0f };

    DrawList painted;
    painted.begin(kScreen);
    painted.add_rect_filled(Vec2(0.0f, 0.0f), Vec2(5.0f, 5.0f), 0xFFFFFFFFu);
    painted.push_clip(around);
    paint_card(painted);
    painted.pop_clip();

    DrawList dropped;
    dropped.begin(kScreen);
    dropped.add_rect_filled(Vec2(0.0f, 0.0f), Vec2(5.0f, 5.0f), 0xFFFFFFFFu);
    dropped.push_clip(around);
    const RecordMark m = dropped.record_begin();
    paint_card(dropped);
    dropped.record_drop(m);
    dropped.pop_clip();

    VERIFY2(painted.vertices().size() == dropped.vertices().size() && painted.indices() == dropped.indices(),
            "the same geometry");
    for (size_t i = 0; i < painted.vertices().size(); ++i)
        VERIFY2(painted.vertices()[i].pos.x == dropped.vertices()[i].pos.x &&
                    painted.vertices()[i].pos.y == dropped.vertices()[i].pos.y,
                "vertex " + std::to_string(i) + " where painting puts it");
    const std::vector<ClipRect> a = clip_per_triangle(painted), b = clip_per_triangle(dropped);
    VERIFY2(a.size() == b.size(), "the same triangles");
    for (size_t i = 0; i < a.size(); ++i)
        EXPECT2(a[i].x0 == b[i].x0 && a[i].y0 == b[i].y0 && a[i].x1 == b[i].x1 && a[i].y1 == b[i].y1,
                "triangle " + std::to_string(i) + " clipped as painted: " + std::to_string(b[i].x0) + "," +
                    std::to_string(b[i].y0) + " " + std::to_string(b[i].x1) + "," + std::to_string(b[i].y1));

    // Drawn after it, under the same clip: still clipped as it should be.
    dropped.push_clip(around);
    dropped.add_rect_filled(Vec2(0.0f, 0.0f), Vec2(400.0f, 400.0f), 0xFF0000FFu);
    dropped.pop_clip();
    const DrawCmd& last = dropped.commands().back();
    EXPECT2(last.clip.x0 == 50.0f && last.clip.x1 == 250.0f, "what follows keeps the clip in force");
}

// An app's Settings > Features page showed its scrolled content over the
// header and the tab buttons while the mouse moved over it (2026-11-06). The
// page was being recorded (an outer item), a sibling before the Flickable
// had drawn under that recording's lifted clip, and the Flickable's content
// then recorded in turn under its own clip and gave up (record_drop()). Its
// first triangles joined the sibling's command, which has the same lifted
// clip; record_drop() skipped that command as one that began before the
// recording, so the content kept the lifted clip and, when the outer one gave
// up, took the whole window's instead of the Flickable's.
DIL_TEST(DrawList, a_recording_given_up_inside_another_keeps_the_clip_it_was_drawn_under)
{
    const ClipRect flick{ 100.0f, 100.0f, 400.0f, 300.0f };

    DrawList painted;
    painted.begin(kScreen);
    painted.add_rect_filled(Vec2(10.0f, 10.0f), Vec2(60.0f, 60.0f), 0xFFFFFFFFu);   // the sibling
    painted.push_clip(flick);
    painted.add_rect_filled(Vec2(50.0f, 50.0f), Vec2(450.0f, 450.0f), 0xFF00FF00u);   // scrolled content
    painted.pop_clip();

    DrawList dropped;
    dropped.begin(kScreen);
    const RecordMark outer = dropped.record_begin();
    dropped.add_rect_filled(Vec2(10.0f, 10.0f), Vec2(60.0f, 60.0f), 0xFFFFFFFFu);
    dropped.push_clip(flick);
    const RecordMark inner = dropped.record_begin();
    dropped.add_rect_filled(Vec2(50.0f, 50.0f), Vec2(450.0f, 450.0f), 0xFF00FF00u);
    dropped.record_drop(inner);
    dropped.pop_clip();
    dropped.record_drop(outer);

    const std::vector<ClipRect> a = clip_per_triangle(painted), b = clip_per_triangle(dropped);
    VERIFY2(a.size() == b.size(), "the same triangles");
    for (size_t i = 0; i < a.size(); ++i)
        EXPECT2(a[i].x0 == b[i].x0 && a[i].y0 == b[i].y0 && a[i].x1 == b[i].x1 && a[i].y1 == b[i].y1,
                "triangle " + std::to_string(i) + " clipped as painted: " + std::to_string(b[i].x0) + "," +
                    std::to_string(b[i].y0) + " " + std::to_string(b[i].x1) + "," + std::to_string(b[i].y1));
}

// No backend makes a layer texture past 4096 a side: a box bigger than that
// is drawn scaled into one that size, so its viewport is the texture's.
DIL_TEST(DrawList, a_layer_past_4096_is_drawn_into_one_that_size)
{
    DrawList dl;
    dl.begin(ClipRect{ 0.0f, 0.0f, 6000.0f, 200.0f });
    const int pass = dl.begin_layer(ClipRect{ 0.0f, 0.0f, 6000.0f, 100.0f });
    dl.add_rect_filled(Vec2(0.0f, 0.0f), Vec2(6000.0f, 100.0f), 0xFF0000FFu);
    dl.end_layer(pass, EffectParams{}, 1.0f);

    const DrawPass& p = dl.passes()[(size_t)pass];
    EXPECT2(p.tex_w == 4096 && p.tex_h == 100,
            "texture " + std::to_string(p.tex_w) + " x " + std::to_string(p.tex_h) + ", want 4096 x 100");
    // ...and it is still drawn back over the whole box.
    const DrawCmd* back = drawn_back(dl, pass);
    VERIFY2(back != nullptr, "the layer is drawn back");
    const DrawVert& v2 = dl.vertices()[dl.indices()[back->idx_offset + 2]];
    EXPECT2(v2.pos.x == 6000.0f && v2.pos.y == 100.0f, "drawn back over 6000 x 100");

    // One that fits is left alone.
    dl.begin(kScreen);
    const int small = dl.begin_layer(ClipRect{ 0.0f, 0.0f, 300.0f, 100.0f });
    dl.end_layer(small, EffectParams{}, 1.0f);
    EXPECT2(dl.passes()[(size_t)small].tex_w == 0, "a layer under 4096 keeps the box's own size");
}

// A blend mode that reads the backdrop is done over one flat quad. A layer
// drawn back through a rounded clip (or a projection, or an effect variant)
// is drawn into one more layer first, with no blend, and that layer is what
// is blended -- the clip kept, and drawn before what reads it.
DIL_TEST(DrawList, a_shader_blend_over_a_rounded_clip_gets_a_layer_of_its_own)
{
    DrawList dl;
    dl.begin(kScreen);
    const int pass = dl.begin_layer(ClipRect{ 10.0f, 10.0f, 110.0f, 110.0f });
    dl.add_rect_filled(Vec2(10.0f, 10.0f), Vec2(110.0f, 110.0f), 0xFF0000FFu);
    LayerBack back;
    back.blend      = BlendMode::Overlay;
    back.round_clip = true;
    back.clip       = ClipRect{ 10.0f, 10.0f, 110.0f, 110.0f };
    back.radii      = Corners(12.0f);
    dl.end_layer(pass, EffectParams{}, 0.5f, nullptr, &back);

    VERIFY2(dl.passes().size() == 3, "the screen, the layer and the one around it: " +
                                         std::to_string(dl.passes().size()));
    const int wrap = 2;
    const DrawCmd* inner = drawn_back(dl, pass);
    const DrawCmd* outer = drawn_back(dl, wrap);
    VERIFY2(inner && outer, "both are drawn back");
    EXPECT2(inner->pass == wrap && inner->variant == Variant::RoundClip && inner->blend == BlendMode::Normal,
            "the layer is drawn back through its clip, unblended, into the one around it");
    EXPECT2(outer->pass == 0 && outer->variant == Variant::None && outer->blend == BlendMode::Overlay,
            "the one around it is what is blended onto the screen");
    EXPECT2(dl.passes()[(size_t)pass].depth > dl.passes()[(size_t)wrap].depth,
            "the layer is drawn before the one that reads it");
    // The opacity is the outer one's, once.
    const DrawVert& iv = dl.vertices()[dl.indices()[inner->idx_offset]];
    const DrawVert& ov = dl.vertices()[dl.indices()[outer->idx_offset]];
    EXPECT2((iv.col >> 24) == 255 && (ov.col >> 24) == 128, "faded once, as it is blended");

    // A plain blended layer is drawn back as it always was.
    dl.begin(kScreen);
    const int plain = dl.begin_layer(ClipRect{ 10.0f, 10.0f, 110.0f, 110.0f });
    LayerBack just;
    just.blend = BlendMode::Overlay;
    dl.end_layer(plain, EffectParams{}, 1.0f, nullptr, &just);
    EXPECT2(dl.passes().size() == 2 && drawn_back(dl, plain)->blend == BlendMode::Overlay,
            "no extra layer for a blend alone");
}

// More distinct gradients in one frame than one ramp texture holds (64): none
// of the rows a command already drew from is baked over -- the atlas grows a
// texture of rows instead -- and once those lists are rendered, the rows are
// reused rather than the atlas growing on.
DIL_TEST(Gradient, rows_drawn_from_are_not_recoloured)
{
    auto draw = [](DrawList& dl, int n, uint32_t seed, std::set<std::pair<TextureId, float>>& seen) {
        bool unique = true;
        for (int i = 0; i < n; ++i)
        {
            GradientStop stops[2] = { { 0.0f, 0xFF000000u | (seed + (uint32_t)i) }, { 1.0f, 0xFFFFFFFFu } };
            GradientSpec g;
            g.p0    = Vec2(0.0f, 0.0f);
            g.p1    = Vec2(10.0f, 0.0f);
            g.stops = stops;
            g.count = 2;
            DrawIdx mark = 0;
            if (!begin_gradient(dl, g, mark))
                return false;
            dl.add_rect_filled(Vec2((float)i, 0.0f), Vec2((float)i + 1.0f, 10.0f), 0xFFFFFFFFu, 1.0f);
            end_gradient(dl, g, mark);
            const DrawCmd& c = dl.commands().back();
            const float    row = dl.variant_params()[(size_t)c.vparams].p[2];
            unique = seen.insert({ c.tex, row }).second && unique;
        }
        return unique;
    };

    DrawList dl;
    dl.begin(kScreen);
    std::set<std::pair<TextureId, float>> first;
    EXPECT2(draw(dl, 100, 0x000100u, first), "100 gradients in one frame each have a row of their own");

    // Two lists on, the first frame's rows are free again: 100 more fit in the
    // textures there are.
    DrawList other;
    other.begin(kScreen);
    dl.begin(kScreen);
    std::set<std::pair<TextureId, float>> second;
    EXPECT2(draw(dl, 100, 0x010000u, second), "100 new gradients a later frame, each its own row");
    std::set<TextureId> texs;
    for (const auto& r : first)
        texs.insert(r.first);
    for (const auto& r : second)
        texs.insert(r.first);
    EXPECT2(texs.size() == 2, "two textures of rows, reused: " + std::to_string(texs.size()));
}

namespace {

// How much a draw list covers: every triangle's area times the mean of its
// corners' alpha (the fringe fades linearly across its triangles).
double coverage(const DrawList& dl)
{
    const std::vector<DrawVert>& v = dl.vertices();
    const std::vector<DrawIdx>&  ix = dl.indices();
    double sum = 0.0;
    for (size_t i = 0; i + 2 < ix.size(); i += 3)
    {
        const DrawVert &a = v[ix[i]], &b = v[ix[i + 1]], &c = v[ix[i + 2]];
        const double area = fabs((b.pos.x - a.pos.x) * (c.pos.y - a.pos.y) - (c.pos.x - a.pos.x) * (b.pos.y - a.pos.y)) * 0.5;
        sum += area * ((a.col >> 24) + (b.col >> 24) + (c.col >> 24)) / (3.0 * 255.0);
    }
    return sum;
}

} // namespace

// A rounded corner and a circle cover their own area: with every point of the
// polygon on the circle each chord cut inside it, 2.3 px^2 short a corner of
// radius 8 (drawn nearly flat, and a layer shadow cast from it levels light).
DIL_TEST(DrawList, rounded_shapes_keep_their_area)
{
    DrawList dl;
    dl.begin(kScreen);
    dl.add_rect_filled(Vec2(20.0f, 20.0f), Vec2(80.0f, 60.0f), 0xFF000000u, Corners(8.0f));
    const double want = 60.0 * 40.0 - (4.0 - 3.14159265) * 64.0;
    EXPECT2(fabs(coverage(dl) - want) < 0.6, "a 60 x 40 rectangle, corners of 8, covers " +
                                                 std::to_string(coverage(dl)) + " px^2; want " + std::to_string(want));

    DrawList ci;
    ci.begin(kScreen);
    ci.add_circle_filled(Vec2(100.0f, 100.0f), 10.0f, 0xFF000000u);
    const double disc = 3.14159265 * 100.0;
    EXPECT2(fabs(coverage(ci) - disc) < 0.4, "a circle of radius 10 covers " + std::to_string(coverage(ci)) +
                                                 " px^2; want " + std::to_string(disc));
}

namespace {

// How many triangles of `dl` cover each pixel centre of a w x h screen: a
// hair off the centre, and only well inside a triangle, so a point on an edge
// two triangles share -- which a rasteriser gives to one of them -- is not
// counted for both. With `edges`, a point on an edge counts for every
// triangle it is an edge of: what is covered at all.
std::vector<int> times_drawn(const DrawList& dl, int w, int h, bool edges = false)
{
    const double in = edges ? -1e-5 : 1e-5;
    std::vector<int>             cnt((size_t)w * (size_t)h, 0);
    const std::vector<DrawVert>& v  = dl.vertices();
    const std::vector<DrawIdx>&  ix = dl.indices();
    for (size_t i = 0; i + 2 < ix.size(); i += 3)
    {
        const Vec2   a = v[ix[i]].pos, b = v[ix[i + 1]].pos, c = v[ix[i + 2]].pos;
        const double d = (double)(b.y - c.y) * (a.x - c.x) + (double)(c.x - b.x) * (a.y - c.y);
        if (fabs(d) < 1e-12)
            continue;
        const int x0 = std::max(0, (int)floorf(std::min(a.x, std::min(b.x, c.x))));
        const int x1 = std::min(w, (int)ceilf(std::max(a.x, std::max(b.x, c.x))));
        const int y0 = std::max(0, (int)floorf(std::min(a.y, std::min(b.y, c.y))));
        const int y1 = std::min(h, (int)ceilf(std::max(a.y, std::max(b.y, c.y))));
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
            {
                const double px = x + 0.5 + 0.000137, py = y + 0.5 + 0.000291;
                const double wa = ((double)(b.y - c.y) * (px - c.x) + (double)(c.x - b.x) * (py - c.y)) / d;
                const double wb = ((double)(c.y - a.y) * (px - c.x) + (double)(a.x - c.x) * (py - c.y)) / d;
                if (wa > in && wb > in && 1.0 - wa - wb > in)
                    ++cnt[(size_t)y * (size_t)w + (size_t)x];
            }
    }
    return cnt;
}

// The 32-pixel tiles the boxes of `dl`'s triangles cover, all told: what the
// damage tracker walks for them every frame, and near what a tiling GPU bins.
size_t tile_visits(const DrawList& dl)
{
    const std::vector<DrawVert>& v  = dl.vertices();
    const std::vector<DrawIdx>&  ix = dl.indices();
    size_t                       n  = 0;
    for (size_t i = 0; i + 2 < ix.size(); i += 3)
    {
        const Vec2  a = v[ix[i]].pos, b = v[ix[i + 1]].pos, c = v[ix[i + 2]].pos;
        const float x0 = std::min(a.x, std::min(b.x, c.x)), x1 = std::max(a.x, std::max(b.x, c.x));
        const float y0 = std::min(a.y, std::min(b.y, c.y)), y1 = std::max(a.y, std::max(b.y, c.y));
        if (x1 <= x0 || y1 <= y0)
            continue;
        n += (size_t)((int)(x1 / 32.0f) - (int)(x0 / 32.0f) + 1) * (size_t)((int)(y1 / 32.0f) - (int)(y0 / 32.0f) + 1);
    }
    return n;
}

} // namespace

// Review 2026-11-15c. A Rectangle with a border and a radius no larger than
// it -- the inner outline a square corner under a round one -- paints every
// pixel once. Its fill's edge went round each such corner the wrong way, and
// the triangles filling towards it turned over: a translucent fill was
// blended three times along a line from the first corner to each of them.
DIL_TEST(DrawList, a_bordered_fill_is_drawn_once)
{
    int shapes = 0, twice = 0;
    for (int k = 0; k < 300; ++k)
    {
        const float   w = 20.0f + (float)((k * 37) % 400), h = 20.0f + (float)((k * 91) % 300);
        const float   bw = 1.0f + (float)(k % 6);
        const Corners r((float)((k * 13) % 9), (float)((k * 7) % 12), (float)((k * 29) % 30), (float)((k * 3) % 5));
        DrawList dl;
        dl.begin(kScreen);
        if (!dl.add_rect_bordered(Vec2(10.25f, 20.5f), Vec2(10.25f + w, 20.5f + h), r, bw, 0x403366CCu, 0xFF000000u))
            continue;
        ++shapes;
        for (int n : times_drawn(dl, 500, 400))
            twice += n > 1;
    }
    VERIFY2(shapes > 200, "the shapes were drawn");
    EXPECT2(twice == 0, std::to_string(twice) + " pixels of " + std::to_string(shapes) +
                            " bordered rectangles are drawn more than once");

    // The plain fills too, whatever their corners.
    twice = 0;
    for (int k = 0; k < 200; ++k)
    {
        DrawList dl;
        dl.begin(kScreen);
        const Corners r((float)((k * 13) % 60), (float)((k * 7) % 45), (float)((k * 29) % 80), (float)((k * 3) % 20));
        if (k % 2)
            dl.add_rect_filled(Vec2(10.25f, 20.5f), Vec2(30.25f + (float)((k * 37) % 400), 40.5f + (float)((k * 91) % 300)),
                               0x403366CCu, r);
        else
            dl.add_circle_filled(Vec2(250.0f, 200.0f), 1.0f + (float)(k % 180), 0x403366CCu);
        for (int n : times_drawn(dl, 500, 400))
            twice += n > 1;
    }
    EXPECT2(twice == 0, std::to_string(twice) + " pixels of the plain fills are drawn more than once");
}

// A gradient at an angle paints every pixel once too. Its first and last stop
// lie exactly on two corners of the box, and the vertex put on each side where
// a stop crosses it came out a hair from the corner: nearer than the corner
// moves when the outline is drawn half a pixel in, so the inner outline
// folded back over itself and a sliver along that side was filled twice.
DIL_TEST(DrawList, an_angled_gradient_is_drawn_once)
{
    int twice = 0, shapes = 0;
    for (int k = 0; k < 240; ++k)
    {
        const float        w = 20.0f + (float)((k * 37) % 400), h = 20.0f + (float)((k * 91) % 300);
        const GradientStop st[3] = { { 0.0f, 0x403366CCu },
                                     { 0.03f + 0.94f * (float)((k * 17) % 100) / 100.0f, 0x40CC6633u },
                                     { 1.0f, 0x403366CCu } };
        Gradient g;
        g.stops = st;
        g.count = 3;
        g.angle = (float)((k * 53) % 360) + 0.5f;
        const Corners r(k % 3 ? (float)((k * 13) % 30) : 0.0f, (float)((k * 7) % 9), 0.0f, k % 2 ? (float)((k * 3) % 50) : 0.0f);
        DrawList dl;
        dl.begin(kScreen);
        dl.add_rect_gradient(Vec2(10.25f, 20.5f), Vec2(10.25f + w, 20.5f + h), g, r);
        ++shapes;
        for (int n : times_drawn(dl, 500, 400))
            twice += n > 1;
    }
    EXPECT2(twice == 0, std::to_string(twice) + " pixels of " + std::to_string(shapes) +
                            " angled gradients are drawn more than once");
}

// A rounded shape is not cut into a fan from its first corner: every triangle
// of one reached right across the shape, each walked through every tile under
// its box by the damage tracker every frame (a card as wide as the screen:
// 2700 tile visits for the 1000 this leaves it).
DIL_TEST(DrawList, a_wide_rounded_fill_is_not_a_fan_of_slivers)
{
    DrawList dl;
    dl.begin(kScreen);
    dl.add_rect_filled(Vec2(10.0f, 20.0f), Vec2(490.0f, 180.0f), 0xFF3366CCu, Corners(30.0f));
    const size_t box = 16 * 6;   // the tiles the card itself lies on
    EXPECT2(tile_visits(dl) < 6 * box, "a 480 x 160 card's triangles visit " + std::to_string(tile_visits(dl)) +
                                           " tiles; it lies on " + std::to_string(box));
    // ...and is still the card: the same area, every pixel once.
    const double want = 480.0 * 160.0 - (4.0 - 3.14159265) * 900.0;
    EXPECT2(fabs(coverage(dl) - want) < 1.0, "it covers " + std::to_string(coverage(dl)) + " px^2; want " +
                                                 std::to_string(want));
    int twice = 0, inside = 0;
    for (int n : times_drawn(dl, 500, 500))
    {
        twice += n > 1;
        inside += n > 0;
    }
    EXPECT2(twice == 0 && inside > 76000, std::to_string(inside) + " pixels drawn, " + std::to_string(twice) + " twice");
}

// The four corners of a rounded rectangle are cut into the same number of
// segments: a quarter turn worked out in floats came to a hair over a
// quarter, and one corner of four got a segment more than the others.
DIL_TEST(DrawList, the_corners_of_a_rounded_rectangle_mirror_each_other)
{
    for (float r : { 2.0f, 4.0f, 6.0f, 8.0f, 10.5f, 12.0f, 16.0f, 21.0f, 24.0f, 31.5f, 42.0f })
    {
        DrawList dl;
        dl.begin(kScreen);
        dl.add_rect_filled(Vec2(20.0f, 20.0f), Vec2(320.0f, 220.0f), 0xFF000000u, Corners(r));
        const std::vector<DrawVert>& v = dl.vertices();
        int lone = 0;
        for (const DrawVert& p : v)
        {
            bool across = false, below = false;
            for (const DrawVert& q : v)
            {
                across = across || (fabsf(q.pos.x - (340.0f - p.pos.x)) < 0.01f && fabsf(q.pos.y - p.pos.y) < 0.01f);
                below  = below || (fabsf(q.pos.x - p.pos.x) < 0.01f && fabsf(q.pos.y - (240.0f - p.pos.y)) < 0.01f);
            }
            lone += !(across && below);
        }
        EXPECT2(lone == 0, "radius " + std::to_string(r) + ": " + std::to_string(lone) + " of " +
                               std::to_string(v.size()) + " vertices have no mirror image");
    }
}

// A plain rectangle turned by quarter turns is as upright as it was, and is
// drawn the way an upright one is: four corners, no fringe. sinf(pi) is not
// 0, so a half turn was "a rotation" and its rectangles went through the
// anti-aliased path -- a control turned 180 (a chevron flipped open, a mirrored
// arrow) or 90 drew its one-pixel lines two grey pixels wide where the same
// control upright draws one sharp one (review 2026-11-15d, found by drawing
// every control turned and comparing it with itself).
DIL_TEST(DrawList, a_quarter_turn_keeps_a_rectangle_sharp)
{
    for (float deg : { 90.0f, 180.0f, 270.0f, -90.0f, -180.0f, 360.0f, 450.0f, 90.0f * 57.29578f / 57.2957795f })
    {
        const Mat2D m = Mat2D::rotation(deg);
        EXPECT2(m.keeps_rects(), std::to_string(deg) + " degrees is a quarter turn, exactly");
        DrawList dl;
        dl.begin(kScreen);
        dl.push_transform(Mat2D::around(Vec2(200.0f, 150.0f), m));
        dl.add_rect_filled(Vec2(180.5f, 149.0f), Vec2(260.0f, 150.5f), 0xFF000000u, Corners());
        dl.pop_transform();
        EXPECT2(dl.vertices().size() == 4, std::to_string(deg) + " degrees: a plain rectangle is " +
                                               std::to_string(dl.vertices().size()) + " vertices, not 4");
        // On the half and whole pixels it was written on, not beside them.
        for (const DrawVert& v : dl.vertices())
            EXPECT2(v.pos.x * 2.0f == floorf(v.pos.x * 2.0f) && v.pos.y * 2.0f == floorf(v.pos.y * 2.0f),
                    std::to_string(deg) + " degrees: a corner at " + std::to_string(v.pos.x) + ", " + std::to_string(v.pos.y));
    }
    // Any other angle is a rotation still, and fringed.
    for (float deg : { 1.0f, 45.0f, 89.9f, 179.5f })
    {
        const Mat2D m = Mat2D::rotation(deg);
        EXPECT2(!m.keeps_rects(), std::to_string(deg) + " degrees is no quarter turn");
        EXPECT2(fabsf(m.a - cosf(deg * 0.017453293f)) < 1e-6f && fabsf(m.b - sinf(deg * 0.017453293f)) < 1e-6f,
                std::to_string(deg) + " degrees is that angle");
        DrawList dl;
        dl.begin(kScreen);
        dl.push_transform(Mat2D::around(Vec2(200.0f, 150.0f), m));
        dl.add_rect_filled(Vec2(180.5f, 149.0f), Vec2(260.0f, 150.5f), 0xFF000000u, Corners());
        dl.pop_transform();
        EXPECT2(dl.vertices().size() > 4, std::to_string(deg) + " degrees: a turned rectangle keeps its soft edge");
    }
}

// A Rectangle's layer shadow drawn under its own opaque fill is a frame round
// the part the fill hides, not the whole quad: every pixel of it runs the
// Gaussian's integral, to be painted over.
DIL_TEST(BoxShadow, what_the_rectangle_covers_is_not_shaded)
{
    auto area = [](const DrawList& dl) {
        const std::vector<DrawVert>& v  = dl.vertices();
        const std::vector<DrawIdx>&  ix = dl.indices();
        double sum = 0.0;
        for (size_t i = 0; i + 2 < ix.size(); i += 3)
        {
            const Vec2 a = v[ix[i]].pos, b = v[ix[i + 1]].pos, c = v[ix[i + 2]].pos;
            sum += fabs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) * 0.5;
        }
        return sum;
    };
    const Vec2 a(40.0f, 40.0f), b(440.0f, 340.0f);
    DrawList whole, framed;
    whole.begin(kScreen);
    draw_gaussian_shadow(whole, a, b, Corners(16.0f), 12.0f, Vec2(0.0f, 4.0f), 0x80000000u);
    framed.begin(kScreen);
    draw_gaussian_shadow(framed, a, b, Corners(16.0f), 12.0f, Vec2(0.0f, 4.0f), 0x80000000u, true);
    EXPECT2(area(framed) < 0.3 * area(whole), "the frame is " + std::to_string(area(framed)) + " px^2 of the quad's " +
                                                   std::to_string(area(whole)));

    // The hole is inside the rectangle's opaque part: every pixel the frame
    // leaves out is one the fill covers, its rounded corners and its
    // anti-aliased edge included; and nothing of the frame is drawn twice.
    DrawList fill;
    fill.begin(kScreen);
    fill.add_rect_filled(a, b, 0xFF3366CCu, Corners(16.0f));
    const std::vector<int> sh = times_drawn(framed, 500, 500), all = times_drawn(whole, 500, 500);
    const std::vector<int> shown = times_drawn(framed, 500, 500, true);
    std::vector<int>       solid(500 * 500, 0);
    {
        // Opaque where a triangle of three opaque corners covers the pixel.
        DrawList core;
        core.begin(kScreen);
        const std::vector<DrawVert>& v  = fill.vertices();
        const std::vector<DrawIdx>&  ix = fill.indices();
        for (size_t i = 0; i + 2 < ix.size(); i += 3)
            if ((v[ix[i]].col >> 24) == 0xFFu && (v[ix[i + 1]].col >> 24) == 0xFFu && (v[ix[i + 2]].col >> 24) == 0xFFu)
            {
                core.prim_begin();
                const DrawIdx at = core.vtx_index();
                for (int k = 0; k < 3; ++k)
                    core.prim_vtx(v[ix[i + (size_t)k]].pos, Vec2(0.0f, 0.0f), 0xFFFFFFFFu);
                core.prim_idx(at);
                core.prim_idx(at + 1);
                core.prim_idx(at + 2);
                core.prim_end();
            }
        solid = times_drawn(core, 500, 500, true);
    }
    int bare = 0, twice = 0;
    for (size_t i = 0; i < sh.size(); ++i)
    {
        bare += all[i] > 0 && shown[i] == 0 && solid[i] == 0;
        twice += sh[i] > 1;
    }
    EXPECT2(bare == 0, std::to_string(bare) + " pixels of the shadow are left out where the fill is not opaque");
    EXPECT2(twice == 0, std::to_string(twice) + " pixels of the frame are drawn twice");

    // Thrown further than its own reach, the hole would cut the quad's edge:
    // drawn whole then.
    DrawList far_off;
    far_off.begin(kScreen);
    draw_gaussian_shadow(far_off, a, b, Corners(16.0f), 4.0f, Vec2(60.0f, 0.0f), 0x80000000u, true);
    EXPECT2(far_off.indices().size() == 6, "a shadow thrown past its box is one quad");
}

// The damage tracker under a scroll: once most of the screen changes, a few
// frames are taken as all changed without hashing them, the frame after is
// all changed too (it compared with an older frame), and then it tracks
// small changes again.
DIL_TEST(Damage, most_of_the_screen_changing_skips_hashing_then_tracks_again)
{
    DamageTracker d;
    bool          full = false;
    auto frame_with = [&](float y) {
        DrawList dl;
        dl.begin(kScreen);
        dl.add_rect_filled(Vec2(0.0f, y), Vec2(500.0f, y + 400.0f), 0xFF0000FFu);   // most of the screen
        dl.add_rect_filled(Vec2(10.0f, 470.0f), Vec2(20.0f, 480.0f), 0xFF00FF00u);  // a small mark
        return d.frame(dl, 500, 500, 0, full);
    };
    auto area = [](const ClipRect& c) { return c.empty() ? 0.0f : (c.x1 - c.x0) * (c.y1 - c.y0); };

    frame_with(0.0f);                                        // the first: everything
    VERIFY2(full, "the first frame is full");
    const ClipRect moved = frame_with(40.0f);                // scrolled: most of it changed
    VERIFY2(!full && area(moved) >= 0.6f * 500 * 500, "a scroll damages most of the screen");
    for (int i = 0; i < 3; ++i)
    {
        const ClipRect skipped = frame_with(40.0f);          // the same picture, unhashed
        VERIFY2(area(skipped) == 500.0f * 500.0f, "a busy frame is taken as all changed");
    }
    const ClipRect stale = frame_with(40.0f);                // hashed, against a stale frame
    VERIFY2(area(stale) == 500.0f * 500.0f, "the frame after the skipped ones is all changed too");
    const ClipRect calm = frame_with(40.0f);                 // nothing changed since
    VERIFY2(calm.empty(), "then a frame where nothing changed damages nothing");
}
