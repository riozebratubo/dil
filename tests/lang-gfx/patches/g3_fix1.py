"""The graphics work fixes: (1) D3D11's Linear sampler must not read mipmaps another
Image made on a shared texture -- a trilinear sampler of its own for Mipmap;
(2) layer.textureSize draws the subtree under a scale into a scaled box, so
fringes and clips are at the texture's resolution, and draws back over the
item's own box."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_d3d11.cpp', [
("""    ComPtr<ID3D11SamplerState>  sampler;          // trilinear: Linear, and Mipmap where there are mips
    ComPtr<ID3D11SamplerState>  sampler_point;    // Sampler::Nearest, made when first asked""",
 """    ComPtr<ID3D11SamplerState>  sampler;          // Linear: level 0 only, as GL's textures filter
    ComPtr<ID3D11SamplerState>  sampler_point;    // Sampler::Nearest, made when first asked
    ComPtr<ID3D11SamplerState>  sampler_mip;      // Sampler::Mipmap: trilinear, made when first asked"""),
("""    sd.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD   = D3D11_FLOAT32_MAX;
    hr = b.dev->CreateSamplerState(&sd, b.sampler.GetAddressOf());""",
 """    sd.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    // Level 0 only: a texture another Image had mipmapped is
    // filtered through its mips only by a command that asks for Mipmap.
    sd.MaxLOD   = 0.0f;
    hr = b.dev->CreateSamplerState(&sd, b.sampler.GetAddressOf());"""),
("""ID3D11SamplerState* sampler_for(Sampler s)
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
}""", """ID3D11SamplerState* sampler_for(Sampler s)
{
    Backend& b = be();
    if (s == Sampler::Linear)
        return b.sampler.Get();
    ComPtr<ID3D11SamplerState>& slot = s == Sampler::Nearest ? b.sampler_point : b.sampler_mip;
    if (!slot)
    {
        D3D11_SAMPLER_DESC sd{};
        sd.Filter   = s == Sampler::Nearest ? D3D11_FILTER_MIN_MAG_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD   = s == Sampler::Nearest ? 0.0f : D3D11_FLOAT32_MAX;
        const HRESULT hr = b.dev->CreateSamplerState(&sd, slot.GetAddressOf());
        if (FAILED(hr))
        {
            complain("sampler", hr);
            return b.sampler.Get();
        }
    }
    return slot.Get();
}"""),
])

patch('dil/render/dil_draw.h', [
("""    // layer.textureSize: the texture's size in pixels when it is
    // not the box's -- the box is then drawn scaled to fill it. 0 is the box.
    int tex_w = 0, tex_h = 0;""", """    // layer.textureSize: the texture's size in pixels when it is
    // not the box's. The subtree is then drawn under a scale into `box`, which
    // is the item's box scaled to that size, and drawn back over `back_box`,
    // the item's own. 0 is the box's own size.
    int      tex_w = 0, tex_h = 0;
    ClipRect back_box;"""),
])

patch('dil/render/dil_draw.cpp', [
("""    DrawPass p;
    p.box    = box;
    p.depth  = (int)pass_stack_.size();
    p.tex_w  = tex_w > 0 ? (tex_w > 4096 ? 4096 : tex_w) : 0;
    p.tex_h  = tex_h > 0 ? (tex_h > 4096 ? 4096 : tex_h) : 0;
    p.mipmap = mipmap;
    passes_.push_back(p);""", """    DrawPass p;
    p.box    = box;
    p.depth  = (int)pass_stack_.size();
    p.tex_w  = tex_w > 0 && tex_h > 0 ? (tex_w > 4096 ? 4096 : tex_w) : 0;
    p.tex_h  = tex_w > 0 && tex_h > 0 ? (tex_h > 4096 ? 4096 : tex_h) : 0;
    p.mipmap = mipmap;

    // layer.textureSize: the subtree drawn under a scale, into the box scaled
    // to the texture's size, so its edges and its clips come out at that
    // resolution rather than being magnified afterwards.
    float kx = 1.0f, ky = 1.0f;
    if (p.tex_w > 0)
    {
        kx = (float)p.tex_w / (box.x1 - box.x0);
        ky = (float)p.tex_h / (box.y1 - box.y0);
        p.back_box = box;
        p.box      = ClipRect{ box.x0 * kx, box.y0 * ky, box.x0 * kx + (float)p.tex_w,
                               box.y0 * ky + (float)p.tex_h };
        box        = p.box;
    }
    passes_.push_back(p);"""),
("""    layer_xf_stack_.push_back(xf_);
    xf_ = Mat2D{};
    refresh_transform();

    clip_stack_.push_back(box);""", """    layer_xf_stack_.push_back(xf_);
    xf_ = p.tex_w > 0 ? Mat2D::scaling(kx, ky) : Mat2D{};
    refresh_transform();

    clip_stack_.push_back(box);"""),
("""    const ClipRect  b = passes_[(size_t)pass].box;
    const uint32_t  tint =""", """    const ClipRect  b = passes_[(size_t)pass].tex_w > 0 ? passes_[(size_t)pass].back_box
                                                         : passes_[(size_t)pass].box;
    const uint32_t  tint ="""),
])
print('ok')
