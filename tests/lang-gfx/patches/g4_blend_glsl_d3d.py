"""fixed-function blend modes in GL and D3D11; Darken moves to the
shader modes; blend and round clip in the layer cache keys."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_draw.h', [
("""inline bool blend_needs_shader(BlendMode m) { return m >= BlendMode::Overlay && m < BlendMode::Count; }""",
 """// Darken needs one too: a MIN blend state would take a transparent part of the
// layer, (0, 0, 0, 0) premultiplied, as black.
inline bool blend_needs_shader(BlendMode m)
{
    return m == BlendMode::Darken || (m >= BlendMode::Overlay && m < BlendMode::Count);
}"""),
])

# --- GL
patch('dil/render/dil_gl.cpp', [
("""// The sampler object a command's Sampler binds to unit 0; 0 for Linear, which""",
 """// A fixed-function blend mode as GL's blend state, for one
// command; Normal puts back the premultiplied source-over everything else uses.
void set_blend(BlendMode m)
{
    switch (m)
    {
    case BlendMode::Add:
        GLX(BlendEquation)(GL_FUNC_ADD);
        GLX(BlendFuncSeparate)(GL_ONE, GL_ONE, GL_ONE, GL_ONE);
        break;
    case BlendMode::Multiply:
        // S*D + D*(1 - Sa): exact over an opaque backdrop.
        GLX(BlendEquation)(GL_FUNC_ADD);
        GLX(BlendFuncSeparate)(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    case BlendMode::Screen:
        GLX(BlendEquation)(GL_FUNC_ADD);
        GLX(BlendFuncSeparate)(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    case BlendMode::Lighten:
        GLX(BlendEquationSeparate)(GL_MAX, GL_FUNC_ADD);
        GLX(BlendFuncSeparate)(GL_ONE, GL_ONE, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    default:
        GLX(BlendEquation)(GL_FUNC_ADD);
        GLX(BlendFuncSeparate)(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    }
}

// The sampler object a command's Sampler binds to unit 0; 0 for Linear, which"""),
("""                glDrawElements(GL_TRIANGLES, (GLsizei)cmd.elem_count, GL_UNSIGNED_INT,
                               (const void*)(intptr_t)(cmd.idx_offset * sizeof(DrawIdx)));

                if (vp)
                    GLX(UseProgram)(b.program);""", """                // layer.blendMode: a blend state for this one
                // command. The modes that read the backdrop are G4b's.
                const bool blended = cmd.blend != BlendMode::Normal && !blend_needs_shader(cmd.blend);
                if (blended)
                    set_blend(cmd.blend);

                glDrawElements(GL_TRIANGLES, (GLsizei)cmd.elem_count, GL_UNSIGNED_INT,
                               (const void*)(intptr_t)(cmd.idx_offset * sizeof(DrawIdx)));

                if (blended)
                    set_blend(BlendMode::Normal);
                if (vp)
                    GLX(UseProgram)(b.program);"""),
("""                mix_i(h, (int64_t)c.tex);
                mix_i(h, (int64_t)c.sampler);""", """                mix_i(h, (int64_t)c.tex);
                mix_i(h, (int64_t)c.sampler);
                mix_i(h, (int64_t)c.blend);"""),
])

# --- D3D11
patch('dil/render/dil_d3d11.cpp', [
("""    ComPtr<ID3D11BlendState>    blend_on, blend_off;""",
 """    ComPtr<ID3D11BlendState>    blend_on, blend_off;
    ComPtr<ID3D11BlendState>    blend_modes[(int)BlendMode::Count];   // made when first asked"""),
("""// The sampler a command's Sampler asks for.""",
 """// The blend state for a fixed-function blend mode; Normal is
// blend_on.
ID3D11BlendState* blend_for(BlendMode m)
{
    Backend& b = be();
    if (m == BlendMode::Normal || blend_needs_shader(m))
        return b.blend_on.Get();
    ComPtr<ID3D11BlendState>& slot = b.blend_modes[(int)m];
    if (!slot)
    {
        D3D11_BLEND_DESC bd{};
        D3D11_RENDER_TARGET_BLEND_DESC& r = bd.RenderTarget[0];
        r.BlendEnable           = TRUE;
        r.BlendOp               = D3D11_BLEND_OP_ADD;
        r.SrcBlendAlpha         = D3D11_BLEND_ONE;
        r.DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
        r.BlendOpAlpha          = D3D11_BLEND_OP_ADD;
        r.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        switch (m)
        {
        case BlendMode::Add:
            r.SrcBlend = D3D11_BLEND_ONE; r.DestBlend = D3D11_BLEND_ONE; r.DestBlendAlpha = D3D11_BLEND_ONE;
            break;
        case BlendMode::Multiply:
            r.SrcBlend = D3D11_BLEND_DEST_COLOR; r.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
            break;
        case BlendMode::Screen:
            r.SrcBlend = D3D11_BLEND_ONE; r.DestBlend = D3D11_BLEND_INV_SRC_COLOR;
            break;
        default:   // Lighten
            r.SrcBlend = D3D11_BLEND_ONE; r.DestBlend = D3D11_BLEND_ONE; r.BlendOp = D3D11_BLEND_OP_MAX;
            break;
        }
        const HRESULT hr = b.dev->CreateBlendState(&bd, slot.GetAddressOf());
        if (FAILED(hr))
        {
            complain("blend state", hr);
            return b.blend_on.Get();
        }
    }
    return slot.Get();
}

// The sampler a command's Sampler asks for."""),
("""                bind_texture(srv);
                cx->DrawIndexed(cmd.elem_count, cmd.idx_offset, 0);
                if (vps)
                    cx->PSSetShader(b.ps[0].Get(), nullptr, 0);""", """                bind_texture(srv);
                // layer.blendMode: a blend state for this one command.
                const bool blended = cmd.blend != BlendMode::Normal && !blend_needs_shader(cmd.blend);
                if (blended)
                    cx->OMSetBlendState(blend_for(cmd.blend), blend_factor, 0xFFFFFFFFu);
                cx->DrawIndexed(cmd.elem_count, cmd.idx_offset, 0);
                if (blended)
                    cx->OMSetBlendState(b.blend_on.Get(), blend_factor, 0xFFFFFFFFu);
                if (vps)
                    cx->PSSetShader(b.ps[0].Get(), nullptr, 0);"""),
("""                mix_i(h, (int64_t)c.tex);
                mix_i(h, (int64_t)c.sampler);""", """                mix_i(h, (int64_t)c.tex);
                mix_i(h, (int64_t)c.sampler);
                mix_i(h, (int64_t)c.blend);"""),
])
print('ok')
