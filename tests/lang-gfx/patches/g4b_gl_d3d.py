"""blend modes that read the backdrop, in GL and Direct3D 11.

At a layer drawn back with such a mode, the backend copies the part of the
target under the quad into a backdrop texture (kept and grown, one per format),
binds it as a second texture and draws the quad with the BlendShader variant,
blending off -- the shader writes the finished pixel."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

# ---- the shared bit: the quad's corners and the backdrop map, in dil_draw.h
patch('dil/render/dil_draw.h', [
("""inline bool blend_needs_shader(BlendMode m)
{
    return m == BlendMode::Darken || (m >= BlendMode::Overlay && m < BlendMode::Count);
}""", """inline bool blend_needs_shader(BlendMode m)
{
    return m == BlendMode::Darken || (m >= BlendMode::Overlay && m < BlendMode::Count);
}

// For a backend drawing a layer back with a blend mode that reads the
// backdrop: the region of the target under the quad, and the
// map from the layer's uv to the backdrop copy's.
//
// `p0`, `p1`, `p3` are the quad's corners at uv (0,0), (1,0) and (0,1) in the
// target's pixels, rows from the top; `sc` the scissor there; `tw`, `th` the
// target's size. On success `r` is the region to copy (x, y, w, h, rows from
// the top) and `vp` holds the BlendShader's parameters for a copy placed at
// (0, 0) of a texture `cw` x `ch` -- with its rows from the bottom when
// `flip` (a GL read of the screen).
struct BackdropRegion
{
    int x = 0, y = 0, w = 0, h = 0;
};
bool backdrop_region(Vec2 p0, Vec2 p1, Vec2 p3, int sx0, int sy0, int sx1, int sy1, int tw, int th,
                     BackdropRegion& r);
void backdrop_params(BlendMode m, Vec2 p0, Vec2 p1, Vec2 p3, const BackdropRegion& r, int cw, int ch,
                     bool flip, VariantParams& vp);"""),
])

patch('dil/render/dil_draw.cpp', [
("""void DrawList::set_variant(Variant v, const VariantParams* p)
{""", """bool backdrop_region(Vec2 p0, Vec2 p1, Vec2 p3, int sx0, int sy0, int sx1, int sy1, int tw, int th,
                     BackdropRegion& r)
{
    const Vec2  p2(p1.x + p3.x - p0.x, p1.y + p3.y - p0.y);
    const float x0 = fminf(fminf(p0.x, p1.x), fminf(p2.x, p3.x));
    const float y0 = fminf(fminf(p0.y, p1.y), fminf(p2.y, p3.y));
    const float x1 = fmaxf(fmaxf(p0.x, p1.x), fmaxf(p2.x, p3.x));
    const float y1 = fmaxf(fmaxf(p0.y, p1.y), fmaxf(p2.y, p3.y));
    int ix0 = (int)floorf(x0), iy0 = (int)floorf(y0), ix1 = (int)ceilf(x1), iy1 = (int)ceilf(y1);
    ix0 = ix0 < sx0 ? sx0 : ix0;
    iy0 = iy0 < sy0 ? sy0 : iy0;
    ix1 = ix1 > sx1 ? sx1 : ix1;
    iy1 = iy1 > sy1 ? sy1 : iy1;
    ix0 = ix0 < 0 ? 0 : ix0;
    iy0 = iy0 < 0 ? 0 : iy0;
    ix1 = ix1 > tw ? tw : ix1;
    iy1 = iy1 > th ? th : iy1;
    if (ix1 <= ix0 || iy1 <= iy0)
        return false;
    r.x = ix0;
    r.y = iy0;
    r.w = ix1 - ix0;
    r.h = iy1 - iy0;
    return true;
}

void backdrop_params(BlendMode m, Vec2 p0, Vec2 p1, Vec2 p3, const BackdropRegion& r, int cw, int ch,
                     bool flip, VariantParams& vp)
{
    // The quad is an affine image of the uv square, so the backdrop's uv is
    // an affine map of the layer's: bd = (P(uv) - r.origin) / copy size.
    const float kx = 1.0f / (float)cw, ky = 1.0f / (float)ch;
    const Vec2  ex(p1.x - p0.x, p1.y - p0.y), ey(p3.x - p0.x, p3.y - p0.y);
    vp = VariantParams{};
    vp.p[0] = (float)(int)m;
    vp.p[4] = ex.x * kx;
    vp.p[5] = ey.x * kx;
    vp.p[8] = (p0.x - (float)r.x) * kx;
    if (!flip)
    {
        vp.p[6] = ex.y * ky;
        vp.p[7] = ey.y * ky;
        vp.p[9] = (p0.y - (float)r.y) * ky;
    }
    else
    {
        // The copy's row 0 is the region's bottom row.
        vp.p[6] = -ex.y * ky;
        vp.p[7] = -ey.y * ky;
        vp.p[9] = ((float)(r.y + r.h) - p0.y) * ky;
    }
}

void DrawList::set_variant(Variant v, const VariantParams* p)
{"""),
])

# ---- GL
patch('dil/render/dil_gl.cpp', [
("""    GLint  u_p      = -1;   // a variant's uP[4]
};""", """    GLint  u_p      = -1;   // a variant's uP[4]
    GLint  u_tex1   = -1;   // a variant's second texture (the backdrop, G4b)
};"""),
("""    "#define uP3 uP[3]\\n"
    "in highp vec2 vUV;\\n\"""", """    "#define uP3 uP[3]\\n"
    "uniform sampler2D uTex1;\\n"
    "in highp vec2 vUV;\\n\""""),
("""    out.u_p      = GLX(GetUniformLocation)(p, "uP");
    return true;""", """    out.u_p      = GLX(GetUniformLocation)(p, "uP");
    out.u_tex1   = GLX(GetUniformLocation)(p, "uTex1");
    return true;"""),
("""    // Sampler objects for Sampler::Nearest and Sampler::Mipmap,""",
 """    // The backdrop copy a blend mode reads: grown, never shrunk.
    GLuint backdrop = 0;
    int    backdrop_w = 0, backdrop_h = 0;

    // Sampler objects for Sampler::Nearest and Sampler::Mipmap,"""),
("""    for (GLuint& s : b.samplers)
        if (s) GLX(DeleteSamplers)(1, &s);""", """    for (GLuint& s : b.samplers)
        if (s) GLX(DeleteSamplers)(1, &s);
    if (b.backdrop) glDeleteTextures(1, &b.backdrop);"""),
("""// The sampler object a command's Sampler binds to unit 0; 0 for Linear, which""",
 """// Copies `r` (rows from the top of a target `th` tall) of the framebuffer
// being drawn into, into the backdrop texture; its size, for the map.
bool copy_backdrop(const BackdropRegion& r, bool screen, int th, int& cw, int& ch)
{
    Backend& b = be();
    if (!b.backdrop || b.backdrop_w < r.w || b.backdrop_h < r.h)
    {
        int w = b.backdrop_w > r.w ? b.backdrop_w : r.w, h = b.backdrop_h > r.h ? b.backdrop_h : r.h;
        w = (w + 63) & ~63;
        h = (h + 63) & ~63;
        if (!b.backdrop)
            glGenTextures(1, &b.backdrop);
        glBindTexture(GL_TEXTURE_2D, b.backdrop);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        b.backdrop_w = w;
        b.backdrop_h = h;
    }
    glBindTexture(GL_TEXTURE_2D, b.backdrop);
    // The screen's rows count from the bottom; a layer's from the top.
    const int y = screen ? th - (r.y + r.h) : r.y;
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, r.x, y, r.w, r.h);
    cw = b.backdrop_w;
    ch = b.backdrop_h;
    return true;
}

// The sampler object a command's Sampler binds to unit 0; 0 for Linear, which"""),
("""                // A shader variant: its own program for this one command, with
                // its parameters, then back to the main one.
                const Program* vp = cmd.variant != Variant::None ? variant_program(cmd.variant) : nullptr;
                if (vp)""", """                // A layer drawn back with a blend mode that reads the backdrop
                // The target under it copied, bound second,
                // and the BlendShader drawing the finished pixels, blending off.
                if (cmd.tex_pass >= 0 && blend_needs_shader(cmd.blend))
                {
                    const Program* bp = variant_program(Variant::BlendShader);
                    const DrawIdx  q  = idx[cmd.idx_offset];
                    // Corners in the target's pixels, rows from the top.
                    auto corner = [&](DrawIdx i) {
                        const Vec2 v = vtx[i].pos;
                        return Vec2((v.x - ox) * kx, (v.y - oy) * ky);
                    };
                    const int sy_top = pi == 0 ? vh - (y + h) : y;   // the scissor, rows from the top
                    BackdropRegion br;
                    int cw = 0, ch = 0;
                    if (bp && backdrop_region(corner(q), corner(q + 1), corner(q + 3), x, sy_top, x + w,
                                              sy_top + h, vw, vh, br) &&
                        copy_backdrop(br, pi == 0, vh, cw, ch))
                    {
                        VariantParams bvp;
                        backdrop_params(cmd.blend, corner(q), corner(q + 1), corner(q + 3), br, cw, ch, pi == 0,
                                        bvp);
                        GLX(ActiveTexture)(GL_TEXTURE0 + 1);
                        glBindTexture(GL_TEXTURE_2D, b.backdrop);
                        GLX(ActiveTexture)(GL_TEXTURE0);
                        GLX(UseProgram)(bp->prog);
                        if (bp->u_proj >= 0)
                            GLX(UniformMatrix4fv)(bp->u_proj, 1, GL_FALSE, proj);
                        if (bp->u_tex >= 0)
                            GLX(Uniform1i)(bp->u_tex, 0);
                        if (bp->u_tex1 >= 0)
                            GLX(Uniform1i)(bp->u_tex1, 1);
                        if (bp->u_p >= 0)
                            GLX(Uniform4fv)(bp->u_p, 4, bvp.p);
                        const int ti = made[(size_t)cmd.tex_pass];
                        glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)ti].tex);
                        glDisable(GL_BLEND);
                        glDrawElements(GL_TRIANGLES, (GLsizei)cmd.elem_count, GL_UNSIGNED_INT,
                                       (const void*)(intptr_t)(cmd.idx_offset * sizeof(DrawIdx)));
                        glEnable(GL_BLEND);
                        GLX(UseProgram)(b.program);
                        continue;
                    }
                }

                // A shader variant: its own program for this one command, with
                // its parameters, then back to the main one.
                const Program* vp = cmd.variant != Variant::None ? variant_program(cmd.variant) : nullptr;
                if (vp)"""),
])

# ---- D3D11
patch('dil/render/dil_d3d11.cpp', [
("""    // The shader variants, made the first time a command asks.""",
 """    // The backdrop copies a blend mode reads: one for the
    // screen's format, one for the layers', grown and kept.
    struct Backdrop
    {
        ComPtr<ID3D11Texture2D>          tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        int                              w = 0, h = 0;
    } backdrop[2];

    // The shader variants, made the first time a command asks."""),
("""// The blend state for a fixed-function blend mode; Normal is""",
 """// Copies `r` of `src` (format `fmt`) into the backdrop for that format, grown
// as needed; its srv and size, for the map. `slot` 0 is the screen's.
ID3D11ShaderResourceView* copy_backdrop(ID3D11Resource* src, DXGI_FORMAT fmt, int slot, const BackdropRegion& r,
                                        int& cw, int& ch)
{
    Backend& b = be();
    auto& d = b.backdrop[slot];
    if (!d.tex || d.w < r.w || d.h < r.h)
    {
        int w = d.w > r.w ? d.w : r.w, h = d.h > r.h ? d.h : r.h;
        w = (w + 63) & ~63;
        h = (h + 63) & ~63;
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = (UINT)w;
        td.Height           = (UINT)h;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = fmt;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
        d = {};
        HRESULT hr = b.dev->CreateTexture2D(&td, nullptr, d.tex.GetAddressOf());
        if (SUCCEEDED(hr))
            hr = b.dev->CreateShaderResourceView(d.tex.Get(), nullptr, d.srv.GetAddressOf());
        if (FAILED(hr))
        {
            complain("backdrop texture", hr);
            d = {};
            return nullptr;
        }
        d.w = w;
        d.h = h;
    }
    D3D11_BOX box{ (UINT)r.x, (UINT)r.y, 0, (UINT)(r.x + r.w), (UINT)(r.y + r.h), 1 };
    b.ctx->CopySubresourceRegion(d.tex.Get(), 0, 0, 0, 0, src, 0, &box);
    cw = d.w;
    ch = d.h;
    return d.srv.Get();
}

// The blend state for a fixed-function blend mode; Normal is"""),
("""                // A shader variant: its own pixel shader and parameters for this
                // one command, then the main shader and constants again.""",
 """                // A layer drawn back with a blend mode that reads the backdrop
                // The target under it copied, bound second,
                // and the BlendShader drawing the finished pixels, blending off.
                if (cmd.tex_pass >= 0 && blend_needs_shader(cmd.blend))
                {
                    ID3D11PixelShader* bps = variant_ps(Variant::BlendShader);
                    const DrawIdx      q   = dl.indices()[cmd.idx_offset];
                    auto corner = [&](DrawIdx i) {
                        const Vec2 v = vtx[i].pos;
                        return Vec2((v.x - ox) * kx, (v.y - oy) * ky);
                    };
                    ComPtr<ID3D11Resource> src;
                    if (pi == 0)
                        screen->GetResource(src.GetAddressOf());
                    else
                        src = b.targets[(size_t)made[pi]].tex;
                    BackdropRegion br;
                    int cw = 0, ch = 0;
                    ID3D11ShaderResourceView* bsrv = nullptr;
                    if (bps && src &&
                        backdrop_region(corner(q), corner(q + 1), corner(q + 3), (int)fx0, (int)fy0, (int)fx1,
                                        (int)fy1, vw, vh, br))
                    {
                        D3D11_RENDER_TARGET_VIEW_DESC rd{};
                        if (pi == 0)
                            screen->GetDesc(&rd);
                        const DXGI_FORMAT f = pi == 0 ? rd.Format : DXGI_FORMAT_R8G8B8A8_UNORM;
                        bsrv = copy_backdrop(src.Get(), f, pi == 0 ? 0 : 1, br, cw, ch);
                    }
                    if (bsrv)
                    {
                        VariantParams bvp;
                        backdrop_params(cmd.blend, corner(q), corner(q + 1), corner(q + 3), br, cw, ch, false, bvp);
                        cx->PSSetShader(bps, nullptr, 0);
                        set_consts(proj, premul, r8, nullptr, 0, 0, 0.0f, 0.0f, &bvp);
                        consts_set = false;
                        ID3D11ShaderResourceView* two[2] = { srv, bsrv };
                        cx->PSSetShaderResources(0, 2, two);
                        cx->OMSetBlendState(b.blend_off.Get(), blend_factor, 0xFFFFFFFFu);
                        cx->DrawIndexed(cmd.elem_count, cmd.idx_offset, 0);
                        cx->OMSetBlendState(b.blend_on.Get(), blend_factor, 0xFFFFFFFFu);
                        ID3D11ShaderResourceView* none[2] = { nullptr, nullptr };
                        cx->PSSetShaderResources(0, 2, none);
                        cx->PSSetShader(b.ps[0].Get(), nullptr, 0);
                        continue;
                    }
                }

                // A shader variant: its own pixel shader and parameters for this
                // one command, then the main shader and constants again."""),
])
print('ok')
