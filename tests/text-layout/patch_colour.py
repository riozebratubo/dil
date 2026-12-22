"""One-off patch (kept per the intermediary-artifacts policy): colour pages and the
colour glyph path in dil/render/dil_font.cpp, and the baseline offset in dil_textcx.cpp."""
import os

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))


def load(p):
    s = open(os.path.join(ROOT, p), encoding="utf-8", newline="").read()
    return s.replace("\r\n", "\n"), "\r\n" in s


def save(p, s, crlf):
    open(os.path.join(ROOT, p), "w", encoding="utf-8", newline="").write(s.replace("\n", "\r\n") if crlf else s)


s, crlf = load("dil/render/dil_font.cpp")


def rep(old, new):
    global s
    assert old in s, old[:70]
    s = s.replace(old, new, 1)


rep('#include "dil/render/dil_textcx.h"\n', '#include "dil/render/dil_textcx.h"\n#include "dil/render/dil_textcolor.h"\n')
rep('''    bool  blank = true;           // a space: measured, never drawn
};''', '''    bool  blank = true;           // a space: measured, never drawn
    // 0 a shape (R8 page, tinted by the text colour), 1 a colour glyph (RGBA page,
    // drawn as it is), 2 a glyph that has no colour form though its face does.
    uint8_t kind = 0;
};''')
rep('''    uint64_t                last_used = 0;   // the frame a glyph on it was last drawn
};''', '''    uint64_t                last_used = 0;   // the frame a glyph on it was last drawn
    bool                    color = false;   // RGBA, for colour glyphs; else R8
};''')
rep('constexpr int kMaxPages   = 8;', 'constexpr int kMaxPages   = 8;\nconstexpr int kMaxColorPages = 4;')
rep('''    std::unordered_map<uint64_t, Rasterised> gglyphs;
''', '''    std::unordered_map<uint64_t, Rasterised> gglyphs;
    std::unordered_map<uint64_t, Rasterised> cglyphs;   // colour glyphs, by glyph index
''')
rep('''Page* add_page()
{
    if ((int)st().pages.size() >= kMaxPages)
        return nullptr;

    Page* p = new Page();
    p->pix.assign((size_t)kPageW * kPageH, 0);''', '''Page* add_page(bool color = false)
{
    int have = 0;
    for (const Page* q : st().pages)
        if (q->color == color)
            ++have;
    if (have >= (color ? kMaxColorPages : kMaxPages))
        return nullptr;

    Page* p = new Page();
    p->color = color;
    p->pix.assign((size_t)kPageW * kPageH * (color ? 4 : 1), 0);''')
rep('''    if (st().pages.size() == 1)
    {''', '''    if (st().pages.size() == 1 && !color)
    {''')
rep('''    p->tex = gpu::create_texture(kPageW, kPageH, gpu::Format::R8, p->pix.data());
    return p;
}''', '''    p->tex = gpu::create_texture(kPageW, kPageH, color ? gpu::Format::RGBA8 : gpu::Format::R8, p->pix.data());
    return p;
}''')
rep('''Page* evict_page()
{
    State& s = st();
    size_t victim = 0;
    for (size_t i = 1; i < s.pages.size(); ++i)
    {
        if (s.pages[i]->last_used == s.frame)
            continue;''', '''Page* evict_page(bool color = false)
{
    State& s = st();
    size_t victim = 0;
    for (size_t i = 1; i < s.pages.size(); ++i)
    {
        if (s.pages[i]->color != color)
            continue;
        if (s.pages[i]->last_used == s.frame)
            continue;''')
rep('''    for (auto it = s.gglyphs.begin(); it != s.gglyphs.end();)
    {
        if (it->second.page == (int)victim)
            it = s.gglyphs.erase(it);
        else
            ++it;
    }
''', '''    for (auto it = s.gglyphs.begin(); it != s.gglyphs.end();)
    {
        if (it->second.page == (int)victim)
            it = s.gglyphs.erase(it);
        else
            ++it;
    }
    for (auto it = s.cglyphs.begin(); it != s.cglyphs.end();)
    {
        if (it->second.page == (int)victim)
            it = s.cglyphs.erase(it);
        else
            ++it;
    }
''')
rep('''    if (p->tex)
        gpu::update_texture(p->tex, 0, 0, kPageW, kPageH, gpu::Format::R8, p->pix.data());
    return p;
}''', '''    if (p->tex)
        gpu::update_texture(p->tex, 0, 0, kPageW, kPageH, p->color ? gpu::Format::RGBA8 : gpu::Format::R8,
                            p->pix.data());
    return p;
}''')
rep('''    for (Page* p : s.pages)
        if (p->tex == 0)
            p->tex = gpu::create_texture(kPageW, kPageH, gpu::Format::R8, p->pix.data());
}''', '''    for (Page* p : s.pages)
        if (p->tex == 0)
            p->tex = gpu::create_texture(kPageW, kPageH, p->color ? gpu::Format::RGBA8 : gpu::Format::R8,
                                         p->pix.data());
}''')
rep('''    int page = -1;
    for (size_t i = 0; i < s.pages.size(); ++i)
    {
        stbrp_pack_rects(&s.pages[i]->rp, &r, 1);''', '''    int page = -1;
    for (size_t i = 0; i < s.pages.size(); ++i)
    {
        if (s.pages[i]->color)
            continue;
        stbrp_pack_rects(&s.pages[i]->rp, &r, 1);''')

COLOUR = '''
#if defined(DIL_TEXT_EMOJI) && defined(DIL_TEXT_SHAPING)
// A colour glyph of a face that has colour tables: painted to a bitmap and packed
// into an RGBA page. kind 2 when this glyph has no colour form (it is drawn as a
// shape then); null when there is no room this frame.
const Rasterised* rasterise_colour(Face* f, uint32_t bucket, int gid)
{
    State&         s = st();
    const uint64_t k = glyph_key(f, bucket, (char32_t)gid, 0);
    auto it = s.cglyphs.find(k);
    if (it != s.cglyphs.end())
        return &it->second;

    const float px = (float)bucket / 8.0f;
    cx::colour::Bitmap bm;
    Rasterised g;
    if (!cx::colour::render(f, gid, px, bm))
    {
        g.kind = 2;
        return &s.cglyphs.emplace(k, g).first->second;
    }

    stbrp_rect r{};
    r.w = bm.w + kGutter;
    r.h = bm.h + kGutter;
    if (r.w > kPageW || r.h > kPageH)
    {
        g.kind = 2;
        return &s.cglyphs.emplace(k, g).first->second;
    }
    if (s.pages.empty())
        add_page(false);
    int page = -1;
    for (size_t i = 0; i < s.pages.size(); ++i)
    {
        if (!s.pages[i]->color)
            continue;
        stbrp_pack_rects(&s.pages[i]->rp, &r, 1);
        if (r.was_packed)
        {
            page = (int)i;
            break;
        }
    }
    if (page < 0)
    {
        Page* p = add_page(true);
        if (!p)
            p = evict_page(true);
        if (!p)
            return nullptr;
        stbrp_pack_rects(&p->rp, &r, 1);
        if (!r.was_packed)
        {
            g.kind = 2;
            return &s.cglyphs.emplace(k, g).first->second;
        }
        for (size_t i = 0; i < s.pages.size(); ++i)
            if (s.pages[i] == p)
                page = (int)i;
    }
    Page* p = s.pages[(size_t)page];
    p->last_used = s.frame;
    for (int y = 0; y < bm.h; ++y)
        memcpy(&p->pix[((size_t)(r.y + y) * kPageW + (size_t)r.x) * 4], &bm.rgba[(size_t)y * (size_t)bm.w * 4],
               (size_t)bm.w * 4);
    if (p->tex)
        gpu::update_texture(p->tex, r.x, r.y, bm.w, bm.h, gpu::Format::RGBA8, bm.rgba.data());

    const float baseline = floorf(ascent(f, px) + 0.5f);
    g.page  = page;
    g.blank = false;
    g.kind  = 1;
    g.x0    = bm.left;
    g.y0    = baseline + bm.top;
    g.x1    = bm.left + (float)bm.w;
    g.y1    = g.y0 + (float)bm.h;
    g.u0    = (float)r.x / (float)kPageW;
    g.v0    = (float)r.y / (float)kPageH;
    g.u1    = (float)(r.x + bm.w) / (float)kPageW;
    g.v1    = (float)(r.y + bm.h) / (float)kPageH;
    return &s.cglyphs.emplace(k, g).first->second;
}
#endif
'''
rep('''const Rasterised* rasterise(Face* f, uint32_t bucket, char32_t cp, int bold)
{
    f = glyph_face(f, cp);
    return rasterise_gi(f, bucket, glyph_index(f, cp), bold, glyph_key(f, bucket, cp, bold), st().glyphs);
}
''', '''const Rasterised* rasterise(Face* f, uint32_t bucket, char32_t cp, int bold)
{
    f = glyph_face(f, cp);
    return rasterise_gi(f, bucket, glyph_index(f, cp), bold, glyph_key(f, bucket, cp, bold), st().glyphs);
}
''' + COLOUR)

rep('''    const uint32_t    bucket = size_bucket(px);
    const Rasterised* g = rasterise_gi(f, bucket, gid, bold, glyph_key(f, bucket, (char32_t)gid, bold),
                                       st().gglyphs);''', '''    const uint32_t    bucket = size_bucket(px);
#if defined(DIL_TEXT_EMOJI) && defined(DIL_TEXT_SHAPING)
    if (cx::colour::is_colour_face(f))
    {
        const Rasterised* cg = rasterise_colour(f, bucket, gid);
        if (!cg)
            return false;
        if (cg->kind == 1)
        {
            // As it is, the text's own alpha over it.
            Resolved r;
            r.face = f;
            r.px   = px;
            put_raster(dl, r, cg, x, y, (col & 0xFF000000u) | 0x00FFFFFFu);
            return true;
        }
    }
#endif
    const Rasterised* g = rasterise_gi(f, bucket, gid, bold, glyph_key(f, bucket, (char32_t)gid, bold),
                                       st().gglyphs);''')
rep('a.glyphs = (int)(st().glyphs.size() + st().gglyphs.size());',
    'a.glyphs = (int)(st().glyphs.size() + st().gglyphs.size() + st().cglyphs.size());')
save("dil/render/dil_font.cpp", s, crlf)

s, crlf = load("dil/render/dil_textcx.cpp")
rep('''    Face*    face  = nullptr;
    float    px    = 0.0f;
    int      bold  = 0;''', '''    Face*    face  = nullptr;
    Face*    ref   = nullptr;   // the face the style asked for: the baseline everything sits on
    float    px    = 0.0f;
    int      bold  = 0;''')
rep('''        run.face = f;
        run.px = r.px;''', '''        run.face = f;
        run.ref = r.face;
        run.px = r.px;''')
rep('''            pg.y     = -sg.yo;''', '''            // A glyph from another face (a fallback) sits on the style's baseline, not its own.
            pg.y     = -sg.yo + (r.ref && r.ref != r.face ? floorf(ascent(r.ref, r.px) + 0.5f) -
                                                              floorf(ascent(r.face, r.px) + 0.5f) : 0.0f);''')
save("dil/render/dil_textcx.cpp", s, crlf)
print("patched")
