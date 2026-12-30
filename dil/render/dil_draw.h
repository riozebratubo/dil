// DIL - the draw list.
//
// Everything DIL paints goes through here: filled and stroked rectangles with
// rounded corners, anti-aliased paths, textured quads for glyphs and pictures,
// and a clip-rectangle stack. What comes out is a vertex buffer, an index
// buffer and a list of commands, which dil/render/dil_gpu.h hands to the GPU.
//
// Written for DIL's primitives rather than ported from anywhere. The
// anti-aliasing is the technique immediate-mode toolkits use: a shape is
// drawn half a pixel inside its outline, with a ring of triangles fading to
// transparent half a pixel outside it.
//
// Coordinates are framebuffer pixels with the origin at the top left, which is
// what both hosts already hand DIL. Colours are packed 0xAABBGGRR, the layout
// Color holds. Everything handed in is straight; a vertex holds its colour
// premultiplied by its alpha, which is what makes a gradient to
// `transparent` and a faded layer come out right.
//
// Compiled with -fno-exceptions -fno-rtti, like the rest of the runtime.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace dil {

//-----------------------------------------------------------------------------
// Vectors
//-----------------------------------------------------------------------------

// A position or an offset in framebuffer pixels. DIL's own, so that nothing in
// the runtime names a type from anywhere else. `point`, the DIL value type,
// is Point, and
// the two are deliberately separate: one is a UI value, this is a screen
// address.
struct Vec2
{
    float x = 0.0f, y = 0.0f;

    Vec2() = default;
    constexpr Vec2(float x_, float y_) : x(x_), y(y_) {}

    bool operator==(const Vec2& o) const { return x == o.x && y == o.y; }
    bool operator!=(const Vec2& o) const { return !(*this == o); }
};

inline Vec2 operator+(Vec2 a, Vec2 b)  { return Vec2(a.x + b.x, a.y + b.y); }
inline Vec2 operator-(Vec2 a, Vec2 b)  { return Vec2(a.x - b.x, a.y - b.y); }
inline Vec2 operator*(Vec2 a, float s) { return Vec2(a.x * s, a.y * s); }

// A 2D affine transform, which is all a UI needs: rotation, scale, translation
// and any composition of them.
//
//     | a c tx |     x' = a*x + c*y + tx
//     | b d ty |     y' = b*x + d*y + ty
//
// Multiplying is "outer * inner", so the right-hand one acts on the point
// first -- the order `transform: [A, B]` reads in, where B acts before A.
struct Mat2D
{
    float a = 1.0f, b = 0.0f, c = 0.0f, d = 1.0f, tx = 0.0f, ty = 0.0f;

    bool identity() const
    {
        return a == 1.0f && b == 0.0f && c == 0.0f && d == 1.0f && tx == 0.0f && ty == 0.0f;
    }

    // No rotation and no skew, so a clip rectangle stays a rectangle.
    bool axis_aligned() const { return b == 0.0f && c == 0.0f; }

    // An upright rectangle comes out as an upright rectangle: the above, or
    // that turned by a quarter turn (Mat2D::rotation() makes those exact).
    bool keeps_rects() const { return (b == 0.0f && c == 0.0f) || (a == 0.0f && d == 0.0f); }

    Vec2 map(Vec2 p) const { return Vec2(a * p.x + c * p.y + tx, b * p.x + d * p.y + ty); }

    // How much it changes lengths, on average: the square root of the area it
    // multiplies by. What keeps an anti-aliased edge one device pixel wide.
    float length_scale() const;

    static Mat2D translate(float dx, float dy);
    static Mat2D scaling(float sx, float sy);
    static Mat2D rotation(float degrees);

    // `m` about the point `o` rather than about the origin.
    static Mat2D around(Vec2 o, const Mat2D& m);
};

// `inner` acts on the point first.
Mat2D operator*(const Mat2D& outer, const Mat2D& inner);

// False when it collapses everything to a line or a point, which nothing can
// be un-done from.
bool invert(const Mat2D& m, Mat2D& out);

// The four corner radii of a rectangle, in clockwise order.
struct Corners
{
    float tl = 0.0f, tr = 0.0f, br = 0.0f, bl = 0.0f;

    Corners() = default;
    explicit constexpr Corners(float all) : tl(all), tr(all), br(all), bl(all) {}
    constexpr Corners(float a, float b, float c, float d) : tl(a), tr(b), br(c), bl(d) {}

    bool any() const { return tl > 0.0f || tr > 0.0f || br > 0.0f || bl > 0.0f; }
};

// The radii a w x h rectangle is drawn with: none below 0 and none past half
// the shorter side, each on its own (CSS's shrinks all four).
Corners fit_corners(float w, float h, Corners r);

// `n` straight RGBA pixels from `src` premultiplied into `dst` (which may be
// `src`): what an RGBA texture holds (gpu::Format::RGBA8), so that filtering
// between a pixel and a transparent one fades it rather than greying it.
void premultiply_rgba(const uint8_t* src, size_t n, uint8_t* dst);

// A clip rectangle, and the shape a scissor takes: two corners rather than a
// corner and a size, because intersecting is what is done to it most.
struct ClipRect
{
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;

    bool empty() const { return x1 <= x0 || y1 <= y0; }
};

//-----------------------------------------------------------------------------
// What the backend draws
//-----------------------------------------------------------------------------

// A texture as the backend knows it. 0 is "none": the draw list never emits it,
// because solid geometry samples the atlas's white pixel instead, which is what
// keeps a whole screen in one draw call.
using TextureId = uint32_t;

// 32-bit: one text-heavy screen or one finely tessellated Shape goes past
// 65535 vertices, and the wider index costs a few KB of bandwidth.
using DrawIdx = uint32_t;

struct DrawVert
{
    Vec2     pos;
    Vec2     uv;
    uint32_t col;
};

#ifdef DIL_SOFT
//-----------------------------------------------------------------------------
// Items (the software renderer's build)
//-----------------------------------------------------------------------------
//
// A build with DIL_SOFT draws with dil_soft.cpp, on the CPU, and its draw list
// keeps what it was asked for rather than the triangles a GPU wants: the same
// DrawList, the same calls, and a command (DrawCmd) that is a run of one kind
// of item. Rectangles, glyphs and pictures -- nearly all of a screen -- are a
// few numbers each and are drawn a row at a time with no vertex in between;
// rounded, bordered and gradient rectangles, polygons and strokes are shapes
// the renderer works the coverage of out per pixel. Only what is written a
// vertex at a time (prim_vtx(): a path's own mesh, a layer drawn back, a
// perspective grid) is still triangles, in the same vertex and index buffers.
//
// Everything in an item is as the renderer draws it: device pixels, the
// transform in force applied, the colour premultiplied and faded by the
// opacity in force.

enum class ItemKind : uint8_t
{
    Mesh,     // indices into vertices(): triangles, as every command of a GPU build is
    Rects,    // ItemRect: upright, hard-edged, one colour
    Quads,    // ItemQuad: an upright rectangle of the command's texture
    Shapes,   // ItemShape: anti-aliased, by coverage
};

// A pixel is drawn when its centre is inside, as a GPU fills a quad.
struct ItemRect
{
    float    x0, y0, x1, y1;
    uint32_t col;
};

// uv runs from (u0, v0) at the top-left corner to (u1, v1) at the bottom-right.
struct ItemQuad
{
    float    x0, y0, x1, y1;
    float    u0, v0, u1, v1;
    uint32_t col;
};

// A linear gradient as the renderer reads it: where a pixel is along the axis
// is t = tx * x + ty * y + t0, its colour between the premultiplied stops
// `first`..`first + count` of DrawList::item_stops().
struct ItemBrush
{
    float    tx = 0.0f, ty = 0.0f, t0 = 0.0f;
    uint32_t first = 0, count = 0;
};

struct ItemShape
{
    enum Kind : uint8_t
    {
        RoundRect,   // the box x0..y1 with radii `r` (tl, tr, br, bl), and a border inside it
        Poly,        // the closed outline `first`..`first + count` of DrawList::item_points()
    };

    uint8_t  kind  = RoundRect;
    // Poly: filled where the outline winds an odd number of times round a
    // point, not wherever it winds at all (a path's fill rule).
    uint8_t  even_odd = 0;
    int16_t  brush = -1;        // an ItemBrush for the fill, or -1: `col`
    uint32_t col   = 0;         // the fill; 0 with a border leaves the inside empty

    // RoundRect's box; a Poly's bounds.
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    float r[4] = {};

    // RoundRect: a border this wide inside the box, in `border_col`.
    float    border     = 0.0f;
    uint32_t border_col = 0;

    // Poly: filled where the outline winds, whichever way round it goes.
    uint32_t first = 0, count = 0;
};
#endif

//-----------------------------------------------------------------------------
// Effects
//-----------------------------------------------------------------------------

// What a layer's pixels go through on their way to the screen. The backend
// runs Blur, Shadow and Custom, each a fragment shader over the layer's
// texture. The rest are `layer.effect`'s other kinds, which never reach a
// backend: the runtime draws them as layers drawn back through a shader
// variant (dil_effects.cpp) -- a colour matrix, a mask, an inner
// shadow -- and a backend handed one draws the layer as it is.
enum class EffectKind : uint8_t
{
    None,        // straight through, which is what a plain layer wants
    Blur,        // two passes, across and down
    Shadow,      // a blurred, tinted copy behind the layer
    Colorize,    // every pixel one hue, keeping its lightness and its alpha
    Brightness,
    Contrast,
    Custom,      // a ShaderEffect: the screen wrote the fragment shader
    Saturation,  // -1 grey .. 1 twice as saturated (`amount`)
    Desaturate,  // 0 .. 1 grey (`amount`)
    ColorOverlay,// every pixel `color`, by its alpha
    Gamma,       // raised to 1 / `amount`
    OpacityMask, // through layer.maskSource's alpha
    InnerShadow, // a shadow inside the shape: `radius`, `offset_x/y`, `color`
};

// How far a blur of `radius` reaches, as a multiple of it: its sigma is half
// the radius, and its taps go out to three sigma, past which a Gaussian has
// less than a level of 255 left. What a layer is grown by for a blur or a
// shadow, and where kBlur stops (2 sigma left the tail cut off, up to 8 levels
// short of the exact Gaussian at a small blur).
constexpr float kBlurReach = 1.5f;

struct EffectParams
{
    EffectKind kind = EffectKind::None;

    // Blur and Shadow, in framebuffer pixels. A wide one runs on a smaller
    // copy -- a half, a quarter, down to a sixteenth -- so up to
    // 384 pixels; past that it is clamped rather than refused.
    float radius = 0.0f;

    // Shadow: where the shadow falls relative to what casts it, and its colour.
    float    offset_x = 0.0f, offset_y = 0.0f;
    uint32_t color = 0xFF000000u;

    // Brightness and Contrast: -1 to 1, 0 being no change. Colorize uses
    // `color` for the hue and this for how much of it to apply.
    float amount = 0.0f;

    // Custom: which of the list's compiled programs (DrawList::add_shader()),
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
    // a grid of mesh_w x mesh_h cells instead of the one quad; `dp` is device
    // pixels per dp, which dil_Vertex is in.
    int   vertex = -1;
    int   mesh_w = 1, mesh_h = 1;
    float dp     = 1.0f;
};

// The grid a vertex stage runs over, as triangles: x, y in dp
// over a target w x h pixels, then u, v -- four floats a vertex, six vertices a
// cell.
void effect_mesh(const CustomEffect& ce, int w, int h, std::vector<float>& out);

// `m`, a column-major 4x4 that maps target pixels to clip space, made to map
// dp instead: its first two columns scaled by `dp`.
inline void scale_columns_dp(float m[16], float dp)
{
    for (int k = 0; k < 4; ++k)
    {
        m[k] *= dp;
        m[4 + k] *= dp;
    }
}

//-----------------------------------------------------------------------------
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
    BlendShader, // a layer drawn back over a copy of its backdrop, by a blend mode (G4b)
    ColorMatrix, // a layer drawn back through a colour matrix (G6)
    OpacityMask, // a layer drawn back through another's alpha (G6)
    InnerShadow, // a blurred layer drawn back as the inner shadow over another (G6)
    Pattern,     // a picture repeated across a shape: uv is pattern space (G7)
    BoxShadow,   // a rounded rectangle's shadow worked out per pixel: uv is the box's own space
    SdfText,     // distance-field glyphs: the atlas holds distance, not coverage
    LcdText,     // ClearType glyphs: an RGBA page of R, G, B coverage, drawn with dual-source blending
    Count,
};

// A variant a recording may keep (DrawRecording::vps): one whose parameters
// and uv mean the same wherever the recording is drawn again, and that reads
// no texture of its own -- a gradient's ramp row can be handed to another.
inline bool variant_replays(Variant v) { return v == Variant::BoxShadow || v == Variant::SdfText || v == Variant::LcdText; }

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

// What a component that writes clipRadius calls from its constructor
// (dil_layer_fx.cpp): registers the RoundClip variant's shaders.
void use_round_clip();

// What a component that writes a blend mode needing the backdrop calls
// (dil_layer_fx.cpp): registers the BlendShader variant's shaders.
void use_blend_shader();

// The graphics work's effects done as a layer is drawn back, registered the same
// way by what uses them (dil_layer_fx.cpp).
void use_color_matrix();
void use_opacity_mask();
void use_inner_shadow();

// A Canvas pattern's.
void use_pattern();

// A box shadow's (dil_box_shadow.cpp), registered by the first one drawn.
void use_box_shadow();

// What a component with a `renderType: Text.DilRendering` Text calls from its
// constructor (dil_text_sdf.cpp): registers the SdfText variant's shaders and
// lets the font module make distance-field glyphs.
void use_sdf_text();

// How a command's texture is sampled. Linear is what everything
// has always been; Nearest is `smooth: false` (pixel art, QR codes);
// Mipmap is trilinear, for a picture whose texture has mipmaps
// (gpu::make_mipmapped) or a layer drawn back with `layer.mipmap`.
enum class Sampler : uint8_t { Linear, Nearest, Mipmap };

// How a layer is mixed with what is under it (`layer.blendMode`).
// The first six are blend states the GPU does on its own; the rest read what
// is under the layer and so are a shader of their own (BlendShader).
enum class BlendMode : uint8_t
{
    Normal,      // premultiplied source-over
    Add,
    Multiply,
    Screen,
    Darken,
    Lighten,
    // From here on: a shader that reads the backdrop.
    Overlay,
    SoftLight,
    HardLight,
    ColorDodge,
    ColorBurn,
    Difference,
    Exclusion,
    Hue,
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
// layer, (0, 0, 0, 0) premultiplied, as black. And Lighten: a MAX blend state
// compares premultiplied colours, so a translucent part -- an anti-aliased
// edge, a layer at half opacity -- lightens by less than it should, or not at
// all (white at 25% over 50% grey stayed 0.5; the formula gives 0.625).
inline bool blend_needs_shader(BlendMode m)
{
    return m == BlendMode::Darken || m == BlendMode::Lighten ||
           (m >= BlendMode::Overlay && m <= BlendMode::Luminosity);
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
                     bool flip, VariantParams& vp);

class DrawList;

// A projective map of the plane, row-major: (x, y) goes to
// ((m0 x + m1 y + m2) / w, (m3 x + m4 y + m5) / w), w = m6 x + m7 y + m8.
// An affine map is one whose last row is 0 0 1.
struct Mat3
{
    float m[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };

    Vec2 map(Vec2 p) const
    {
        const float w = m[6] * p.x + m[7] * p.y + m[8];
        const float k = (w > 1e-6f || w < -1e-6f) ? 1.0f / w : 1e6f;
        return Vec2((m[0] * p.x + m[1] * p.y + m[2]) * k, (m[3] * p.x + m[4] * p.y + m[5]) * k);
    }
    bool affine() const { return m[6] == 0.0f && m[7] == 0.0f && m[8] == 1.0f; }

    static Mat3 of(const Mat2D& a)
    {
        Mat3 r;
        r.m[0] = a.a; r.m[1] = a.c; r.m[2] = a.tx;
        r.m[3] = a.b; r.m[4] = a.d; r.m[5] = a.ty;
        return r;
    }
};

Mat3 operator*(const Mat3& outer, const Mat3& inner);
bool invert(const Mat3& m, Mat3& out);

// How a layer is drawn back into the pass above it, past its effect, opacity
// and transform: end_layer() takes one.
struct LayerBack
{
    Sampler sampler = Sampler::Linear;   // layer.smooth false: Nearest; layer.mipmap: Mipmap

    // Not drawn back at all: a layer only a ShaderEffect samples, its item
    // hidden where it is (ShaderEffectSource.hideSource).
    bool hide = false;

    // clipRadius: drawn back through a rounded-rectangle mask
    // over `clip`, in the coordinates the layer's box is in, with these
    // corner radii.
    bool     round_clip = false;
    ClipRect clip;
    Corners  radii;

    BlendMode blend = BlendMode::Normal;

    // drawn back through a variant of its own -- an effect done
    // in that one draw: a colour matrix, a mask, an inner shadow's last step --
    // with its parameters, and the layer tagged `tex1` (tag_pass()) bound as
    // the second texture. With `map_frame`, uP2 gets where `clip` lies in the
    // box's uv -- (x0, y0) and the box's size, over the clip's -- which is how a
    // mask is stretched over the item rather than over its padded box. Not
    // with round_clip, which is a variant too.
    Variant       variant = Variant::None;
    VariantParams vp;
    const void*   tex1      = nullptr;
    bool          map_frame = false;

    // drawn back through a projective map, in the coordinates
    // the box is in, as a grid of cells `grid` writes -- in place of
    // end_layer's `own`. Both set by dil_perspective.cpp's table, so nothing
    // that draws no perspective links it.
    const Mat3* proj = nullptr;
    void (*grid)(DrawList& dl, const Mat3& m, ClipRect box, uint32_t tint) = nullptr;
    // uP1.xy given in pixels, turned into the box's uv (an inner shadow's
    // offset): the box is only final once end_layer has grown it.
    bool          uv_offset = false;

    // layer.sourceRect: the box drawn back over this rectangle -- the item's
    // frame -- rather than where it is, as a layer keeps the item's
    // size and stretches the source rectangle over it. Empty: over the box.
    ClipRect over;
};

// What a command does with the stencil: stencil-then-cover fills
// (dil_path_stencil.cpp), which are drawn into a layer of their own that has
// one (DrawPass::stencil). Everything else is None.
enum class StencilMode : uint8_t
{
    None,
    FillNonZero,   // no colour; a triangle counts 1 up facing one way, 1 down the other
    FillEvenOdd,   // no colour; a triangle flips the lowest bit
    Fringe,        // only where the count is 0: the anti-aliased edge, outside the fill
    CoverNonZero,  // only where the count is not 0, which it sets back to 0
    CoverEvenOdd,  // only where the lowest bit is set, which it clears
};

// A run of indices sharing a clip rectangle, a texture and a pass.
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

    // The shader variant and its parameters (an index into
    // DrawList::variant_params()), or Variant::None and -1.
    Variant variant = Variant::None;
    int16_t vparams = -1;

    Sampler sampler = Sampler::Linear;

    // How a layer drawn back mixes with what is under it.
    BlendMode blend = BlendMode::Normal;

    // A layer drawn back through a variant that reads a second texture:
    // the pass tagged with this key (DrawList::pass_of()).
    const void* tex1 = nullptr;

    StencilMode stencil = StencilMode::None;

#ifdef DIL_SOFT
    // What the run is of: `idx_offset` and `elem_count` are then the first
    // item and how many, in the list's array of that kind (indices for Mesh).
    ItemKind kind = ItemKind::Mesh;

    // Items drawn through a variant that reads uv (a gradient, a pattern):
    // the map from a device pixel to it (DrawList::item_uvmaps()), or -1.
    int16_t uvmap = -1;
#endif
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

    // layer.textureSize: the texture's size in pixels when it is
    // not the box's. The subtree is then drawn under a scale into `box`, which
    // is the item's box scaled to that size, and drawn back over `back_box`,
    // the item's own. 0 is the box's own size.
    int      tex_w = 0, tex_h = 0;
    ClipRect back_box;

    // layer.mipmap: the finished texture gets mipmaps before it is drawn back.
    bool mipmap = false;

    // What drew it -- the item, as begin_layer() was told -- which is how a
    // backend finds last frame's texture for it whatever number the pass has
    // this frame (match_layers()). Null for a layer nothing names: then its
    // number is all there is.
    const void* id = nullptr;

    // Its target needs a stencil, cleared to 0, for the stencil-then-cover
    // fills drawn into it (DrawCmd::stencil).
    bool stencil = false;
};

// The depths `passes` are at, each once, deepest first, the screen's 0 last:
// what a backend draws level by level. Not every number from the deepest
// down: a detached layer is 1000 deeper than what holds it, and counting down
// through the gap swept every pass a thousand times a frame, in each of a
// backend's loops and in layer_keys() (review 2026-11-15c).
inline void pass_levels(const std::vector<DrawPass>& passes, std::vector<int>& out)
{
    out.clear();
    for (const DrawPass& p : passes)
    {
        size_t at = 0;
        while (at < out.size() && out[at] > p.depth)
            ++at;
        if (at == out.size() || out[at] != p.depth)
            out.insert(out.begin() + (ptrdiff_t)at, p.depth);
    }
}

//-----------------------------------------------------------------------------
// Gradients
//-----------------------------------------------------------------------------

// One colour at one place along a gradient's axis, 0 at the start and 1 at the
// end -- GradientStop.
struct GradientStop
{
    float    at  = 0.0f;
    uint32_t col = 0;
};

// A linear gradient across a shape's own box. `angle` is degrees clockwise from
// top-to-bottom, so 0 runs down, 90 runs to the right and 180 runs up; 
// Gradient.Vertical is 0 and Gradient.Horizontal is 90.
//
// Stops are taken in the order they are given, which sort_stops() makes the
// order of their positions; two at one place, in the order written, are how a
// hard edge is drawn.
struct Gradient
{
    const GradientStop* stops = nullptr;
    int                 count = 0;
    float               angle = 0.0f;

    bool any() const { return stops && count > 0; }
};

// Stops as Gradient hands them on :
// by position, whatever order they were written in -- `0.6 blue, 0 red` runs
// red to blue. Stable, so stops at one position stay as written (some put a
// later one before an earlier one there, which turns a hard edge written red
// then blue into two fades).
inline void sort_stops(GradientStop* s, int n)
{
    for (int i = 1; i < n; ++i)
        for (int j = i; j > 0 && s[j - 1].at > s[j].at; --j)
        {
            const GradientStop t = s[j];
            s[j]     = s[j - 1];
            s[j - 1] = t;
        }
}

//-----------------------------------------------------------------------------
// Shared state
//-----------------------------------------------------------------------------

// What every draw list needs to know and none of them owns: where the atlas's
// white pixel is, and how wide an anti-aliased edge is. The font atlas fills in
// the first two when it creates its first page.
struct DrawShared
{
    TextureId white_tex = 0;
    Vec2      white_uv{ 0.0f, 0.0f };

    // The width of the fade at a shape's edge, in framebuffer pixels. 1 is one
    // screen pixel, which is right on any host drawing at native resolution.
    float fringe = 1.0f;

    // How much error a tessellated circle may have, in pixels: 0.15 gives a
    // corner of radius 8 the five segments it is given
    // (ceil(r * pi / 6)), where 0.30 gave
    // three and drew it nearly flat.
    float circle_max_error = 0.15f;

    // Run by every backend before it draws (render(), render_to_rgba()):
    // whatever was written into textures on the CPU side and not handed over
    // yet goes now. The font atlas sets it (font::flush_uploads()).
    void (*before_render)() = nullptr;

    // GL only: render() saves the host's GL state (about twenty glGet calls)
    // and puts it back afterwards, for a host that draws more of its own into
    // the same context. A host that owns its context -- every app host DIL
    // has -- turns it off; then only the framebuffer it drew into is asked.
    bool gl_keep_host_state = true;

    // Told about every texture a replayed recording draws from (replay()):
    // the atlas marks the page as used this frame, so it is not the one wiped
    // to make room while the replay's vertices still point into it.
    void (*touch_texture)(TextureId) = nullptr;

    // P14: the part of the screen this frame draws, when the host's target
    // still holds the rest (partial redraw). A backend keeps the screen's
    // pass inside it -- every scissor narrowed to it -- and clears it first
    // to `clear` (straight RGBA, 0..1). Off, the whole screen is drawn.
    bool     partial = false;
    ClipRect damage;
    float    clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    // False when the host clears the damage itself (Android: a band of
    // another colour under the status bar).
    bool     partial_clear = true;

    // Which rows a hard edge lying exactly on a row of pixel centres takes,
    // on the screen: Direct3D, Vulkan and Metal give the row to the span that
    // starts there, GL -- whose screen is drawn bottom up -- to the one that
    // ends there. Set by the backend as it starts; what a thin rectangle put
    // on whole pixels goes by to stay on its box's rows
    // (DrawList::add_rect_filled()). A layer is drawn top down on all of them.
    bool     screen_rows_up = false;
};

DrawShared& draw_shared();

// How many draw lists have been begun, all of them (every window's, a grab's):
// what a cache of texture rows tells "drawn from by a list that has not been
// rendered yet" by -- the list begun last, and the one before it, whose
// render may still be to come (a grab begun inside a frame's end).
uint64_t draw_list_begins();

// What a backend calls at the top of render() and render_to_rgba().
inline void run_before_render()
{
    if (void (*f)() = draw_shared().before_render)
        f();
}

//-----------------------------------------------------------------------------
// Recordings
//-----------------------------------------------------------------------------

// What a subtree painted, kept to be drawn again without painting it: its
// vertices relative to the subtree's top-left, its indices from 0, and its
// commands as runs. A run's clip is the subtree's own -- one an item inside it
// pushed -- relative to the same corner, or the clip in force wherever the
// recording is drawn when `own_clip` is false. See DrawList::record_begin().
struct DrawRecording
{
    struct Run
    {
        ClipRect  clip;
        bool      own_clip = false;
        TextureId tex      = 0;
        uint32_t  count    = 0;
        Sampler   sampler  = Sampler::Linear;
        BlendMode blend    = BlendMode::Normal;   // push_blend() in force
        // A variant that replays (variant_replays()), and its parameters in `vps`.
        Variant   variant  = Variant::None;
        int16_t   vp       = -1;
#ifdef DIL_SOFT
        ItemKind  kind     = ItemKind::Mesh;   // `count` is of these
#endif
    };

    std::vector<DrawVert>      vtx;
    std::vector<DrawIdx>       idx;
    std::vector<Run>           runs;
    std::vector<VariantParams> vps;
#ifdef DIL_SOFT
    // The items, as the list holds them, relative to the same corner.
    std::vector<ItemRect>     rects;
    std::vector<ItemQuad>     quads;
    std::vector<ItemShape>    shapes;
    std::vector<Vec2>         points;
    std::vector<ItemBrush>    brushes;
    std::vector<GradientStop> stops;
#endif

    size_t bytes() const
    {
        return vtx.capacity() * sizeof(DrawVert) + idx.capacity() * sizeof(DrawIdx) +
               runs.capacity() * sizeof(Run) + vps.capacity() * sizeof(VariantParams)
#ifdef DIL_SOFT
               + rects.capacity() * sizeof(ItemRect) + quads.capacity() * sizeof(ItemQuad) +
               shapes.capacity() * sizeof(ItemShape) + points.capacity() * sizeof(Vec2) +
               brushes.capacity() * sizeof(ItemBrush) + stops.capacity() * sizeof(GradientStop)
#endif
            ;
    }
};

// Where a recording began, so the list can be put back as it was.
struct RecordMark
{
    size_t  vtx = 0, idx = 0, cmds = 0, passes = 0, shaders = 0, vparams = 0, customs = 0;
#ifdef DIL_SOFT
    size_t  rects = 0, quads = 0, shapes = 0, points = 0, brushes = 0, stops = 0, uvmaps = 0;
#endif
    DrawCmd last;
    // A replay_fixed() span ended the list: what is drawn after the recording
    // still must not join its last command.
    bool    sealed = false;
};

//-----------------------------------------------------------------------------
// Texture versions
//-----------------------------------------------------------------------------

// A backend calls this whenever a texture is made or its pixels rewritten:
// what a layer's key holds of a texture is its version as well as its name,
// so a picture rewritten in place (an AnimatedImage's next frame) or a name a
// new texture was given again is not taken for the old pixels.
void     note_texture(TextureId t);
uint32_t texture_version(TextureId t);

// What the last version handed out was: a texture whose version is past a
// clock read earlier was rewritten since (a kept list's fast frame asks).
uint32_t texture_clock();

// While on, note_texture() leaves versions as they are: for a write that
// changes no pixel anything already drawn samples -- the font atlas adding a
// glyph where its page was empty. Every solid fill samples the atlas's white
// texel, so a version moved by each new glyph made the whole screen damage
// and every layer drawn again.
void quiet_texture_notes(bool on);

//-----------------------------------------------------------------------------
// The draw list
//-----------------------------------------------------------------------------

class DrawList
{
public:
    // Starts a frame: empties the buffers and pushes `clip` as the outermost
    // clip rectangle.
    void begin(ClipRect clip);

    //-- clipping ------------------------------------------------------------

    // `intersect` false replaces the current rectangle rather than narrowing
    // it, which is what an overlay drawn above everything needs.
    void push_clip(ClipRect r, bool intersect = true);
    void push_clip(Vec2 a, Vec2 b, bool intersect = true)
    {
        push_clip(ClipRect{ a.x, a.y, b.x, b.y }, intersect);
    }
    void pop_clip();
    ClipRect clip() const { return clip_stack_.empty() ? ClipRect{} : clip_stack_.back(); }

    //-- transforms and opacity ----------------------------------------------
    //
    // Both are applied as vertices are written rather than to a range
    // afterwards, so that a clip rectangle pushed under a transform is
    // transformed with it and an anti-aliased edge stays a device pixel wide.
    //
    // `m` is composed with whatever is already pushed, so an item's transform
    // multiplies its parent's exactly as the tree nests. A clip rectangle under
    // a rotation becomes the bounding box of the rotated rectangle: a scissor
    // cannot be turned, and `layer.enabled` is the exact answer.

    void push_transform(const Mat2D& m);
    void pop_transform();
    const Mat2D& transform() const { return xf_; }

    // Multiplied into what is already pushed, as opacity is inherited.
    // Applied to each vertex's alpha, so overlapping children inside one item
    // show through each other -- as without `layer.enabled`, exactly.
    void  push_opacity(float a);
    void  pop_opacity();
    float opacity() const { return alpha_; }

    //-- textures ------------------------------------------------------------

    void push_texture(TextureId t);
    void pop_texture();

    // How what is drawn next samples its texture; set it back to
    // Linear afterwards.
    void    set_sampler(Sampler s) { cur_sampler_ = s; }
    Sampler sampler() const        { return cur_sampler_; }

    //-- the stencil (stencil-then-cover fills) --------------------------------
    //
    // What is drawn next does this with the stencil; set it back to None
    // afterwards. Only inside a layer whose pass asked for one.
    void        set_stencil(StencilMode m) { cur_stencil_ = m; }
    StencilMode stencil() const            { return cur_stencil_; }
    void        need_stencil(int pass)
    {
        if (pass > 0 && pass < (int)passes_.size())
            passes_[(size_t)pass].stencil = true;
    }

    //-- shader variants -------------------------------------------
    //
    // Everything drawn while a variant is set is drawn with it. set_variant()
    // with Variant::None goes back to the main shader. A recording refuses
    // anything drawn with a variant, as it does a layer, but one that
    // variant_replays().

    void set_variant(Variant v, const VariantParams* p = nullptr);
    Variant variant() const { return cur_variant_; }
    const std::vector<VariantParams>& variant_params() const { return vparams_; }

    // Sets `uv` of every vertex written since `from` (a vtx_index()) to
    // `m` applied to where the vertex is in the coordinates being drawn in --
    // undoing the transform in force -- so a variant can read positions in an
    // item's own space whatever the item is turned or scaled by.
    void remap_uv(DrawIdx from, const Mat2D& m);

    //-- primitives ----------------------------------------------------------

    // Which edge of a thin plain rectangle is the one it lines up with
    // something by, along each of its own axes: -1 its low edge (left, top),
    // 1 its high one, 0 neither. See add_rect_filled().
    struct Flush
    {
        int8_t x, y;
        // Written out: clang wants no member initialisers in a type a default
        // argument of its enclosing class makes.
        Flush() : x(0), y(0) {}
    };

    // A plain rectangle (no rounding, upright or turned by quarter turns) has
    // hard edges, and one under four and a half pixels across is drawn a
    // whole number of pixels across, at least one: a line of 1 dp is 1.25
    // pixels at 125%, 1.5 at 150% and 2.625 on most phones, and where its
    // edges fell between pixel centres decided whether it lit one row or two
    // (two or three) -- separators, underlines and the text cursor came out
    // twice as heavy in one place as in the next, and one of half a pixel
    // not at all (review 2026-11-15d). The rows are the ones its `flush` edge
    // starts or ends on, so a line along the bottom of a box still ends on
    // the box's last row; with none, those nearest its middle.
    void add_rect_filled(Vec2 a, Vec2 b, uint32_t col, Corners r, Flush flush = Flush());
    void add_rect_filled(Vec2 a, Vec2 b, uint32_t col, float rounding = 0.0f)
    {
        add_rect_filled(a, b, col, Corners(rounding));
    }

    // The same rectangle under a linear gradient. Exact rather than
    // approximate: the shape is cut into a band per pair of stops, and a
    // colour that varies linearly across a triangle is what barycentric
    // interpolation reproduces exactly.
    void add_rect_gradient(Vec2 a, Vec2 b, const Gradient& g, Corners r) { add_rect_gradient(a, b, g, r, a, b); }

    // ...with the gradient run over the box `ga`..`gb` rather than the shape's
    // own: a Rectangle's fill stopped inside its border keeps the ramp run
    // over the whole item.
    void add_rect_gradient(Vec2 a, Vec2 b, const Gradient& g, Corners r, Vec2 ga, Vec2 gb);

    // A rectangle and its border inside it, `border` wide, as one mesh -- 
    // Rectangle: the border's
    // outer edge on (a, b) with the radii `r`, its inner edge on the box
    // `border` in with each radius less `border` (none when that is under 0),
    // and `fill` inside that. Nothing is drawn twice, so a translucent border
    // or one under an opacity shows what is behind it rather than the fill,
    // and a border wider than its radius keeps the round outer corner. A clear
    // `fill` leaves the inside empty, its edge anti-aliased. False, having
    // drawn nothing, for a border under one fringe wide, which this cannot
    // draw: the caller strokes that.
    bool add_rect_bordered(Vec2 a, Vec2 b, Corners r, float border, uint32_t fill, uint32_t col);

    void add_rect(Vec2 a, Vec2 b, uint32_t col, Corners r, float thickness);
    void add_rect(Vec2 a, Vec2 b, uint32_t col, float rounding = 0.0f, float thickness = 1.0f)
    {
        add_rect(a, b, col, Corners(rounding), thickness);
    }

    void add_line(Vec2 a, Vec2 b, uint32_t col, float thickness = 1.0f);
    void add_circle_filled(Vec2 centre, float radius, uint32_t col, int segments = 0);
    void add_triangle_filled(Vec2 a, Vec2 b, Vec2 c, uint32_t col);
    void add_convex_poly_filled(const Vec2* pts, int count, uint32_t col);

    // Each vertex coloured by where it falls along `g`'s axis, which is given
    // in the same coordinates as the points.
    void add_convex_poly_gradient(const Vec2* pts, int count, const Gradient& g,
                                  Vec2 from, Vec2 to);
    void add_polyline(const Vec2* pts, int count, uint32_t col, bool closed, float thickness);

    // An axis-aligned picture. `uv0`/`uv1` name the part of it to show.
    void add_image(TextureId tex, Vec2 a, Vec2 b,
                   Vec2 uv0 = Vec2(0.0f, 0.0f), Vec2 uv1 = Vec2(1.0f, 1.0f),
                   uint32_t tint = 0xFFFFFFFFu);

    // Four corners in order, for a picture under a transform.
    void add_image_quad(TextureId tex, const Vec2 p[4], const Vec2 uv[4],
                        uint32_t tint = 0xFFFFFFFFu);

    //-- paths ---------------------------------------------------------------
    //
    // Built up in `path_`, then consumed by one of the two finishers, which
    // clear it. Shape is written on these.

    void path_clear() { path_.clear(); }
    void path_line_to(Vec2 p);
    void path_arc_to(Vec2 centre, float radius, float a_min, float a_max, int segments = 0);
    void path_rect(Vec2 a, Vec2 b, Corners r);
    void path_bezier_quadratic_to(Vec2 c, Vec2 p, int segments = 0);
    void path_bezier_cubic_to(Vec2 c0, Vec2 c1, Vec2 p, int segments = 0);

    void path_fill_convex(uint32_t col);
    void path_stroke(uint32_t col, bool closed, float thickness = 1.0f);

#ifdef DIL_SOFT
    // Closed outlines filled together, by a fill rule: `rings` of them, one
    // after another in `pts`, ring i `sizes[i]` points. What dil_path.cpp's
    // fills and strokes are in this build -- the outline itself, whose
    // coverage the renderer works out, where a GPU build cuts it into
    // triangles. Any outline: holes, crossings, pieces that overlap.
    void add_path_fill(const Vec2* pts, const int* sizes, int rings, uint32_t col, bool even_odd);
#endif

    //-- writing vertices directly -------------------------------------------
    //
    // For text, which knows exactly how much room it needs and fills it in one
    // pass, and for anything else that would otherwise build a temporary.

    void prim_reserve(size_t idx_count, size_t vtx_count);
    void prim_rect_uv(Vec2 a, Vec2 b, Vec2 uv_a, Vec2 uv_b, uint32_t col);
    void prim_quad_uv(const Vec2 p[4], const Vec2 uv[4], uint32_t col);

    // Where the next vertex will land, for indices written by hand.
    DrawIdx vtx_index() const { return (DrawIdx)vtx_.size(); }

    // `col` straight, as everything else here takes it: premultiplied (and
    // faded by the opacity in force) on its way into the vertex.
    void prim_vtx(Vec2 pos, Vec2 uv, uint32_t col);
    // `col` premultiplied already: only the opacity in force is applied.
    void prim_vtx_pm(Vec2 pos, Vec2 uv, uint32_t col);
#ifdef DIL_SOFT
    void prim_idx(DrawIdx i)
    {
        if (mesh_pending_)
            mesh_open();
        idx_.push_back(i);
    }
#else
    void prim_idx(DrawIdx i) { idx_.push_back(i); }
#endif

    // A primitive written from outside this class -- dil_path.cpp is the only
    // one -- has to be bracketed by these, so that what it writes lands in a
    // command carrying the clip rect and texture in force. Every primitive
    // above does the same thing inside itself.
    void prim_begin() { open_cmd(); }
    void prim_end()   { close_cmd(); }

    // One device pixel, in the coordinates being drawn in: how wide a fringe
    // has to be to come out a pixel wide however the transform scales it.
    float fringe_px() const { return aa_size(); }

    //-- layers --------------------------------------------------------------
    //
    // Everything drawn between the two goes into a texture of its own instead
    // of onto the screen, and `end_layer` draws that texture back where it
    // belongs with the opacity and the effect in force.
    //
    // Inside a layer nothing is transformed: `box` is the subtree's rectangle
    // in its own untransformed coordinates -- the item's frame, grown by
    // whatever an effect reaches past it -- and the subtree is drawn there as
    // if no transform were in force. The transforms are applied to the texture
    // instead, when it is drawn back: the ones in force when the layer began,
    // and then `own`, the item's own. So a turned item with a layer turns as a
    // picture, its children's clipping is exact however it is turned, and its
    // effects are done before it is turned rather than after.
    //
    // Anything drawn outside `box` is lost, so a blur or a shadow has to say
    // how far it spreads before the subtree is drawn.

    // `tex_w`/`tex_h` (layer.textureSize) give the texture a size of its own,
    // and `mipmap` (layer.mipmap) asks for mipmaps on it.
    // `detached` (a layer a ShaderEffect samples) puts it deeper
    // than every other layer, so it is drawn before anything that reads it.
    // `name` is what it holds (DrawPass::id): the item, usually.
    int  begin_layer(ClipRect box, int tex_w = 0, int tex_h = 0, bool mipmap = false,
                     bool detached = false, const void* name = nullptr);
    void end_layer(int pass, const EffectParams& fx, float alpha = 1.0f,
                   const Mat2D* own = nullptr, const LayerBack* back = nullptr);

    // Whether no transform is in force: only then are the coordinates being
    // drawn in the framebuffer's, which is what clamping a layer to the
    // display needs to know.
    bool transform_flat() const { return xf_flat_; }

    // Nothing but a translation in force: what a recording can be drawn under,
    // since it only ever moves.
    bool transform_translation_only() const
    {
        return xf_.a == 1.0f && xf_.b == 0.0f && xf_.c == 0.0f && xf_.d == 1.0f;
    }

    //-- recording ---------------------------------------------
    //
    // What is painted between record_begin() and record_end() is taken out of
    // the list into `out`, relative to `origin` -- the subtree's top-left in
    // the coordinates being drawn in -- and the list is put back as it was;
    // replay() then draws it, now or in a later frame, wherever the subtree
    // has moved to. While recording, the clip in force is lifted, so that the
    // recording holds everything and only the subtree's own clips; replay()
    // puts the clip in force at the time back on top. False, with nothing
    // kept, when what was painted cannot be replayed: a layer or a shader.
    RecordMark record_begin();
    bool       record_end(const RecordMark& m, Vec2 origin, DrawRecording& out);
    // Or nothing kept, at no copy: what was painted stays in the list where it
    // is, under the clip in force put back -- as painting it would have drawn
    // it. For a recording not worth making after all.
    void       record_drop(const RecordMark& m);
    void       replay(const DrawRecording& r, Vec2 origin);

    // A recording drawn so that it can be moved in place afterwards (fast
    // frames: a page sliding, dil.h): every run gets a command of its own,
    // even one its clip leaves empty, and nothing drawn after it joins its
    // last one. move_replayed() then rewrites its vertices and its commands'
    // clips for another origin, with the same clip in force around it.
    struct ReplaySpan
    {
        size_t   v0 = 0, c0 = 0, ncmd = 0;
        ClipRect around;
    };
    ReplaySpan replay_fixed(const DrawRecording& r, Vec2 origin);
    void       move_replayed(const DrawRecording& r, const ReplaySpan& s, Vec2 origin);

    // A blend mode for what is drawn from here to pop_blend(): a
    // fixed-function one only -- a Canvas's clearRect and putImageData draw
    // with Copy, its globalCompositeOperation with the Porter-Duff modes.
    // Nested pushes replace, and pop back to, the one before.
    void push_blend(BlendMode m);
    void pop_blend();

    // A fragment shader for a ShaderEffect, kept for the frame. Returns the
    // index to put in EffectParams::program, or -1 if there is no room.
    int         add_shader(const char* fragment_source);
    const char* shader(int i) const;
    int         shader_count() const { return (int)shaders_.size(); }

    // A ShaderEffect's numbers and textures, for EffectParams::custom; -1 if
    // there is no room.
    int add_custom(const CustomEffect& c);
    const std::vector<CustomEffect>& customs() const { return customs_; }

    // A layer a ShaderEffect samples, by the key it is named with -- the item
    // it holds; -1 when nothing tagged one this frame.
    void tag_pass(const void* key, int pass);
    int  pass_of(const void* key) const;

    //-- what came out -------------------------------------------------------

    const std::vector<DrawVert>& vertices() const { return vtx_; }
    const std::vector<DrawIdx>&  indices()  const { return idx_; }
    const std::vector<DrawCmd>&  commands() const { return cmds_; }
    const std::vector<DrawPass>& passes()   const { return passes_; }

    size_t vertex_count() const { return vtx_.size(); }

#ifdef DIL_SOFT
    // The items the commands are runs of (DrawCmd::kind), and what shapes
    // point into.
    const std::vector<ItemRect>&     item_rects()   const { return rects_; }
    const std::vector<ItemQuad>&     item_quads()   const { return quads_; }
    const std::vector<ItemShape>&    item_shapes()  const { return shapes_; }
    const std::vector<Vec2>&         item_points()  const { return points_; }
    const std::vector<ItemBrush>&    item_brushes() const { return brushes_; }
    const std::vector<GradientStop>& item_stops()   const { return stops_; }
    const std::vector<Mat2D>&        item_uvmaps()  const { return uvmaps_; }
#endif

    // Fast frames (dil_fast.h): last frame's list drawn again with the
    // vertices of what an animation turned, scaled or faded rewritten in place.
    // begin() moves the serial, so a fast frame knows the list is still the
    // one it registered its items in.
    DrawVert* vertex_data() { return vtx_.data(); }
    uint64_t  serial() const { return serial_; }

private:
    // Makes sure the open command matches the current clip rect and texture,
    // starting a new one if it does not; close_cmd() then counts what the
    // primitive between them wrote. Every primitive is bracketed by the pair.
    void open_cmd();
    void close_cmd();

    // end_layer()'s second half: the quad (or a projection's grid) drawing
    // pass `pass` back over `b`, in the pass now on top.
    void draw_back(int pass, const EffectParams& fx, float alpha, const Mat2D* own, const LayerBack* back,
                   ClipRect b);

    int circle_segments(float radius) const;

    // One device pixel, in the coordinates being drawn in: the fringe has to
    // survive a scale without getting thicker.
    float aa_size() const;

    void refresh_transform();

    std::vector<DrawVert> vtx_;
    std::vector<DrawIdx>  idx_;
    // The primitive being written (open_cmd() to close_cmd()): where it began,
    // and 0 while every vertex of it is a number.
    size_t                open_vtx_ = 0, open_idx_ = 0;
    float                 bad_      = 0.0f;
    bool                  open_     = false;
    std::vector<DrawCmd>  cmds_;
    uint64_t              serial_ = 0;
    bool                  sealed_ = false;   // replay_fixed(): the next primitive starts a command

    std::vector<ClipRect>  clip_stack_;
    std::vector<TextureId> tex_stack_;
    std::vector<Vec2>      path_;

    // The pass being drawn into, and the ones above it. Pass 0 is the screen
    // and is always at the bottom of the stack.
    std::vector<DrawPass>    passes_;
    std::vector<int>         pass_stack_;
    std::vector<Mat2D>       layer_xf_stack_;   // the transform each open layer set aside
    std::vector<std::string> shaders_;

    std::vector<VariantParams> vparams_;
    std::vector<CustomEffect>  customs_;
    BlendMode                  cur_blend_ = BlendMode::Normal;
    std::vector<BlendMode>     blend_stack_;
    std::vector<std::pair<const void*, int>> tags_;
    Variant                    cur_variant_ = Variant::None;
    int16_t                    cur_vparams_ = -1;
    Sampler                    cur_sampler_ = Sampler::Linear;
    StencilMode                cur_stencil_ = StencilMode::None;

    // The composed transform and opacity, and the stacks they are pushed on.
    // `xf_flat_` and `alpha_flat_` are the "nothing to do" fast paths, which is
    // what almost every vertex takes.
    Mat2D              xf_{};
    bool               xf_flat_    = true;
    float              xf_scale_   = 1.0f;
    float              alpha_      = 1.0f;
    bool               alpha_flat_ = true;
    std::vector<Mat2D> xf_stack_;
    std::vector<float> alpha_stack_;

    // Scratch for the per-edge normals an anti-aliased outline needs, kept so
    // that painting a frame allocates nothing after the first one.
    std::vector<Vec2> normals_;

    // add_rect_gradient()'s outline, its two offset copies and its bands.
    std::vector<Vec2> grad_poly_, grad_inner_, grad_outer_, grad_band_, grad_scratch_;

    // The corners still to be cut off a convex polygon being triangulated
    // (convex_indices() in dil_draw.cpp).
    std::vector<DrawIdx> ring_;

#ifdef DIL_SOFT
    // Items (see ItemKind). open_cmd() opens a run of `open_kind_`; for a
    // mesh it only notes that one is wanted (`mesh_pending_`) and the first
    // vertex or index written makes it (mesh_open()) -- text and pictures
    // bracket every quad as a primitive of vertices and then write none, and
    // a command made for each would end the run of quads before it.
    void   mesh_open();
    void   open_run(ItemKind k);
    size_t run_size(ItemKind k) const;
    // The corners of an upright box through the transform in force, when that
    // keeps it upright; false when it does not.
    bool   device_box(Vec2 a, Vec2 b, float& x0, float& y0, float& x1, float& y1) const;
    // A brush for `g` along from..to, in the coordinates being drawn in; -1
    // when there is no room.
    int    add_brush(const Gradient& g, Vec2 from, Vec2 to);
    // The outline `pts` as a Poly shape, in `col` (premultiplied) or `brush`.
    void   add_poly_shape(const Vec2* pts, int n, uint32_t col, int brush, bool even_odd = false);

    std::vector<ItemRect>     rects_;
    std::vector<ItemQuad>     quads_;
    std::vector<ItemShape>    shapes_;
    std::vector<Vec2>         points_;
    std::vector<ItemBrush>    brushes_;
    std::vector<GradientStop> stops_;
    std::vector<Mat2D>        uvmaps_;
    ItemKind                  open_kind_    = ItemKind::Mesh;
    bool                      mesh_pending_ = false;
#endif
};

//-----------------------------------------------------------------------------
// Layers kept between frames (every backend)
//-----------------------------------------------------------------------------

//-----------------------------------------------------------------------------
// Partial redraw (P14)
//-----------------------------------------------------------------------------

// What changed on the screen from one frame to the next, from the draw lists
// themselves: each triangle the screen's pass draws is hashed -- its vertices,
// its clip, texture (and the texture's version), sampler, blend, shader
// variant, and for a layer drawn back the layer's key -- into the 32-pixel
// tiles its box covers, in drawing order. A tile whose hash moved changed.
// One tracker per window: it compares with the last frame it was shown.
class DamageTracker
{
public:
    // This frame's damage: the box of the tiles that changed, empty when none
    // did. `full` when there is nothing to compare with (the first frame, a
    // new size, another clear colour): everything is new.
    ClipRect frame(const DrawList& dl, int fb_w, int fb_h, uint32_t clear, bool& full);

    // A frame whose damage is already known -- a fast frame's (dil.h, "Fast
    // frames"), which rewrote only some vertices of the last list -- instead
    // of hashing the whole list again: half a millisecond a frame, every frame
    // a spinner turned. The tiles `changed` covers are forgotten, so the next
    // frame() finds them changed whatever they hash to then. `full` when
    // there is nothing to go on (no frame() yet).
    ClipRect known(ClipRect changed, bool& full);

    // What a target last drawn `age` frames ago is missing (EGL's buffer age,
    // a swap chain's rotation): the damage of the last `age` frames together.
    // `full` for an age of 0 (its pixels are unknown) or one past what is kept.
    ClipRect for_age(int age, bool& full) const;

    // The frame just worked out was not drawn or shown (nothing changed):
    // it is no frame of any buffer's age, so it leaves the history.
    void not_shown()
    {
        for (int i = 0; i + 1 < kHist; ++i)
        {
            hist_[i]      = hist_[i + 1];
            hist_full_[i] = hist_full_[i + 1];
        }
        if (hist_n_ > 0)
            --hist_n_;
    }

    // Forget the last frame: the next is full.
    void reset()
    {
        have_      = false;
        hist_n_    = 0;
        skip_left_ = 0;
        stale_     = false;
    }

private:
    static constexpr int kTile = 32;
    static constexpr int kHist = 4;

    int                   tw_ = 0, th_ = 0, w_ = 0, h_ = 0;
    uint32_t              clear_ = 0;
    bool                  have_  = false;
    std::vector<uint64_t> prev_, cur_;
    ClipRect              hist_[kHist];
    bool                  hist_full_[kHist] = {};
    int                   hist_n_ = 0;
    // Most of the screen changing (a list scrolled, a page sliding in): the
    // next kSkip frames are taken as all changed without hashing their
    // triangles -- a millisecond or two a frame, to find what is nearly
    // everything -- and the frame after is hashed again, to see whether it
    // has calmed. `stale_`: prev_ is from before frames not hashed, so a
    // comparison with it may miss a tile that changed and changed back; that
    // frame too is taken as all changed.
    static constexpr int   kSkip       = 3;
    static constexpr float kBusyShare  = 0.6f;
    int                    skip_left_  = 0;
    bool                   stale_      = false;
};

// What the screen's pass paints at `p`, in framebuffer pixels, over `under`
// (opaque, 0xAABBGGRR as everything here): a colour to choose something the
// system draws over the frame by -- the status bar's icons over an
// edge-to-edge header. Read from the solid fills alone (rectangles, shapes,
// gradients: what is drawn with the atlas's white texel), in drawing order,
// and from layers drawn straight back with no effect but opacity. Pictures,
// glyphs and anything drawn through a variant or an effect are passed over:
// what they hold at that pixel is not in the list.
uint32_t solid_color_at(const DrawList& dl, Vec2 p, uint32_t under);

// What a backend keeps of a layer: which pass of a frame it was, by the
// identity of what drew it, the key its pixels were drawn from, and the
// target holding them.
struct CachedLayerSlot
{
    const void* id     = nullptr;
    uint64_t    key    = 0;
    int         target = -1;
};

// Every layer's key, deepest first (a layer's key holds those drawn into it):
// its size and sub-pixel phase, every vertex drawn into it relative to its
// corner, the textures (and their versions) and the effect it goes through.
// The same key two frames running is the same pixels. `of_pass` lists each
// pass's commands, `back_by` the command drawing each pass back (-1: none).
void layer_keys(const DrawList& dl, const std::vector<std::vector<int>>& of_pass,
                const std::vector<int>& back_by, std::vector<uint64_t>& key);

// One frame's layers, worked out once for whoever asks: which commands each
// pass holds (`of_pass`), which command draws each pass back (`back_by`, -1:
// none) and every layer's key. The damage tracker needs them to say what
// changed and a backend to say which layers it can keep, and each used to
// work them out for itself -- every vertex of every layer hashed twice a
// frame, into vectors made anew each time.
//
// `made`, `hit` and `levels` are a backend's own for the frame it draws
// (match_layers(), pass_levels()): here so a frame allocates nothing.
struct LayerPlan
{
    std::vector<std::vector<int>> of_pass;
    std::vector<int>              back_by;
    std::vector<uint64_t>         key;
    std::vector<int>              made;
    std::vector<char>             hit;
    std::vector<int>              levels;
};

// The plan of `dl`, for a backend about to draw it: what DamageTracker::frame()
// worked out a moment ago when that was this list and no texture was written
// since, worked out now otherwise. `made` is -1 and `hit` 0 for every pass,
// `levels` filled. One at a time, on the frame thread: the next call makes it
// another list's.
LayerPlan& layer_plan(const DrawList& dl);

// What names pass `pi` from frame to frame.
inline const void* layer_identity(const DrawList& dl, size_t pi)
{
    const void* id = dl.passes()[pi].id;
    // Odd, so never the address of anything that names a pass itself.
    return id ? id : (const void*)(uintptr_t)(pi * 2 + 1);
}

// Last frame's texture for each layer whose key has not changed (`hit`,
// `made`); what is held for anything else goes back to the pool
// (`targets[i].held = false`). `cache` comes back indexed by this frame's
// passes, ids filled in, key and target set for the hits -- the backend sets
// them for what it draws.
template <class Targets>
void match_layers(const DrawList& dl, const std::vector<uint64_t>& key, std::vector<CachedLayerSlot>& cache,
                  Targets& targets, std::vector<char>& hit, std::vector<int>& made)
{
    const size_t n = dl.passes().size();
    // (The frame thread's, kept between frames: a frame allocates nothing.)
    static std::vector<CachedLayerSlot> next;
    static std::vector<char>            taken;
    next.assign(n, CachedLayerSlot{});
    taken.assign(cache.size(), 0);
    for (size_t pi = 1; pi < n; ++pi)
    {
        const void* id = layer_identity(dl, pi);
        next[pi].id    = id;
        int at = -1;
        if (pi < cache.size() && cache[pi].id == id && !taken[pi])
            at = (int)pi;
        else
            for (size_t j = 0; j < cache.size(); ++j)
                if (cache[j].id == id && !taken[j])
                {
                    at = (int)j;
                    break;
                }
        if (at < 0)
            continue;
        taken[(size_t)at] = 1;
        const CachedLayerSlot& o = cache[(size_t)at];
        if (o.target >= 0 && o.key == key[pi])
        {
            hit[pi]        = 1;
            made[pi]       = o.target;
            next[pi].key    = o.key;
            next[pi].target = o.target;
        }
        else if (o.target >= 0)
            targets[(size_t)o.target].held = false;   // of no use now: scratch for this frame
    }
    // Layers that are gone: what they held goes back to the pool.
    for (size_t j = 0; j < cache.size(); ++j)
        if (!taken[j] && cache[j].target >= 0)
            targets[(size_t)cache[j].target].held = false;
    cache.swap(next);
}

} // namespace dil
