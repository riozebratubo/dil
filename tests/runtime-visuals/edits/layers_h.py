import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

H = 'dil/render/dil_draw.h'

# ---- what a layer and an effect are ----------------------------------------
edit(H,
'''// A run of indices sharing a clip rectangle and a texture.
struct DrawCmd
{
    ClipRect  clip;
    TextureId tex        = 0;
    uint32_t  idx_offset = 0;
    uint32_t  elem_count = 0;
};''',
'''// A run of indices sharing a clip rectangle, a texture and a pass.
struct DrawCmd
{
    ClipRect  clip;
    TextureId tex        = 0;
    uint32_t  idx_offset = 0;
    uint32_t  elem_count = 0;

    // Which pass the run belongs to: 0 is the screen, and anything else is a
    // layer being drawn into a texture of its own. See DrawPass.
    int pass = 0;

    // Rather than `tex`, sample the texture pass `tex_pass` was drawn into.
    // Which texture that is is the backend's business and does not exist while
    // the list is being built.
    int tex_pass = -1;

    // What to do to the pixels as they are drawn. Only ever set on the command
    // that draws a layer back, which is why it is one field rather than a
    // stack of state like the clip rectangle.
    EffectParams effect;
};

//-----------------------------------------------------------------------------
// Layers
//-----------------------------------------------------------------------------

// A subtree drawn into a texture of its own instead of straight onto the
// screen, which is what makes group opacity right -- two overlapping children
// of a half-transparent item stop showing through each other -- and what gives
// an effect something to read.
struct DrawPass
{
    // The framebuffer pixels the pass covers. The texture is this size, and
    // the pass is drawn with the same coordinates as the screen, shifted so
    // that `box`'s top-left is the texture's.
    ClipRect box;

    // How deeply nested it is: a pass has to be drawn before the one that
    // draws it back, and rendering the deepest first does that without a walk.
    int depth = 0;

    // An effect that needs more than one pass -- a blur is two, one across and
    // one down -- asks for this many scratch textures of the same size.
    int scratch = 0;
};''')

edit(H,
'''//-----------------------------------------------------------------------------
// Gradients
//-----------------------------------------------------------------------------''',
'''//-----------------------------------------------------------------------------
// Effects
//-----------------------------------------------------------------------------

// What a layer's pixels go through on their way to the screen. Every one of
// these is a fragment shader over the layer's texture, and the backend keeps a
// program for each.
enum class EffectKind : uint8_t
{
    None,        // straight through, which is what a plain layer wants
    Blur,        // two passes, across and down
    Shadow,      // a blurred, tinted copy behind the layer
    Colorize,    // every pixel one hue, keeping its lightness and its alpha
    Brightness,
    Contrast,
    Custom,      // a ShaderEffect: the screen wrote the fragment shader
};

struct EffectParams
{
    EffectKind kind = EffectKind::None;

    // Blur and Shadow, in framebuffer pixels. The sampling is bounded, so a
    // radius past what the backend will do is clamped rather than refused.
    float radius = 0.0f;

    // Shadow: where the shadow falls relative to what casts it, and its colour.
    float    offset_x = 0.0f, offset_y = 0.0f;
    uint32_t color = 0xFF000000u;

    // Brightness and Contrast: -1 to 1, 0 being no change. Colorize uses
    // `color` for the hue and this for how much of it to apply.
    float amount = 0.0f;

    // Custom: which of the list's compiled programs, and the numbers bound to
    // its uniforms. See DrawList::add_shader().
    int   program = -1;
    float uniforms[8] = {};
    int   uniform_count = 0;

    bool any() const { return kind != EffectKind::None; }
};

//-----------------------------------------------------------------------------
// Gradients
//-----------------------------------------------------------------------------''')

print('ok')
