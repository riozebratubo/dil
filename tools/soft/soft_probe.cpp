// A probe of the software renderer by itself: the draw list in item mode
// (DIL_SOFT) and dil_soft.cpp, with no runtime, no font and no window. It
// draws a sheet of everything the list can be asked for and writes PNGs, and
// checks what must hold whatever the pixels are: a frame drawn in bands is
// the frame drawn whole, a recording replayed is what was recorded, and each
// pixel format holds the same picture.
//
//   tools/soft/soft-probe.ps1          builds and runs it; pictures in build/soft-probe
//
// Exit code 0 when every check held.

#include "dil/render/dil_draw.h"
#include "dil/render/dil_gpu.h"
#include "dil/render/dil_path.h"
#include "dil/render/dil_soft.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <string>
#include <vector>

// What the two files link against of the runtime.
namespace dil {
void log_info(const char*, const char*, ...) {}
void log_warning(const char* tag, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("  [%s] ", tag);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}
void log_error(const char* tag, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("  [%s] error: ", tag);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}
} // namespace dil

namespace {

using namespace dil;

//-- a PNG, stored (no compression): enough to look at -------------------------

uint32_t crc_table[256];
void     crc_init()
{
    for (uint32_t n = 0; n < 256; ++n)
    {
        uint32_t c = n;
        for (int k = 0; k < 8; ++k)
            c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}
uint32_t crc(uint32_t c, const uint8_t* p, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        c = crc_table[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    return c;
}
void be32(std::vector<uint8_t>& o, uint32_t v)
{
    o.push_back((uint8_t)(v >> 24)); o.push_back((uint8_t)(v >> 16)); o.push_back((uint8_t)(v >> 8)); o.push_back((uint8_t)v);
}
void chunk(std::vector<uint8_t>& o, const char* type, const std::vector<uint8_t>& data)
{
    be32(o, (uint32_t)data.size());
    const size_t at = o.size();
    o.insert(o.end(), type, type + 4);
    o.insert(o.end(), data.begin(), data.end());
    be32(o, crc(0xFFFFFFFFu, o.data() + at, o.size() - at) ^ 0xFFFFFFFFu);
}
bool write_png(const std::string& path, const std::vector<uint8_t>& rgba, int w, int h)
{
    std::vector<uint8_t> raw;
    raw.reserve((size_t)(w * 4 + 1) * (size_t)h);
    for (int y = 0; y < h; ++y)
    {
        raw.push_back(0);
        raw.insert(raw.end(), rgba.begin() + (ptrdiff_t)((size_t)y * (size_t)w * 4),
                   rgba.begin() + (ptrdiff_t)((size_t)(y + 1) * (size_t)w * 4));
    }
    std::vector<uint8_t> z = { 0x78, 0x01 };
    uint32_t             a = 1, b = 0;
    for (size_t at = 0; at < raw.size();)
    {
        const size_t n = raw.size() - at > 65535 ? 65535 : raw.size() - at;
        z.push_back(at + n == raw.size() ? 1 : 0);
        z.push_back((uint8_t)n); z.push_back((uint8_t)(n >> 8));
        z.push_back((uint8_t)~n); z.push_back((uint8_t)(~n >> 8));
        for (size_t i = 0; i < n; ++i)
        {
            a = (a + raw[at + i]) % 65521u;
            b = (b + a) % 65521u;
        }
        z.insert(z.end(), raw.begin() + (ptrdiff_t)at, raw.begin() + (ptrdiff_t)(at + n));
        at += n;
    }
    be32(z, (b << 16) | a);
    std::vector<uint8_t> o = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    std::vector<uint8_t> hdr;
    be32(hdr, (uint32_t)w); be32(hdr, (uint32_t)h);
    hdr.push_back(8); hdr.push_back(6); hdr.push_back(0); hdr.push_back(0); hdr.push_back(0);
    chunk(o, "IHDR", hdr);
    chunk(o, "IDAT", z);
    chunk(o, "IEND", {});
    FILE* f = fopen(path.c_str(), "wb");
    if (!f)
        return false;
    fwrite(o.data(), 1, o.size(), f);
    fclose(f);
    return true;
}

//-- the sheet ----------------------------------------------------------------

constexpr int kW = 640, kH = 520;

TextureId g_white = 0, g_checker = 0, g_glyph = 0;

void make_textures()
{
    const uint8_t white[16] = { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 };
    g_white = gpu::create_texture(4, 4, gpu::Format::R8, white);
    draw_shared().white_tex = g_white;
    draw_shared().white_uv  = Vec2(0.5f, 0.5f);

    std::vector<uint8_t> px(32 * 32 * 4);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
        {
            const bool on = ((x / 8) + (y / 8)) & 1;
            uint8_t*   p  = &px[(size_t)(y * 32 + x) * 4];
            p[0] = on ? 230 : 40; p[1] = on ? 120 : 90; p[2] = on ? 40 : 200; p[3] = 255;
        }
    g_checker = gpu::create_texture(32, 32, gpu::Format::RGBA8, px.data());

    // A glyph of a kind: a ring, as coverage.
    std::vector<uint8_t> g(24 * 24);
    for (int y = 0; y < 24; ++y)
        for (int x = 0; x < 24; ++x)
        {
            const float d = sqrtf((x + 0.5f - 12.0f) * (x + 0.5f - 12.0f) + (y + 0.5f - 12.0f) * (y + 0.5f - 12.0f));
            float       k = 1.5f - fabsf(d - 8.0f);
            k = k < 0.0f ? 0.0f : (k > 1.0f ? 1.0f : k);
            g[(size_t)(y * 24 + x)] = (uint8_t)(k * 255.0f + 0.5f);
        }
    g_glyph = gpu::create_texture(24, 24, gpu::Format::R8, g.data());
}

void label_row(DrawList& dl, float y)
{
    dl.add_rect_filled(Vec2(0.0f, y), Vec2((float)kW, y + 1.0f), 0x22000000u);
}

void draw_cell(DrawList& dl)
{
    // What a recording holds: a card, a border, a glyph and a stroke.
    dl.add_rect_filled(Vec2(0, 0), Vec2(90, 60), 0xFFF4E8D8u, Corners(8));
    dl.add_rect_bordered(Vec2(6, 6), Vec2(84, 54), Corners(6), 2.0f, 0xFFFFFFFFu, 0xFF3A7BD5u);
    dl.push_texture(g_glyph);
    dl.prim_begin();
    dl.prim_rect_uv(Vec2(12, 18), Vec2(36, 42), Vec2(0, 0), Vec2(1, 1), 0xFF202020u);
    dl.prim_end();
    dl.pop_texture();
    const Vec2 zig[4] = { Vec2(44, 44), Vec2(54, 18), Vec2(64, 44), Vec2(76, 18) };
    dl.add_polyline(zig, 4, 0xFF2E9E4Fu, false, 3.0f);
}

void build(DrawList& dl)
{
    dl.begin(ClipRect{ 0, 0, (float)kW, (float)kH });

    // Row 1: plain rectangles, hard-edged; thin ones on whole pixels.
    dl.add_rect_filled(Vec2(10, 10), Vec2(90, 60), 0xFF3A7BD5u);
    dl.add_rect_filled(Vec2(50, 30), Vec2(130, 80), 0x80D53A5Bu);
    dl.add_rect_filled(Vec2(140.3f, 10), Vec2(141.55f, 80), 0xFF000000u);
    dl.add_rect_filled(Vec2(150, 20.4f), Vec2(230, 21.9f), 0xFF000000u);
    dl.add_rect(Vec2(150, 30), Vec2(230, 80), 0xFF1B8F3Au, 0.0f, 1.0f);
    dl.add_line(Vec2(240, 10), Vec2(320, 80), 0xFFAA3300u, 2.0f);
    dl.add_circle_filled(Vec2(370, 45), 34.0f, 0xFF9B59B6u);
    dl.add_triangle_filled(Vec2(420, 80), Vec2(460, 10), Vec2(500, 80), 0xC0E67E22u);
    const Vec2 star[6] = { Vec2(520, 20), Vec2(560, 70), Vec2(600, 20), Vec2(620, 60), Vec2(560, 80), Vec2(520, 60) };
    dl.add_polyline(star, 6, 0xFF2C3E50u, true, 4.0f);
    label_row(dl, 92);

    // Row 2: rounded, bordered, gradient.
    dl.add_rect_filled(Vec2(10, 105), Vec2(110, 175), 0xFF16A085u, Corners(14));
    dl.add_rect_filled(Vec2(120, 105), Vec2(220, 175), 0xFFE74C3Cu, Corners(35));
    dl.add_rect_filled(Vec2(230, 105), Vec2(330, 175), 0xFF34495Eu, Corners(4, 24, 4, 24));
    dl.add_rect_bordered(Vec2(340, 105), Vec2(440, 175), Corners(12), 4.0f, 0xFFFDF2E9u, 0xFFD35400u);
    dl.add_rect_bordered(Vec2(450, 105), Vec2(550, 175), Corners(20), 1.0f, 0u, 0xFF2980B9u);
    const GradientStop stops[3] = { { 0.0f, 0xFF3498DBu }, { 0.5f, 0xFFF1C40Fu }, { 1.0f, 0x00E74C3Cu } };
    Gradient           g;
    g.stops = stops;
    g.count = 3;
    g.angle = 90.0f;
    dl.add_rect_gradient(Vec2(560, 105), Vec2(630, 175), g, Corners(10));
    label_row(dl, 187);

    // Row 3: the same under transforms.
    dl.push_transform(Mat2D::around(Vec2(60, 235), Mat2D::rotation(20.0f)));
    dl.add_rect_filled(Vec2(20, 210), Vec2(100, 260), 0xFF8E44ADu);
    dl.pop_transform();
    dl.push_transform(Mat2D::around(Vec2(170, 235), Mat2D::rotation(-12.0f)));
    dl.add_rect_filled(Vec2(130, 210), Vec2(210, 260), 0xFF27AE60u, Corners(12));
    dl.add_rect(Vec2(130, 210), Vec2(210, 260), 0xFF145A32u, Corners(12), 2.0f);
    dl.pop_transform();
    dl.push_transform(Mat2D::translate(240, 200) * Mat2D::scaling(1.5f, 1.5f));
    dl.add_rect_bordered(Vec2(0, 0), Vec2(60, 44), Corners(8), 2.0f, 0xFFFFFFFFu, 0xFFC0392Bu);
    dl.pop_transform();
    dl.push_transform(Mat2D::around(Vec2(390, 235), Mat2D::rotation(90.0f)));
    dl.add_rect_filled(Vec2(350, 220), Vec2(430, 250), 0xFF2C3E50u);
    dl.pop_transform();
    g.angle = 0.0f;
    dl.push_transform(Mat2D::around(Vec2(480, 235), Mat2D::rotation(30.0f)));
    dl.add_rect_gradient(Vec2(450, 210), Vec2(510, 260), g, Corners(6));
    dl.pop_transform();
    dl.push_opacity(0.4f);
    dl.add_rect_filled(Vec2(540, 205), Vec2(630, 265), 0xFF000000u, Corners(10));
    dl.pop_opacity();
    label_row(dl, 277);

    // Row 4: pictures and glyphs; one to one, scaled, turned, clipped.
    dl.add_image(g_checker, Vec2(10, 290), Vec2(42, 322));
    dl.add_image(g_checker, Vec2(52, 290), Vec2(132, 370));
    dl.set_sampler(Sampler::Nearest);
    dl.add_image(g_checker, Vec2(142, 290), Vec2(222, 370));
    dl.set_sampler(Sampler::Linear);
    dl.add_image(g_checker, Vec2(232, 290), Vec2(312, 370), Vec2(0, 0), Vec2(1, 1), 0x80FFFFFFu);
    dl.push_texture(g_glyph);
    for (int i = 0; i < 4; ++i)
    {
        dl.prim_begin();
        dl.prim_rect_uv(Vec2(322.0f + (float)i * 26.0f, 290), Vec2(346.0f + (float)i * 26.0f, 314), Vec2(0, 0),
                        Vec2(1, 1), i & 1 ? 0xFFC0392Bu : 0xFF000000u);
        dl.prim_end();
    }
    dl.prim_begin();
    dl.prim_rect_uv(Vec2(322.3f, 320.6f), Vec2(370.3f, 368.6f), Vec2(0, 0), Vec2(1, 1), 0xFF1F618Du);
    dl.prim_end();
    dl.pop_texture();
    dl.push_transform(Mat2D::around(Vec2(470, 330), Mat2D::rotation(25.0f)));
    dl.add_image(g_checker, Vec2(440, 300), Vec2(500, 360));
    dl.pop_transform();
    dl.push_clip(ClipRect{ 530, 300, 600, 350 });
    dl.add_circle_filled(Vec2(560, 330), 50.0f, 0xFF1ABC9Cu);
    dl.pop_clip();
    label_row(dl, 382);

    // Row 5: layers. Group opacity, a blur, a shadow, a turned layer.
    {
        const int p = dl.begin_layer(ClipRect{ 10, 395, 110, 495 });
        dl.add_rect_filled(Vec2(20, 405), Vec2(80, 465), 0xFFE74C3Cu, Corners(8));
        dl.add_rect_filled(Vec2(50, 435), Vec2(100, 485), 0xFF3498DBu, Corners(8));
        dl.end_layer(p, EffectParams{}, 0.5f);
    }
    {
        const int p = dl.begin_layer(ClipRect{ 120, 395, 240, 505 });
        dl.add_rect_filled(Vec2(140, 415), Vec2(220, 475), 0xFF2ECC71u, Corners(10));
        dl.add_circle_filled(Vec2(180, 445), 14.0f, 0xFFFFFFFFu);
        EffectParams fx;
        fx.kind   = EffectKind::Blur;
        fx.radius = 6.0f;
        dl.end_layer(p, fx);
    }
    {
        const int p = dl.begin_layer(ClipRect{ 250, 395, 380, 510 });
        dl.add_rect_filled(Vec2(275, 415), Vec2(345, 470), 0xFFF39C12u, Corners(12));
        EffectParams fx;
        fx.kind     = EffectKind::Shadow;
        fx.radius   = 8.0f;
        fx.offset_x = 6.0f;
        fx.offset_y = 8.0f;
        fx.color    = 0xA0000000u;
        dl.end_layer(p, fx);
    }
    {
        const int p = dl.begin_layer(ClipRect{ 400, 405, 480, 485 });
        dl.add_image(g_checker, Vec2(400, 405), Vec2(480, 485));
        dl.add_circle_filled(Vec2(440, 445), 20.0f, 0xFFFFFFFFu);
        const Mat2D own = Mat2D::around(Vec2(440, 445), Mat2D::rotation(15.0f));
        dl.end_layer(p, EffectParams{}, 0.9f, &own);
    }

    // Paths (dil_path.cpp): a star by each fill rule, and strokes with each
    // join and cap, one of them translucent over its own corners.
    {
        Path star;
        for (int i = 0; i < 5; ++i)
        {
            const float t = 3.14159265f * (0.8f * (float)i - 0.5f);
            const Vec2  q(60.0f + cosf(t) * 36.0f, 330.0f + sinf(t) * 36.0f);
            if (i == 0) star.move_to(q); else star.line_to(q);
        }
        star.close();
        dl.push_transform(Mat2D::translate(540.0f, -290.0f));
        fill_path(dl, star, 0xFF2D7FF9u, FillRule::Winding);
        dl.pop_transform();
        dl.push_transform(Mat2D::translate(540.0f, -205.0f));
        fill_path(dl, star, 0xFF2D7FF9u, FillRule::OddEven);
        dl.pop_transform();

        Path bend;
        bend.move_to(Vec2(548.0f, 292.0f));
        bend.line_to(Vec2(580.0f, 312.0f));
        bend.line_to(Vec2(552.0f, 330.0f));
        bend.quad_to(Vec2(600.0f, 380.0f), Vec2(626.0f, 300.0f));
        StrokeStyle st;
        st.width = 7.0f;
        st.join  = Join::Round;
        st.cap   = Cap::Round;
        stroke_path(dl, bend, 0x90C0392Bu, st);
        dl.push_transform(Mat2D::translate(0.0f, 44.0f));
        st.join  = Join::Miter;
        st.cap   = Cap::Square;
        st.width = 3.0f;
        stroke_path(dl, bend, 0xFF1E8449u, st);
        dl.pop_transform();
    }

    // A recording, replayed twice: once where it was made, once elsewhere.
    {
        DrawRecording    rec;
        const RecordMark m = dl.record_begin();
        dl.push_transform(Mat2D::translate(500, 395));
        draw_cell(dl);
        dl.pop_transform();
        if (dl.record_end(m, Vec2(500, 395), rec))
        {
            dl.replay(rec, Vec2(500, 395));
            dl.replay(rec, Vec2(530.0f, 450.0f));
        }
        else
            printf("  the recording was refused\n");
    }
}

std::vector<uint8_t> to_rgba(const std::vector<uint8_t>& px, soft::PixelFormat f)
{
    std::vector<uint8_t> out((size_t)kW * kH * 4);
    for (size_t i = 0; i < (size_t)kW * kH; ++i)
    {
        uint8_t* o = &out[i * 4];
        if (f == soft::PixelFormat::RGB565)
        {
            uint16_t v;
            memcpy(&v, &px[i * 2], 2);
            const uint32_t r = (v >> 11) & 31u, g = (v >> 5) & 63u, b = v & 31u;
            o[0] = (uint8_t)((r << 3) | (r >> 2)); o[1] = (uint8_t)((g << 2) | (g >> 4)); o[2] = (uint8_t)((b << 3) | (b >> 2));
            o[3] = 255;
        }
        else if (f == soft::PixelFormat::BGRX8888)
        {
            o[0] = px[i * 4 + 2]; o[1] = px[i * 4 + 1]; o[2] = px[i * 4]; o[3] = 255;
        }
        else
            memcpy(o, &px[i * 4], 4);
    }
    return out;
}

std::vector<uint8_t> render(const DrawList& dl, soft::PixelFormat f, int band)
{
    const int            bpp = soft::bytes_per_pixel(f);
    std::vector<uint8_t> px((size_t)kW * kH * (size_t)bpp);
    soft::Target         t;
    t.width  = kW;
    t.stride = kW * bpp;
    t.format = f;
    soft::frame_begin(dl, kW, kH);
    if (band <= 0)
        band = kH;
    for (int y = 0; y < kH; y += band)
    {
        t.pixels = px.data() + (size_t)y * (size_t)t.stride;
        t.height = y + band > kH ? kH - y : band;
        t.y0     = y;
        soft::clear(t, 0xFFFFFFFFu);
        soft::draw_band(t);
    }
    soft::frame_end();
    return px;
}

int g_failed = 0;

void check(bool ok, const char* what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        ++g_failed;
}

// How far two pictures are apart at most, a channel; where, when they are.
int max_diff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b)
{
    int    m = 0, count = 0;
    size_t at = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i)
    {
        const int d = a[i] > b[i] ? a[i] - b[i] : b[i] - a[i];
        count += d != 0;
        if (d > m)
        {
            m  = d;
            at = i;
        }
    }
    if (m > 0)
        printf("        apart by %d at most, at (%d, %d); %d bytes differ\n", m, (int)((at / 4) % kW),
               (int)((at / 4) / kW), count);
    return m;
}

} // namespace

int main(int argc, char** argv)
{
    const std::string out = argc > 1 ? argv[1] : ".";
    crc_init();
    gpu::init();
    make_textures();

    DrawList dl;
    build(dl);

    size_t kinds[4] = {};
    for (const DrawCmd& c : dl.commands())
        if (c.elem_count)
            kinds[(int)c.kind] += c.elem_count;
    printf("the sheet: %zu commands; %zu rects, %zu quads, %zu shapes, %zu mesh indices (%zu vertices)\n",
           dl.commands().size(), kinds[(int)ItemKind::Rects], kinds[(int)ItemKind::Quads],
           kinds[(int)ItemKind::Shapes], kinds[(int)ItemKind::Mesh], dl.vertices().size());

    const std::vector<uint8_t> whole = render(dl, soft::PixelFormat::RGBA8888, 0);
    check(write_png(out + "/sheet.png", whole, kW, kH), "the sheet, written");
    // The same bytes as they are, for rdil's renderer to be held against
    // (rdil/tools/soft-parity): premultiplied RGBA, rows top to bottom.
    if (FILE* raw = fopen((out + "/sheet.rgba").c_str(), "wb"))
    {
        fwrite(whole.data(), 1, whole.size(), raw);
        fclose(raw);
    }

    check(max_diff(whole, render(dl, soft::PixelFormat::RGBA8888, 16)) == 0, "in bands of 16 rows: the same pixels");
    check(max_diff(whole, render(dl, soft::PixelFormat::RGBA8888, 1)) == 0, "a row at a time: the same pixels");

    const std::vector<uint8_t> bgrx = to_rgba(render(dl, soft::PixelFormat::BGRX8888, 0), soft::PixelFormat::BGRX8888);
    check(max_diff(whole, bgrx) <= 1, "BGRX8888: the same picture");
    const std::vector<uint8_t> r565 = to_rgba(render(dl, soft::PixelFormat::RGB565, 40), soft::PixelFormat::RGB565);
    write_png(out + "/sheet-565.png", r565, kW, kH);
    check(max_diff(whole, r565) <= 24, "RGB565, in bands: the same picture to its five and six bits");

    // The same list through dil::gpu, as a test's grab() takes it.
    std::vector<uint8_t> grabbed;
    check(gpu::render_to_rgba(dl, kW, kH, grabbed) && grabbed.size() == whole.size(), "render_to_rgba()");

    // With no room for layers: said once, and the frame still drawn.
    soft::set_layer_budget(64 * 1024);
    const std::vector<uint8_t> tight = render(dl, soft::PixelFormat::RGBA8888, 0);
    soft::set_layer_budget(0);
    write_png(out + "/sheet-budget.png", tight, kW, kH);
    printf("  layers took %zu bytes at most\n", soft::layer_peak());

    // How long a frame of the sheet takes, whole and to a small panel's format.
    {
        const int     n  = 50;
        const clock_t t0 = clock();
        for (int i = 0; i < n; ++i)
            render(dl, soft::PixelFormat::RGBA8888, 0);
        const clock_t t1 = clock();
        for (int i = 0; i < n; ++i)
            render(dl, soft::PixelFormat::RGB565, 20);
        const clock_t t2 = clock();
        printf("  a frame of the sheet (%d x %d): %.2f ms to RGBA8888 whole, %.2f ms to RGB565 in bands of 20\n", kW, kH,
               (double)(t1 - t0) * 1000.0 / CLOCKS_PER_SEC / n, (double)(t2 - t1) * 1000.0 / CLOCKS_PER_SEC / n);
    }

    printf(g_failed ? "%d check(s) failed\n" : "all checks held\n", g_failed);
    return g_failed ? 1 : 0;
}
