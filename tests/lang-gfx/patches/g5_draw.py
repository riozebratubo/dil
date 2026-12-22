"""The graphics work (C4/C5) in the draw list: a ShaderEffect's numbers and extra
textures move from EffectParams (copied into every DrawCmd) to a side table,
CustomEffect; items sampled by a ShaderEffect are drawn into "detached" layers,
deeper than everything, and found by a key at render time."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_draw.h', [
("""    // Custom: which of the list's compiled programs, and the numbers bound to
    // its uniforms. See DrawList::add_shader().
    int   program = -1;
    float uniforms[8] = {};
    int   uniform_count = 0;

    bool any() const { return kind != EffectKind::None; }
};""", """    // Custom: which of the list's compiled programs (DrawList::add_shader()),
    // and its numbers and textures (DrawList::customs()).
    int     program = -1;
    int16_t custom  = -1;

    bool any() const { return kind != EffectKind::None; }
};

// What a ShaderEffect reads past its layer: sixteen floats --
// u0..u7, or its own uniforms laid out by dilc -- and up to three more
// textures: an Image's picture, or an item drawn into a layer of its own, found
// by the key that layer was tagged with (DrawList::tag_pass()).
struct CustomEffect
{
    float       u[16] = {};
    TextureId   tex[3] = {};
    const void* key[3] = {};

    // C6: a vertex stage (an index into the shaders, like `program`) run over
    // a grid of mesh_w x mesh_h cells instead of the one quad.
    int vertex = -1;
    int mesh_w = 1, mesh_h = 1;
};"""),
("""    int  begin_layer(ClipRect box, int tex_w = 0, int tex_h = 0, bool mipmap = false);""",
 """    // `detached` (a layer a ShaderEffect samples) puts it deeper
    // than every other layer, so it is drawn before anything that reads it.
    int  begin_layer(ClipRect box, int tex_w = 0, int tex_h = 0, bool mipmap = false,
                     bool detached = false);"""),
("""    int         add_shader(const char* fragment_source);
    const char* shader(int i) const;
    int         shader_count() const { return (int)shaders_.size(); }""",
 """    int         add_shader(const char* fragment_source);
    const char* shader(int i) const;
    int         shader_count() const { return (int)shaders_.size(); }

    // A ShaderEffect's numbers and textures, for EffectParams::custom; -1 if
    // there is no room.
    int add_custom(const CustomEffect& c);
    const std::vector<CustomEffect>& customs() const { return customs_; }

    // A layer a ShaderEffect samples, by the key it is named with -- the item
    // it holds; -1 when nothing tagged one this frame.
    void tag_pass(const void* key, int pass);
    int  pass_of(const void* key) const;"""),
("""    std::vector<VariantParams> vparams_;""", """    std::vector<VariantParams> vparams_;
    std::vector<CustomEffect>  customs_;
    std::vector<std::pair<const void*, int>> tags_;"""),
("""    // clipRadius: drawn back through a rounded-rectangle mask""",
 """    // Not drawn back at all: a layer only a ShaderEffect samples, its item
    // hidden where it is (ShaderEffectSource.hideSource).
    bool hide = false;

    // clipRadius: drawn back through a rounded-rectangle mask"""),
("""struct RecordMark
{
    size_t  vtx = 0, idx = 0, cmds = 0, passes = 0, shaders = 0, vparams = 0;""",
 """struct RecordMark
{
    size_t  vtx = 0, idx = 0, cmds = 0, passes = 0, shaders = 0, vparams = 0, customs = 0;"""),
])

patch('dil/render/dil_draw.cpp', [
("""    vparams_.clear();
    cur_variant_ = Variant::None;
    cur_vparams_ = -1;
    cur_sampler_ = Sampler::Linear;""", """    vparams_.clear();
    customs_.clear();
    tags_.clear();
    cur_variant_ = Variant::None;
    cur_vparams_ = -1;
    cur_sampler_ = Sampler::Linear;"""),
("""int DrawList::begin_layer(ClipRect box, int tex_w, int tex_h, bool mipmap)
{""", """int DrawList::add_custom(const CustomEffect& c)
{
    if (customs_.size() >= 32767)
        return -1;
    customs_.push_back(c);
    return (int)customs_.size() - 1;
}

void DrawList::tag_pass(const void* key, int pass)
{
    if (key)
        tags_.push_back({ key, pass });
}

int DrawList::pass_of(const void* key) const
{
    for (const auto& t : tags_)
        if (t.first == key)
            return t.second;
    return -1;
}

int DrawList::begin_layer(ClipRect box, int tex_w, int tex_h, bool mipmap, bool detached)
{"""),
("""    DrawPass p;
    p.box    = box;
    p.depth  = (int)pass_stack_.size();""", """    DrawPass p;
    p.box    = box;
    // One deeper than what holds it -- or, detached, deeper than any layer
    // that is not, so it is drawn first (passes are drawn deepest first).
    p.depth  = (pass_stack_.empty() ? 0 : passes_[(size_t)pass_stack_.back()].depth) + 1 +
               (detached ? 1000 : 0);"""),
("""    const DrawIdx base = vtx_index();
    prim_reserve(6, 4);
    prim_vtx(Vec2(b.x0, b.y0), Vec2(0.0f, 0.0f), tint);
    prim_vtx(Vec2(b.x1, b.y0), Vec2(1.0f, 0.0f), tint);
    prim_vtx(Vec2(b.x1, b.y1), Vec2(1.0f, 1.0f), tint);
    prim_vtx(Vec2(b.x0, b.y1), Vec2(0.0f, 1.0f), tint);
    idx_.push_back(base);     idx_.push_back(base + 1); idx_.push_back(base + 2);
    idx_.push_back(base + 2); idx_.push_back(base + 3); idx_.push_back(base);
    close_cmd();""", """    // hideSource: the layer is made for a ShaderEffect and not drawn here.
    if (!back || !back->hide)
    {
        const DrawIdx base = vtx_index();
        prim_reserve(6, 4);
        prim_vtx(Vec2(b.x0, b.y0), Vec2(0.0f, 0.0f), tint);
        prim_vtx(Vec2(b.x1, b.y0), Vec2(1.0f, 0.0f), tint);
        prim_vtx(Vec2(b.x1, b.y1), Vec2(1.0f, 1.0f), tint);
        prim_vtx(Vec2(b.x0, b.y1), Vec2(0.0f, 1.0f), tint);
        idx_.push_back(base);     idx_.push_back(base + 1); idx_.push_back(base + 2);
        idx_.push_back(base + 2); idx_.push_back(base + 3); idx_.push_back(base);
    }
    close_cmd();"""),
("""    m.vparams = vparams_.size();
    m.last    = cmds_.back();""", """    m.vparams = vparams_.size();
    m.customs = customs_.size();
    m.last    = cmds_.back();"""),
("""    bool ok = passes_.size() == m.passes && shaders_.size() == m.shaders &&
              vparams_.size() == m.vparams;""", """    bool ok = passes_.size() == m.passes && shaders_.size() == m.shaders &&
              vparams_.size() == m.vparams && customs_.size() == m.customs;"""),
("""    vparams_.resize(m.vparams);
    return ok;""", """    vparams_.resize(m.vparams);
    customs_.resize(m.customs);
    return ok;"""),
])
print('ok')
