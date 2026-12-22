"""The Porter-Duff modes a Canvas's globalCompositeOperation
names, as fixed-function blend states in all four backends from one factor
table (dil_draw.h porter_duff()); a blend mode for ordinary primitives
(DrawList::push_blend / pop_blend), which is how clearRect and putImageData
replace pixels; and recordings that keep it."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_draw.h', [
("""    Hue,
    Saturation,
    Color,
    Luminosity,
    Count,
};

// Darken needs one too: a MIN blend state would take a transparent part of the
// layer, (0, 0, 0, 0) premultiplied, as black.
inline bool blend_needs_shader(BlendMode m)
{
    return m == BlendMode::Darken || (m >= BlendMode::Overlay && m < BlendMode::Count);
}""",
 """    Hue,
    Saturation,
    Color,
    Luminosity,
    // The Porter-Duff modes (a Canvas's globalCompositeOperation):
    // fixed-function again, see porter_duff().
    SourceIn,
    SourceOut,
    SourceAtop,
    DestinationOver,
    DestinationIn,
    DestinationOut,
    DestinationAtop,
    Xor,
    Copy,
    Clear,
    Destination,
    Count,
};

// Darken needs one too: a MIN blend state would take a transparent part of the
// layer, (0, 0, 0, 0) premultiplied, as black.
inline bool blend_needs_shader(BlendMode m)
{
    return m == BlendMode::Darken || (m >= BlendMode::Overlay && m <= BlendMode::Luminosity);
}

// A Porter-Duff mode's factors, premultiplied: source * `src` + destination *
// `dst`, the same for colour and alpha, added. False for any other mode.
enum class BlendFactor : uint8_t { Zero, One, SrcAlpha, OneMinusSrcAlpha, DstAlpha, OneMinusDstAlpha };

inline bool porter_duff(BlendMode m, BlendFactor& src, BlendFactor& dst)
{
    using F = BlendFactor;
    switch (m)
    {
    case BlendMode::SourceIn:        src = F::DstAlpha;         dst = F::Zero;             return true;
    case BlendMode::SourceOut:       src = F::OneMinusDstAlpha; dst = F::Zero;             return true;
    case BlendMode::SourceAtop:      src = F::DstAlpha;         dst = F::OneMinusSrcAlpha; return true;
    case BlendMode::DestinationOver: src = F::OneMinusDstAlpha; dst = F::One;              return true;
    case BlendMode::DestinationIn:   src = F::Zero;             dst = F::SrcAlpha;         return true;
    case BlendMode::DestinationOut:  src = F::Zero;             dst = F::OneMinusSrcAlpha; return true;
    case BlendMode::DestinationAtop: src = F::OneMinusDstAlpha; dst = F::SrcAlpha;         return true;
    case BlendMode::Xor:             src = F::OneMinusDstAlpha; dst = F::OneMinusSrcAlpha; return true;
    case BlendMode::Copy:            src = F::One;              dst = F::Zero;             return true;
    case BlendMode::Clear:           src = F::Zero;             dst = F::Zero;             return true;
    case BlendMode::Destination:     src = F::Zero;             dst = F::One;              return true;
    default:                         return false;
    }
}"""),
("""        uint32_t  count    = 0;
        Sampler   sampler  = Sampler::Linear;
    };""",
 """        uint32_t  count    = 0;
        Sampler   sampler  = Sampler::Linear;
        BlendMode blend    = BlendMode::Normal;   // push_blend() in force
    };"""),
("""    // A fragment shader for a ShaderEffect, kept for the frame. Returns the""",
 """    // A blend mode for what is drawn from here to pop_blend(): a
    // fixed-function one only -- a Canvas's clearRect and putImageData draw
    // with Copy, its globalCompositeOperation with the Porter-Duff modes.
    // Nested pushes replace, and pop back to, the one before.
    void push_blend(BlendMode m);
    void pop_blend();

    // A fragment shader for a ShaderEffect, kept for the frame. Returns the"""),
])

# The state, and where a command takes it.
patch('dil/render/dil_draw.h', [
("""    std::vector<CustomEffect>  customs_;""",
 """    std::vector<CustomEffect>  customs_;
    BlendMode                  cur_blend_ = BlendMode::Normal;
    std::vector<BlendMode>     blend_stack_;"""),
])

patch('dil/render/dil_draw.cpp', [
("""        b.variant    = cur_variant_;
        b.vparams    = cur_vparams_;
        b.sampler    = cur_sampler_;
        b.idx_offset = (uint32_t)idx_.size();
        return;
    }
    if (b.tex_pass < 0 && !b.effect.any() && same_clip(b.clip, c) &&
        b.tex == t && b.pass == p && b.variant == cur_variant_ && b.vparams == cur_vparams_ &&
        b.sampler == cur_sampler_ && b.blend == BlendMode::Normal)
        return;""",
 """        b.variant    = cur_variant_;
        b.vparams    = cur_vparams_;
        b.sampler    = cur_sampler_;
        b.blend      = cur_blend_;
        b.idx_offset = (uint32_t)idx_.size();
        return;
    }
    if (b.tex_pass < 0 && !b.effect.any() && same_clip(b.clip, c) &&
        b.tex == t && b.pass == p && b.variant == cur_variant_ && b.vparams == cur_vparams_ &&
        b.sampler == cur_sampler_ && b.blend == cur_blend_)
        return;"""),
("""            r.tex     = d.tex;
            r.sampler = d.sampler;""",
 """            r.tex     = d.tex;
            r.sampler = d.sampler;
            r.blend   = d.blend;"""),
("""            const Sampler was = cur_sampler_;
            cur_sampler_ = run.sampler;
            open_cmd();
            reserve_more(idx_, run.count);
            for (uint32_t i = 0; i < run.count; ++i)
                idx_.push_back(r.idx[at + i] + base);
            close_cmd();
            cur_sampler_ = was;""",
 """            const Sampler   was       = cur_sampler_;
            const BlendMode was_blend = cur_blend_;
            cur_sampler_ = run.sampler;
            cur_blend_   = run.blend;
            open_cmd();
            reserve_more(idx_, run.count);
            for (uint32_t i = 0; i < run.count; ++i)
                idx_.push_back(r.idx[at + i] + base);
            close_cmd();
            cur_sampler_ = was;
            cur_blend_   = was_blend;"""),
("""int DrawList::add_shader(const char* fragment_source)
{""",
 """void DrawList::push_blend(BlendMode m)
{
    blend_stack_.push_back(cur_blend_);
    cur_blend_ = m;
    close_cmd();
}

void DrawList::pop_blend()
{
    if (blend_stack_.empty())
        return;
    cur_blend_ = blend_stack_.back();
    blend_stack_.pop_back();
    close_cmd();
}

int DrawList::add_shader(const char* fragment_source)
{"""),
])

patch('dil/render/dil_gl.cpp', [
("""    case BlendMode::Lighten:
        GLX(BlendEquationSeparate)(GL_MAX, GL_FUNC_ADD);
        GLX(BlendFuncSeparate)(GL_ONE, GL_ONE, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    default:
        GLX(BlendEquation)(GL_FUNC_ADD);
        GLX(BlendFuncSeparate)(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    }
}""",
 """    case BlendMode::Lighten:
        GLX(BlendEquationSeparate)(GL_MAX, GL_FUNC_ADD);
        GLX(BlendFuncSeparate)(GL_ONE, GL_ONE, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    default:
    {
        // The Porter-Duff modes, or source-over.
        BlendFactor s, d;
        GLX(BlendEquation)(GL_FUNC_ADD);
        if (porter_duff(m, s, d))
        {
            auto f = [](BlendFactor k) -> GLenum {
                switch (k)
                {
                case BlendFactor::Zero:             return GL_ZERO;
                case BlendFactor::One:              return GL_ONE;
                case BlendFactor::SrcAlpha:         return GL_SRC_ALPHA;
                case BlendFactor::OneMinusSrcAlpha: return GL_ONE_MINUS_SRC_ALPHA;
                case BlendFactor::DstAlpha:         return GL_DST_ALPHA;
                default:                            return GL_ONE_MINUS_DST_ALPHA;
                }
            };
            GLX(BlendFuncSeparate)(f(s), f(d), f(s), f(d));
        }
        else
            GLX(BlendFuncSeparate)(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    }
    }
}"""),
])

patch('dil/render/dil_d3d11.cpp', [
("""        switch (m)
        {
        case BlendMode::Add:
            r.SrcBlend = D3D11_BLEND_ONE; r.DestBlend = D3D11_BLEND_ONE; r.DestBlendAlpha = D3D11_BLEND_ONE;
            break;""",
 """        BlendFactor ps, pd;
        if (porter_duff(m, ps, pd))
        {
            // The Porter-Duff modes: the same factors for alpha.
            auto f = [](BlendFactor k) {
                switch (k)
                {
                case BlendFactor::Zero:             return D3D11_BLEND_ZERO;
                case BlendFactor::One:              return D3D11_BLEND_ONE;
                case BlendFactor::SrcAlpha:         return D3D11_BLEND_SRC_ALPHA;
                case BlendFactor::OneMinusSrcAlpha: return D3D11_BLEND_INV_SRC_ALPHA;
                case BlendFactor::DstAlpha:         return D3D11_BLEND_DEST_ALPHA;
                default:                            return D3D11_BLEND_INV_DEST_ALPHA;
                }
            };
            r.SrcBlend       = f(ps);
            r.DestBlend      = f(pd);
            r.SrcBlendAlpha  = f(ps);
            r.DestBlendAlpha = f(pd);
        }
        else switch (m)
        {
        case BlendMode::Add:
            r.SrcBlend = D3D11_BLEND_ONE; r.DestBlend = D3D11_BLEND_ONE; r.DestBlendAlpha = D3D11_BLEND_ONE;
            break;"""),
])

patch('dil/render/dil_vulkan.cpp', [
("""    case BlendMode::Lighten:
        ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.colorBlendOp        = VK_BLEND_OP_MAX;
        break;
    default:
        break;
    }""",
 """    case BlendMode::Lighten:
        ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.colorBlendOp        = VK_BLEND_OP_MAX;
        break;
    default:
    {
        // The Porter-Duff modes: the same factors for alpha.
        BlendFactor s, d;
        if (porter_duff(mode, s, d))
        {
            auto f = [](BlendFactor k) {
                switch (k)
                {
                case BlendFactor::Zero:             return VK_BLEND_FACTOR_ZERO;
                case BlendFactor::One:              return VK_BLEND_FACTOR_ONE;
                case BlendFactor::SrcAlpha:         return VK_BLEND_FACTOR_SRC_ALPHA;
                case BlendFactor::OneMinusSrcAlpha: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                case BlendFactor::DstAlpha:         return VK_BLEND_FACTOR_DST_ALPHA;
                default:                            return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
                }
            };
            ba.srcColorBlendFactor = ba.srcAlphaBlendFactor = f(s);
            ba.dstColorBlendFactor = ba.dstAlphaBlendFactor = f(d);
        }
        break;
    }
    }"""),
])

patch('dil/render/dil_metal.mm', [
("""    case BlendMode::Lighten:
        a.destinationRGBBlendFactor = MTLBlendFactorOne;
        a.rgbBlendOperation         = MTLBlendOperationMax;
        break;
    default:
        break;
    }""",
 """    case BlendMode::Lighten:
        a.destinationRGBBlendFactor = MTLBlendFactorOne;
        a.rgbBlendOperation         = MTLBlendOperationMax;
        break;
    default:
    {
        // The Porter-Duff modes: the same factors for alpha.
        BlendFactor s, dd;
        if (porter_duff(mode, s, dd))
        {
            auto f = [](BlendFactor k) {
                switch (k)
                {
                case BlendFactor::Zero:             return MTLBlendFactorZero;
                case BlendFactor::One:              return MTLBlendFactorOne;
                case BlendFactor::SrcAlpha:         return MTLBlendFactorSourceAlpha;
                case BlendFactor::OneMinusSrcAlpha: return MTLBlendFactorOneMinusSourceAlpha;
                case BlendFactor::DstAlpha:         return MTLBlendFactorDestinationAlpha;
                default:                            return MTLBlendFactorOneMinusDestinationAlpha;
                }
            };
            a.sourceRGBBlendFactor = a.sourceAlphaBlendFactor = f(s);
            a.destinationRGBBlendFactor = a.destinationAlphaBlendFactor = f(dd);
        }
        break;
    }
    }"""),
])
print('ok')
