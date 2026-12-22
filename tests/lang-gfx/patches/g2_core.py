"""The graphics work core: shader variants on draw commands (dil_draw.h/.cpp).

A command may be drawn with a variant of the main shader -- a gradient, later a
rounded clip on a layer drawn back -- with 64 bytes of parameters of its own.
The shaders for a variant are registered by the feature's own translation unit
(register_variant_shader), so an app that never draws one links none of them.
"""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_draw.h', [
("""// A run of indices sharing a clip rectangle, a texture and a pass.
struct DrawCmd
{""", """//-----------------------------------------------------------------------------
// Shader variants
//-----------------------------------------------------------------------------

// What a command is drawn with when it is not the main shader. Each is a
// fragment shader of its own -- never a branch in the main one -- that reads
// the same vertex (`uv` meaning whatever the variant says) and 64 bytes of
// parameters, `uP[4]`.
enum class Variant : uint8_t
{
    None,        // the main shader
    Gradient,    // a gradient through a ramp in a texture: uv is gradient space
    RoundClip,   // a layer drawn back through a rounded-rectangle mask
    Count,
};

struct VariantParams
{
    float p[16] = {};
};

// The one variant's shaders, for every backend, registered by the feature
// that draws with it before its first command (register_variant_shader()):
// a pointer table, so an app that draws no gradient links no gradient shader.
// A backend with nothing registered for a command's variant draws it with
// the main shader.
struct VariantShader
{
    const char*          glsl       = nullptr;   // the body after dil_gl.cpp's variant prelude
    const unsigned char* d3d11      = nullptr;   // fxc's bytecode (ps_4_0)
    size_t               d3d11_size = 0;
    const uint32_t*      spirv      = nullptr;   // SPIR-V words (the built-in fragment interface)
    size_t               spirv_size = 0;         // in bytes
    const char*          msl        = nullptr;   // a whole MSL library
    const char*          msl_entry  = nullptr;   // its fragment function
};

void                 register_variant_shader(Variant v, const VariantShader* s);
const VariantShader* variant_shader(Variant v);

// A run of indices sharing a clip rectangle, a texture and a pass.
struct DrawCmd
{"""),
("""    // What to do to the pixels as they are drawn. Only ever set on the command
    // that draws a layer back, which is why it is one field rather than a
    // stack of state like the clip rectangle.
    EffectParams effect;
};""", """    // What to do to the pixels as they are drawn. Only ever set on the command
    // that draws a layer back, which is why it is one field rather than a
    // stack of state like the clip rectangle.
    EffectParams effect;

    // The shader variant and its parameters (an index into
    // DrawList::variant_params()), or Variant::None and -1.
    Variant variant = Variant::None;
    int16_t vparams = -1;
};"""),
("""    void push_texture(TextureId t);
    void pop_texture();
""", """    void push_texture(TextureId t);
    void pop_texture();

    //-- shader variants -------------------------------------------
    //
    // Everything drawn while a variant is set is drawn with it. set_variant()
    // with Variant::None goes back to the main shader. A recording refuses
    // anything drawn with a variant, as it does a layer.

    void set_variant(Variant v, const VariantParams* p = nullptr);
    Variant variant() const { return cur_variant_; }
    const std::vector<VariantParams>& variant_params() const { return vparams_; }

    // Sets `uv` of every vertex written since `from` (a vtx_index()) to
    // `m` applied to where the vertex is in the coordinates being drawn in --
    // undoing the transform in force -- so a variant can read positions in an
    // item's own space whatever the item is turned or scaled by.
    void remap_uv(DrawIdx from, const Mat2D& m);
"""),
("""    std::vector<std::string> shaders_;
""", """    std::vector<std::string> shaders_;

    std::vector<VariantParams> vparams_;
    Variant                    cur_variant_ = Variant::None;
    int16_t                    cur_vparams_ = -1;
"""),
("""struct RecordMark
{
    size_t  vtx = 0, idx = 0, cmds = 0, passes = 0, shaders = 0;
    DrawCmd last;
};""", """struct RecordMark
{
    size_t  vtx = 0, idx = 0, cmds = 0, passes = 0, shaders = 0, vparams = 0;
    DrawCmd last;
};"""),
])

patch('dil/render/dil_draw.cpp', [
("""void DrawList::begin(ClipRect r)
{
    vtx_.clear();""", """//-----------------------------------------------------------------------------
// Shader variants
//-----------------------------------------------------------------------------

namespace {

const VariantShader* g_variants[(int)Variant::Count] = {};

} // namespace

void register_variant_shader(Variant v, const VariantShader* s)
{
    if ((int)v > 0 && (int)v < (int)Variant::Count)
        g_variants[(int)v] = s;
}

const VariantShader* variant_shader(Variant v)
{
    return (int)v > 0 && (int)v < (int)Variant::Count ? g_variants[(int)v] : nullptr;
}

void DrawList::set_variant(Variant v, const VariantParams* p)
{
    if (v == Variant::None || !p || vparams_.size() >= 32767)
    {
        cur_variant_ = Variant::None;
        cur_vparams_ = -1;
        return;
    }
    vparams_.push_back(*p);
    cur_variant_ = v;
    cur_vparams_ = (int16_t)(vparams_.size() - 1);
}

void DrawList::remap_uv(DrawIdx from, const Mat2D& m)
{
    Mat2D inv;
    if (xf_flat_)
        inv = Mat2D{};
    else if (!invert(xf_, inv))
        return;
    const Mat2D k = m * inv;
    for (size_t i = from; i < vtx_.size(); ++i)
        vtx_[i].uv = k.map(vtx_[i].pos);
}

void DrawList::begin(ClipRect r)
{
    vtx_.clear();"""),
("""    layer_xf_stack_.clear();
    shaders_.clear();
    xf_ = Mat2D{};""", """    layer_xf_stack_.clear();
    shaders_.clear();
    vparams_.clear();
    cur_variant_ = Variant::None;
    cur_vparams_ = -1;
    xf_ = Mat2D{};"""),
("""    auto fresh = [&]() {
        DrawCmd n;
        n.clip       = c;
        n.tex        = t;
        n.pass       = p;
        n.idx_offset = (uint32_t)idx_.size();
        cmds_.push_back(n);
    };""", """    auto fresh = [&]() {
        DrawCmd n;
        n.clip       = c;
        n.tex        = t;
        n.pass       = p;
        n.variant    = cur_variant_;
        n.vparams    = cur_vparams_;
        n.idx_offset = (uint32_t)idx_.size();
        cmds_.push_back(n);
    };"""),
("""        b.clip       = c;
        b.tex        = t;
        b.pass       = p;
        b.idx_offset = (uint32_t)idx_.size();
        return;
    }
    if (b.tex_pass < 0 && !b.effect.any() && same_clip(b.clip, c) &&
        b.tex == t && b.pass == p)
        return;""", """        b.clip       = c;
        b.tex        = t;
        b.pass       = p;
        b.variant    = cur_variant_;
        b.vparams    = cur_vparams_;
        b.idx_offset = (uint32_t)idx_.size();
        return;
    }
    if (b.tex_pass < 0 && !b.effect.any() && same_clip(b.clip, c) &&
        b.tex == t && b.pass == p && b.variant == cur_variant_ && b.vparams == cur_vparams_)
        return;"""),
("""    m.shaders = shaders_.size();
    m.last    = cmds_.back();""", """    m.shaders = shaders_.size();
    m.vparams = vparams_.size();
    m.last    = cmds_.back();"""),
("""    bool ok = passes_.size() == m.passes && shaders_.size() == m.shaders;""",
 """    bool ok = passes_.size() == m.passes && shaders_.size() == m.shaders &&
              vparams_.size() == m.vparams;"""),
("""            if (d.tex_pass >= 0 || d.effect.any() || d.pass != m.last.pass)""",
 """            if (d.tex_pass >= 0 || d.effect.any() || d.pass != m.last.pass ||
                d.variant != Variant::None)"""),
("""    passes_.resize(m.passes);
    shaders_.resize(m.shaders);
    return ok;""", """    passes_.resize(m.passes);
    shaders_.resize(m.shaders);
    vparams_.resize(m.vparams);
    return ok;"""),
])
print('ok')
