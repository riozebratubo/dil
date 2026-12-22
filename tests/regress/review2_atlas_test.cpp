// Checks the glyph atlas fix from the second 2026-09-23 DIL review: when its
// eight pages are full, the page drawn from longest ago is wiped and reused
// instead of every new glyph being cached as blank for good, and a glyph
// bigger than a page no longer makes empty pages.
//
//   tests\regress\review2-test.ps1   (builds and runs this too)
//
// Linked against dil_font.cpp and dil_draw.cpp and the dil::gpu below, which
// hands out texture ids without a GL context -- DrawList::add_image() draws
// nothing for texture 0, which is all a real headless dil_gl.cpp gives.
#include "dil/render/dil_draw.h"
#include "dil/render/dil_font.h"
#include "dil/render/dil_gpu.h"

#include <stdio.h>
#include <string.h>

namespace dil {
namespace gpu {

bool init() { return true; }
void shutdown() {}
void lost() {}
int  generation() { return 1; }
bool ready() { return true; }

static TextureId g_next = 1;
TextureId create_texture(int, int, Format, const void*) { return g_next++; }
void update_texture(TextureId, int, int, int, int, Format, const void*) {}
void destroy_texture(TextureId) {}
void render(const DrawList&, int, int) {}

const FrameStats& last_stats()
{
    static FrameStats s;
    return s;
}

} // namespace gpu
} // namespace dil

namespace {

int checks   = 0;
int failures = 0;

void check(bool ok, const char* what)
{
    ++checks;
    printf("%s %s\n", ok ? "ok  " : "FAIL:", what);
    if (!ok)
        ++failures;
}

size_t vertices_for(dil::font::Face* face, float px, const char* text)
{
    dil::DrawList dl;
    dl.begin(dil::ClipRect{ 0.0f, 0.0f, 4000.0f, 4000.0f });
    dil::font::draw(&dl, face, px, dil::Vec2(0.0f, 0.0f), 0xFF000000u, text, text + strlen(text), 0.0f);
    return dl.vertices().size();
}

} // namespace

int main()
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    dil::font::Face* face = dil::font::load_file("C:\\Windows\\Fonts\\arial.ttf");
    if (!face)
    {
        printf("FAIL: arial.ttf did not load\n");
        return 1;
    }
    dil::font::set_default(face, 16.0f);

    const char* abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";

    dil::font::frame_begin();
    const size_t first = vertices_for(face, 20.0f, abc);
    check(first > 0, "text draws while the atlas has room");

    // Every half pixel from 12 to 200 is its own set of glyphs: far more than
    // eight pages hold. One frame per size, as an animated size is.
    int blank_frames = 0;
    for (float px = 12.0f; px < 200.0f; px += 0.5f)
    {
        dil::font::frame_begin();
        if (vertices_for(face, px, abc) == 0)
            ++blank_frames;
    }
    const dil::font::AtlasStats full = dil::font::atlas_stats();
    printf("     pages %d, glyphs held %d\n", full.pages, full.glyphs);
    check(full.pages == 8, "the atlas filled all eight pages");
    check(blank_frames == 0, "and every size drew, the atlas making room as it went");

    dil::font::frame_begin();
    check(vertices_for(face, 20.0f, abc) == first,
          "text whose glyphs were evicted long ago draws whole again");
    check(dil::font::atlas_stats().pages == 8, "...without a ninth page");

    // One glyph bigger than a page: nothing to draw, and no pages made for it.
    dil::font::frame_begin();
    vertices_for(face, 2400.0f, "WMW@");
    check(dil::font::atlas_stats().pages == 8, "a glyph bigger than a page makes no page");
    dil::font::frame_begin();
    check(vertices_for(face, 18.0f, "after") > 0, "and text afterwards still draws");

    printf("\n%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
