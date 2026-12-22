// DIL - DirectWrite's glyphs: font::set_raster() on Windows.
//
// DIL's own glyphs are stb_truetype's, unhinted: smooth, and soft next to the
// system's text at desktop sizes, where Win32 text has every stem on a whole
// pixel. This asks DirectWrite for the same glyph of the same font bytes --
// GDI-classic grid fitting, as Win32 controls draw -- greyscale, or with
// ClearType's three subpixels. dil_font.cpp packs what comes back into the
// atlas (rasterise_sys()) and puts it on whole device pixels; the layout is
// stb's either way (the advances are the outline's), so nothing moves.
//
// ClearType's glyphs are drawn through Variant::LcdText: an RGBA page of the
// three coverages and Direct3D 11's dual-source blend (dil_d3d11.cpp,
// blend_lcd), so each colour channel of what is under the text is hidden by
// its own subpixel. Another backend has no such variant: greyscale there.
//
// dwrite.dll is loaded when set_raster() first asks for it, so an app that
// never calls it neither links nor loads DirectWrite. Fonts are handed over
// as the bytes DIL already holds (IDWriteInMemoryFontFileLoader, Windows 10
// 1703): an embedded face works as a file one does, and nothing is copied.
#include "dil/render/dil_draw.h"
#include "dil/render/dil_font.h"
#include "dil/render/dil_font_detail.h"
#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_log.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwrite_3.h>

#include <math.h>
#include <string.h>

#include <algorithm>
#include <mutex>
#include <unordered_map>
#include <vector>

// ClearType needs Direct3D 11's shader; a build without fxc's headers on its
// include path (a GL-only test) has greyscale only.
#if defined(DIL_HAVE_D3D11) && defined(__has_include)
#if __has_include("kPsLcdText.h")
#include "kPsLcdText.h"
#define DIL_DW_LCD 1
#endif
#endif

namespace dil {
namespace font {

namespace {

template <class T>
void drop(T*& p)
{
    if (p)
        p->Release();
    p = nullptr;
}

// What owns the font bytes as far as DirectWrite is concerned: nobody. DIL's
// faces are never freed, so the bytes outlive every reference; handing an
// owner keeps the loader from copying them.
struct Forever : IUnknown
{
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
    {
        if (riid == __uuidof(IUnknown))
        {
            *out = this;
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
};
Forever g_forever;

// A face as DirectWrite has it, and what set_smoothing() reads off it once.
struct FaceInfo
{
    IDWriteFontFace* face = nullptr;
    // TrueType outlines with no font program, no pre-program and no control
    // values: nothing for GDI-classic's grid fitting to fit with, which then
    // only rounds each horizontal edge to a row (Segoe Fluent Icons:
    // strokes one row here, two there). A CFF face (an .otf) keeps its hints
    // in the outlines, so it is never counted as one.
    bool unhinted = false;
    // 'gasp': (largest ppem, flags) by size; empty when the face has none.
    std::vector<std::pair<uint16_t, uint16_t>> gasp;
};

struct DW
{
    bool                          tried   = false;
    IDWriteFactory5*              factory = nullptr;
    IDWriteInMemoryFontFileLoader* loader = nullptr;
    // The system's text settings (the ClearType tuner): contrast, ClearType
    // level, the order of the subpixels.
    float    contrast_gray = 1.0f;
    float    contrast_lcd  = 0.5f;
    float    lcd_level     = 1.0f;
    bool     bgr           = false;
    uint8_t  lut_gray[256] = {};
    uint8_t  lut_lcd[256]  = {};
    // Faces made, by (DIL face id, synthetic bold); a null face for one
    // DirectWrite refused.
    std::unordered_map<uint64_t, FaceInfo> faces;
    // set_smoothing(): which faces leave GDI-classic for symmetric smoothing.
    Smoothing smoothing = Smoothing::Classic;
};
DW         g_dw;
std::mutex g_dw_m;   // set_raster() on the frame thread; glyphs too, but cheap to be sure

// DirectWrite's coverage is linear; Direct2D lifts it ("enhanced contrast") so
// dark text on a light ground is not thin and grey. The same curve as a table.
void make_lut(uint8_t* lut, float k)
{
    if (k < 0.0f)
        k = 0.0f;
    for (int i = 0; i < 256; ++i)
    {
        const float a = (float)i / 255.0f;
        const float v = a * (k + 1.0f) / (a * k + 1.0f);
        lut[i]        = (uint8_t)(v * 255.0f + 0.5f);
    }
}

bool start()
{
    DW& d = g_dw;
    if (d.tried)
        return d.factory != nullptr;
    d.tried = true;
    HMODULE dll = ::LoadLibraryW(L"dwrite.dll");
    if (!dll)
        return false;
    using Create = HRESULT(WINAPI*)(DWRITE_FACTORY_TYPE, REFIID, IUnknown**);
    const Create create = (Create)(void*)::GetProcAddress(dll, "DWriteCreateFactory");
    if (!create)
        return false;
    IUnknown* any = nullptr;
    if (FAILED(create(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5), &any)) || !any)
    {
        log_warning("dil", "font: DirectWrite (IDWriteFactory5, Windows 10 1703) not available; glyphs stay stb's");
        return false;
    }
    d.factory = static_cast<IDWriteFactory5*>(any);
    if (FAILED(d.factory->CreateInMemoryFontFileLoader(&d.loader)) ||
        FAILED(d.factory->RegisterFontFileLoader(d.loader)))
    {
        drop(d.loader);
        drop(d.factory);
        return false;
    }

    IDWriteRenderingParams* params = nullptr;
    if (SUCCEEDED(d.factory->CreateRenderingParams(&params)) && params)
    {
        d.contrast_lcd = params->GetEnhancedContrast();
        d.lcd_level    = params->GetClearTypeLevel();
        d.bgr          = params->GetPixelGeometry() == DWRITE_PIXEL_GEOMETRY_BGR;
        IDWriteRenderingParams1* p1 = nullptr;
        if (SUCCEEDED(params->QueryInterface(__uuidof(IDWriteRenderingParams1), (void**)&p1)) && p1)
        {
            d.contrast_gray = p1->GetGrayscaleEnhancedContrast();
            p1->Release();
        }
        params->Release();
    }
    make_lut(d.lut_gray, d.contrast_gray);
    make_lut(d.lut_lcd, d.contrast_lcd);
    return true;
}

// Whether the face has the table `tag` (and, with `out`, its bytes).
bool has_table(IDWriteFontFace* face, UINT32 tag, std::vector<uint8_t>* out = nullptr)
{
    const void* data    = nullptr;
    UINT32      size    = 0;
    void*       context = nullptr;
    BOOL        exists  = FALSE;
    if (FAILED(face->TryGetFontTable(tag, &data, &size, &context, &exists)))
        return false;
    if (exists && out && data && size)
        out->assign((const uint8_t*)data, (const uint8_t*)data + size);
    if (exists)
        face->ReleaseFontTable(context);
    return exists != FALSE;
}

void read_face_facts(FaceInfo& fi)
{
    IDWriteFontFace* f = fi.face;
    if (!f)
        return;
    const bool cff = f->GetType() == DWRITE_FONT_FACE_TYPE_CFF;
    fi.unhinted    = !cff && !has_table(f, DWRITE_MAKE_OPENTYPE_TAG('f', 'p', 'g', 'm')) &&
                  !has_table(f, DWRITE_MAKE_OPENTYPE_TAG('p', 'r', 'e', 'p')) &&
                  !has_table(f, DWRITE_MAKE_OPENTYPE_TAG('c', 'v', 't', ' '));
    std::vector<uint8_t> g;
    if (!has_table(f, DWRITE_MAKE_OPENTYPE_TAG('g', 'a', 's', 'p'), &g) || g.size() < 4)
        return;
    const size_t n = (size_t)((g[2] << 8) | g[3]);
    for (size_t i = 0; i < n && 4 + i * 4 + 4 <= g.size(); ++i)
    {
        const uint8_t* r = &g[4 + i * 4];
        fi.gasp.emplace_back((uint16_t)((r[0] << 8) | r[1]), (uint16_t)((r[2] << 8) | r[3]));
    }
}

// 'gasp' flag 8, GASP_SYMMETRIC_SMOOTHING: the font asks for smoothing up and
// down as well as across at this size (what DirectWrite's own recommended
// mode follows, and what GDI-classic ignores).
bool gasp_symmetric(const FaceInfo& fi, float em_px)
{
    const int ppem = (int)(em_px + 0.5f);
    for (const auto& r : fi.gasp)
        if (ppem <= (int)r.first)
            return (r.second & 0x0008) != 0;
    return false;
}

// Whether this face at this size is smoothed both ways (NATURAL_SYMMETRIC, no
// grid fitting) rather than GDI-classic's (set_smoothing()).
bool symmetric_for(const FaceInfo& fi, float em_px)
{
    switch (g_dw.smoothing)
    {
    case Smoothing::Unhinted: return fi.unhinted;
    case Smoothing::Gasp:     return fi.unhinted || gasp_symmetric(fi, em_px);
    default:                  return false;
    }
}

const FaceInfo* face_for(uint32_t id, const uint8_t* data, size_t size, int index, bool bold)
{
    DW&            d = g_dw;
    const uint64_t k = ((uint64_t)id << 1) | (bold ? 1u : 0u);
    auto           it = d.faces.find(k);
    if (it != d.faces.end())
        return &it->second;
    IDWriteFontFace* face = nullptr;
    IDWriteFontFile* file = nullptr;
    if (SUCCEEDED(d.loader->CreateInMemoryFontFileReference(d.factory, data, (UINT32)size, &g_forever, &file)))
    {
        BOOL                   supported = FALSE;
        DWRITE_FONT_FILE_TYPE  ftype     = DWRITE_FONT_FILE_TYPE_UNKNOWN;
        DWRITE_FONT_FACE_TYPE  fctype    = DWRITE_FONT_FACE_TYPE_UNKNOWN;
        UINT32                 nfaces    = 0;
        if (SUCCEEDED(file->Analyze(&supported, &ftype, &fctype, &nfaces)) && supported)
            d.factory->CreateFontFace(fctype, 1, &file, (UINT32)index,
                                      bold ? DWRITE_FONT_SIMULATIONS_BOLD : DWRITE_FONT_SIMULATIONS_NONE, &face);
        file->Release();
    }
    if (!face)
        log_warning("dil", "font: DirectWrite could not read face %u; its glyphs are blank", id);
    FaceInfo fi;
    fi.face = face;
    read_face_facts(fi);
    return &d.faces.emplace(k, std::move(fi)).first->second;
}

// A medium (bold level 1): DirectWrite's bold simulation is a full bold, so a
// medium drew as heavy as one (review 2026-11-20). The regular glyph instead,
// thickened as stb's medium is: each coverage spread one step to the right at
// `partial` strength -- a pixel greyscale, a subpixel for ClearType -- and the
// box a pixel wider for what spills.
void smear_medium(detail::SysGlyph& g, bool lcd, float em_px)
{
    if (g.w <= 0 || g.h <= 0)
        return;
    const int   bpp     = lcd ? 3 : 1;
    const int   nw      = g.w + 1;
    // stb takes min(1, px * 0.06 * 2) of one oversampled column (half a
    // pixel); a whole pixel here, so half of that. A subpixel is a third.
    const float partial = std::min(1.0f, em_px * 0.12f) * (lcd ? 1.0f : 0.5f);
    std::vector<uint8_t> out((size_t)nw * (size_t)g.h * (size_t)bpp, 0);
    for (int y = 0; y < g.h; ++y)
    {
        const uint8_t* src = &g.px[(size_t)y * (size_t)g.w * (size_t)bpp];
        uint8_t*       dst = &out[(size_t)y * (size_t)nw * (size_t)bpp];
        const int      n   = g.w * bpp;
        for (int i = 0; i < nw * bpp; ++i)
        {
            const float here = i < n ? (float)src[i] : 0.0f;
            const float prev = i >= 1 && i - 1 < n ? (float)src[i - 1] * partial : 0.0f;
            dst[i]           = (uint8_t)std::min(255.0f, std::max(here, prev) + 0.5f);
        }
    }
    g.px.swap(out);
    g.w = nw;
}

bool sys_glyph(uint32_t face_id, const uint8_t* data, size_t size, int face_index, int gi, float em_px,
               int bold, bool lcd, detail::SysGlyph& out)
{
    std::lock_guard<std::mutex> lock(g_dw_m);
    DW& d = g_dw;
    if (!d.factory || em_px <= 0.0f || gi < 0 || gi > 0xFFFF)
        return false;
    // Only a bold takes DirectWrite's simulation; a medium is smeared below.
    const FaceInfo* fi = face_for(face_id, data, size, face_index, bold >= 2);
    if (!fi || !fi->face)
        return false;
    IDWriteFontFace* face = fi->face;
    // GDI-classic (stems on whole pixels, rows not smoothed), or, for what
    // set_smoothing() picks, smoothed both ways with nothing snapped.
    const bool sym = symmetric_for(*fi, em_px);

    UINT16              idx = (UINT16)gi;
    FLOAT               adv = 0.0f;
    DWRITE_GLYPH_OFFSET off{};
    DWRITE_GLYPH_RUN    run{};
    run.fontFace      = face;
    run.fontEmSize    = em_px;
    run.glyphCount    = 1;
    run.glyphIndices  = &idx;
    run.glyphAdvances = &adv;
    run.glyphOffsets  = &off;

    IDWriteGlyphRunAnalysis* an = nullptr;
    if (FAILED(d.factory->CreateGlyphRunAnalysis(&run, nullptr,
                                                 sym ? DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC
                                                     : DWRITE_RENDERING_MODE_GDI_CLASSIC,
                                                 sym ? DWRITE_MEASURING_MODE_NATURAL : DWRITE_MEASURING_MODE_GDI_CLASSIC,
                                                 sym ? DWRITE_GRID_FIT_MODE_DISABLED : DWRITE_GRID_FIT_MODE_ENABLED,
                                                 lcd ? DWRITE_TEXT_ANTIALIAS_MODE_CLEARTYPE
                                                     : DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE,
                                                 0.0f, 0.0f, &an)) || !an)
        return false;

    // Greyscale comes as one byte a pixel (ALIASED_1x1 under the greyscale
    // mode); ClearType as three.
    const DWRITE_TEXTURE_TYPE type = lcd ? DWRITE_TEXTURE_CLEARTYPE_3x1 : DWRITE_TEXTURE_ALIASED_1x1;
    RECT b{};
    bool ok = SUCCEEDED(an->GetAlphaTextureBounds(type, &b));
    if (ok && (b.right <= b.left || b.bottom <= b.top))
    {
        an->Release();
        out.w = out.h = 0;   // no ink: a space
        return true;
    }
    const int    w   = b.right - b.left;
    const int    h   = b.bottom - b.top;
    const size_t bpp = lcd ? 3 : 1;
    out.px.assign((size_t)w * (size_t)h * bpp, 0);
    ok = ok && SUCCEEDED(an->CreateAlphaTexture(type, &b, out.px.data(), (UINT32)out.px.size()));
    an->Release();
    if (!ok)
        return false;

    if (!lcd)
    {
        for (uint8_t& v : out.px)
            v = d.lut_gray[v];
    }
    else
    {
        const float level = d.lcd_level < 0.0f ? 0.0f : d.lcd_level > 1.0f ? 1.0f : d.lcd_level;
        for (size_t i = 0; i + 2 < out.px.size(); i += 3)
        {
            uint8_t* p = &out.px[i];
            if (d.bgr)
            {
                const uint8_t t = p[0];
                p[0]            = p[2];
                p[2]            = t;
            }
            if (level < 1.0f)
            {
                // The ClearType level: 0 greyscale, 1 the subpixels in full.
                const float m = ((float)p[0] + (float)p[1] + (float)p[2]) / 3.0f;
                for (int c = 0; c < 3; ++c)
                    p[c] = (uint8_t)(m + ((float)p[c] - m) * level + 0.5f);
            }
            p[0] = d.lut_lcd[p[0]];
            p[1] = d.lut_lcd[p[1]];
            p[2] = d.lut_lcd[p[2]];
        }
    }
    out.w    = w;
    out.h    = h;
    out.left = b.left;
    out.top  = b.top;
    if (bold == 1)
        smear_medium(out, lcd, em_px);
    return true;
}

bool lcd_ok()
{
#if defined(DIL_DW_LCD) && defined(DIL_GPU_DISPATCH)
    return gpu::selected() == gpu::Api::D3D11;
#else
    return false;
#endif
}

const detail::SysRaster g_sys = { &sys_glyph, &lcd_ok };

} // namespace

void set_raster(Raster mode)
{
    if (mode == Raster::Stb)
    {
        detail::set_sys_raster(nullptr, Raster::Stb);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(g_dw_m);
        if (!start())
        {
            detail::set_sys_raster(nullptr, Raster::Stb);
            return;
        }
    }
#if defined(DIL_DW_LCD)
    if (mode == Raster::DWriteClearType)
    {
        static const VariantShader v = [] {
            VariantShader s;
            s.d3d11      = kPsLcdText;
            s.d3d11_size = sizeof kPsLcdText;
            return s;
        }();
        register_variant_shader(Variant::LcdText, &v);
    }
#endif
    detail::set_sys_raster(&g_sys, mode);
}

void set_smoothing(Smoothing mode)
{
    {
        std::lock_guard<std::mutex> lock(g_dw_m);
        if (g_dw.smoothing == mode)
            return;
        g_dw.smoothing = mode;
    }
    if (raster() != Raster::Stb)
        reset_atlas();   // every DirectWrite glyph drawn the new way
}

Smoothing smoothing() { return g_dw.smoothing; }

} // namespace font
} // namespace dil
