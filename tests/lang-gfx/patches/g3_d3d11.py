"""samplers, mipmaps and layer texture sizes in the Direct3D 11 backend."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_d3d11.cpp', [
("""struct Target
{
    ComPtr<ID3D11Texture2D>          tex;
    ComPtr<ID3D11RenderTargetView>   rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
    int  w = 0, h = 0;
    bool busy = false;""", """struct Target
{
    ComPtr<ID3D11Texture2D>          tex;
    ComPtr<ID3D11RenderTargetView>   rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
    int  w = 0, h = 0;
    bool mips = false;   // a full mip chain (layer.mipmap)
    bool busy = false;"""),
("""    ComPtr<ID3D11SamplerState>  sampler;""", """    ComPtr<ID3D11SamplerState>  sampler;          // trilinear: Linear, and Mipmap where there are mips
    ComPtr<ID3D11SamplerState>  sampler_point;    // Sampler::Nearest, made when first asked"""),
("""int take_target(int w, int h)
{
    Backend& b = be();
    if (w <= 0 || h <= 0)
        return -1;
    if (w > 4096) w = 4096;
    if (h > 4096) h = 4096;

    for (size_t i = 0; i < b.targets.size(); ++i)
        if (!b.targets[i].busy && !b.targets[i].held && b.targets[i].w == w && b.targets[i].h == h)""",
 """int take_target(int w, int h, bool mips = false)
{
    Backend& b = be();
    if (w <= 0 || h <= 0)
        return -1;
    if (w > 4096) w = 4096;
    if (h > 4096) h = 4096;

    for (size_t i = 0; i < b.targets.size(); ++i)
        if (!b.targets[i].busy && !b.targets[i].held && b.targets[i].w == w && b.targets[i].h == h &&
            b.targets[i].mips == mips)"""),
("""    Target t;
    t.w = w;
    t.h = h;
    D3D11_TEXTURE2D_DESC d{};
    d.Width            = (UINT)w;
    d.Height           = (UINT)h;
    d.MipLevels        = 1;
    d.ArraySize        = 1;
    d.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage            = D3D11_USAGE_DEFAULT;
    d.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;""", """    Target t;
    t.w    = w;
    t.h    = h;
    t.mips = mips;
    D3D11_TEXTURE2D_DESC d{};
    d.Width            = (UINT)w;
    d.Height           = (UINT)h;
    d.MipLevels        = mips ? 0 : 1;   // 0: the whole chain
    d.ArraySize        = 1;
    d.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage            = D3D11_USAGE_DEFAULT;
    d.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    d.MiscFlags        = mips ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;"""),
# point sampler
("""void bind_texture(ID3D11ShaderResourceView* srv)
{""", """// The sampler a command's Sampler asks for.
ID3D11SamplerState* sampler_for(Sampler s)
{
    Backend& b = be();
    if (s != Sampler::Nearest)
        return b.sampler.Get();
    if (!b.sampler_point)
    {
        D3D11_SAMPLER_DESC sd{};
        sd.Filter   = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD   = D3D11_FLOAT32_MAX;
        const HRESULT hr = b.dev->CreateSamplerState(&sd, b.sampler_point.GetAddressOf());
        if (FAILED(hr))
        {
            complain("point sampler", hr);
            return b.sampler.Get();
        }
    }
    return b.sampler_point.Get();
}

void bind_texture(ID3D11ShaderResourceView* srv)
{"""),
# make_mipmapped
("""void destroy_texture(TextureId tex)
{""", """bool make_mipmapped(TextureId tex)
{
    Backend& b = be();
    if (!b.ready || tex == 0 || tex > b.textures.size() || !b.textures[tex - 1].tex)
        return false;
    Texture& t = b.textures[tex - 1];
    if (t.fmt != Format::RGBA8)
        return false;
    // A texture of one level cannot grow more: a new one with the whole
    // chain, level 0 copied across, the rest made from it.
    D3D11_TEXTURE2D_DESC d{};
    d.Width            = (UINT)t.w;
    d.Height           = (UINT)t.h;
    d.MipLevels        = 0;
    d.ArraySize        = 1;
    d.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage            = D3D11_USAGE_DEFAULT;
    d.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    d.MiscFlags        = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    ComPtr<ID3D11Texture2D>          nt;
    ComPtr<ID3D11ShaderResourceView> ns;
    HRESULT hr = b.dev->CreateTexture2D(&d, nullptr, nt.GetAddressOf());
    if (SUCCEEDED(hr))
        hr = b.dev->CreateShaderResourceView(nt.Get(), nullptr, ns.GetAddressOf());
    if (FAILED(hr))
    {
        complain("mipmapped texture", hr);
        return false;
    }
    b.ctx->CopySubresourceRegion(nt.Get(), 0, 0, 0, 0, t.tex.Get(), 0, nullptr);
    b.ctx->GenerateMips(ns.Get());
    t.tex = nt;
    t.srv = ns;
    return true;
}

void destroy_texture(TextureId tex)
{"""),
# key: texture size and mipmap flag
("""            uint64_t h = 1469598103934665603ull;
            const ClipRect& bx = passes[pi].box;
            mix_f(h, bx.x0); mix_f(h, bx.y0); mix_f(h, bx.x1); mix_f(h, bx.y1);
            for (int ci : of_pass[pi])""", """            uint64_t h = 1469598103934665603ull;
            const ClipRect& bx = passes[pi].box;
            mix_f(h, bx.x0); mix_f(h, bx.y0); mix_f(h, bx.x1); mix_f(h, bx.y1);
            mix_i(h, passes[pi].tex_w); mix_i(h, passes[pi].tex_h); mix_i(h, passes[pi].mipmap);
            for (int ci : of_pass[pi])"""),
("""            else
            {
                vw = (int)(p.box.x1 - p.box.x0 + 0.5f);
                vh = (int)(p.box.y1 - p.box.y0 + 0.5f);
                const int ti = take_target(vw, vh);""", """            else
            {
                // layer.textureSize: a texture of its own size, the box drawn
                // scaled to fill it.
                vw = p.tex_w > 0 ? p.tex_w : (int)(p.box.x1 - p.box.x0 + 0.5f);
                vh = p.tex_h > 0 ? p.tex_h : (int)(p.box.y1 - p.box.y0 + 0.5f);
                const int ti = take_target(vw, vh);"""),
("""            float last_premul = -1.0f, last_r8 = -1.0f;
            bool  consts_set  = false;   // the pass's projection is in the buffer
""", """            float last_premul = -1.0f, last_r8 = -1.0f;
            bool  consts_set  = false;   // the pass's projection is in the buffer
            Sampler bound_sampler = Sampler::Linear;
            // Box pixels to target pixels: 1 unless the layer has a texture size of its own.
            const float kx = pi == 0 ? 1.0f : (float)vw / (p.box.x1 - p.box.x0);
            const float ky = pi == 0 ? 1.0f : (float)vh / (p.box.y1 - p.box.y0);
"""),
("""                const float fx0 = floorf(cmd.clip.x0 - ox);
                const float fx1 = ceilf(cmd.clip.x1 - ox);
                const float fy0 = floorf(cmd.clip.y0 - oy);
                const float fy1 = ceilf(cmd.clip.y1 - oy);""", """                const float fx0 = floorf((cmd.clip.x0 - ox) * kx);
                const float fx1 = ceilf((cmd.clip.x1 - ox) * kx);
                const float fy0 = floorf((cmd.clip.y0 - oy) * ky);
                const float fy1 = ceilf((cmd.clip.y1 - oy) * ky);"""),
("""                // A shader variant: its own pixel shader and parameters for this
                // one command, then the main shader and constants again.""", """                if (cmd.sampler != bound_sampler)
                {
                    ID3D11SamplerState* smp[1] = { sampler_for(cmd.sampler) };
                    cx->PSSetSamplers(0, 1, smp);
                    bound_sampler = cmd.sampler;
                }

                // A shader variant: its own pixel shader and parameters for this
                // one command, then the main shader and constants again."""),
("""                if (vps)
                    cx->PSSetShader(b.ps[0].Get(), nullptr, 0);
            }
        }""", """                if (vps)
                    cx->PSSetShader(b.ps[0].Get(), nullptr, 0);
            }
            if (bound_sampler != Sampler::Linear)
            {
                ID3D11SamplerState* smp[1] = { b.sampler.Get() };
                cx->PSSetSamplers(0, 1, smp);
            }
        }"""),
("""            made[(size_t)cmd.tex_pass] = result;
            ++g_stats.effect_passes;
            restore_blend();
            // The next pass draws from the frame's own buffers again.
            ID3D11Buffer* vb[1] = { b.vbo.Get() };
            cx->IASetVertexBuffers(0, 1, vb, &stride, &zero);
            cx->IASetIndexBuffer(b.ibo.Get(), DXGI_FORMAT_R32_UINT, 0);
        }
    }""", """            made[(size_t)cmd.tex_pass] = result;
            ++g_stats.effect_passes;
            restore_blend();
            // The next pass draws from the frame's own buffers again.
            ID3D11Buffer* vb[1] = { b.vbo.Get() };
            cx->IASetVertexBuffers(0, 1, vb, &stride, &zero);
            cx->IASetIndexBuffer(b.ibo.Get(), DXGI_FORMAT_R32_UINT, 0);
        }

        // layer.mipmap: the finished texture copied into one
        // with a mip chain, which is then made, before the level above draws
        // it back. A cached one has them already.
        for (size_t pi = 1; pi < passes.size(); ++pi)
        {
            if (passes[pi].depth != level || !passes[pi].mipmap || hit[pi] || made[pi] < 0)
                continue;
            const int src = made[pi];
            const int dst = take_target(b.targets[(size_t)src].w, b.targets[(size_t)src].h, true);
            if (dst < 0)
                continue;
            set_target(nullptr);
            cx->CopySubresourceRegion(b.targets[(size_t)dst].tex.Get(), 0, 0, 0, 0,
                                      b.targets[(size_t)src].tex.Get(), 0, nullptr);
            cx->GenerateMips(b.targets[(size_t)dst].srv.Get());
            made[pi] = dst;
        }
    }"""),
])
print('ok')
