// DIL - Declarative Interface Library : device runtime.
//
// Everything a generated .dil.cpp needs at run time: the value types, the
// constraint-solving box model, the primitives, the per-frame context that
// binds it all to DIL's draw list, and the base every component derives from.
//
// Compiled with -fno-exceptions -fno-rtti, so: nothing here throws and nothing
// uses dynamic_cast or typeid. std::string / std::vector are fine; see
// dil/README.md for what that costs.
#pragma once

#include <float.h>
#include <math.h>
#include <stdint.h>

#include <cmath>

#include <limits>
#include <memory>
#include <atomic>
#include <string>
#include <type_traits>
#include <utility>
#include <map>
#include <unordered_map>
#include <vector>

#include "dil/dil_version.h"
#include "dil/render/dil_draw.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_rich.h"
#include "dil/runtime/dil_signal.h"
#include "dil/runtime/dil_toast.h"
// What the .dil builtins SystemToast.*, Notification.* and Work.* compile to.
// Declarations only: nothing links unless a screen or the
// app's C++ calls one.
#include "dil/notify/dil_notify.h"
#include "dil/work/dil_work.h"
// ...and Dil.taskbarProgress.* (dil_app TASKBAR_PROGRESS): declarations only too.
#include "dil/taskbar/dil_taskbar_progress.h"

// DIL_HOOKS: the build carries reflection -- the tables a host that never saw
// a screen's C++ type works through. The preview (DIL_PREVIEW), dil::test
// (DIL_TEST_HOOKS) and a debug build with the live inspector (DIL_INSPECT)
// all want the same tables; a release device build defines none of them.
#if defined(DIL_PREVIEW) || defined(DIL_TEST_HOOKS) || defined(DIL_INSPECT)
#ifndef DIL_HOOKS
#define DIL_HOOKS 1
#endif
#endif

// A small function inlined whatever the optimisation level: the per-frame
// fast paths generated code calls on every component (built -Oz on Android).
#if defined(_MSC_VER)
#define DIL_ALWAYS_INLINE __forceinline
#else
#define DIL_ALWAYS_INLINE inline __attribute__((always_inline))
#endif

namespace dil {

//-----------------------------------------------------------------------------
// Version
//-----------------------------------------------------------------------------
// DIL_VERSION_* come from dil/dil_version.h, included above; these are the same
// numbers for code that would rather ask than preprocess.

constexpr int         version()        { return DIL_VERSION_HEX; }
constexpr const char* version_string() { return DIL_VERSION_STRING; }

//-----------------------------------------------------------------------------
// Values
//-----------------------------------------------------------------------------

// Stands in for "no upper bound". A large finite number rather than INFINITY so
// that arithmetic on it stays finite and never produces a NaN that would
// silently poison a whole layout.
constexpr float kUnbounded = 1.0e30f;

inline bool  bounded(float v)                    { return v < kUnbounded; }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// clampf() with the guarantee that a minimum always beats a conflicting
// maximum, which is what every layout system means by "at least this big".
inline float fit(float v, float lo, float hi)
{
    if (hi < lo) hi = lo;
    return v < lo ? lo : (v > hi ? hi : v);
}

// Packed the way the vertex format wants it: 0xAABBGGRR.
struct Color
{
    uint32_t v = 0;

    Color() = default;
    explicit constexpr Color(uint32_t packed) : v(packed) {}

    static constexpr Color rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
    {
        return Color((uint32_t)a << 24 | (uint32_t)b << 16 | (uint32_t)g << 8 | (uint32_t)r);
    }

    uint32_t u32() const { return v; }
    bool  opaque() const { return (v & 0xFF000000u) != 0; }

    bool operator==(const Color& o) const { return v == o.v; }
    bool operator!=(const Color& o) const { return v != o.v; }
};

struct Rect
{
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;

    Vec2 tl() const { return Vec2(x, y); }
    Vec2 br() const { return Vec2(x + w, y + h); }

    float right()  const { return x + w; }
    float bottom() const { return y + h; }

    Rect deflate(float p) const
    {
        float nw = w - 2.0f * p;
        float nh = h - 2.0f * p;
        return { x + p, y + p, nw > 0.0f ? nw : 0.0f, nh > 0.0f ? nh : 0.0f };
    }

    bool contains(Vec2 pt) const
    {
        return pt.x >= x && pt.x < x + w && pt.y >= y && pt.y < y + h;
    }

    bool operator==(const Rect& o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
    bool operator!=(const Rect& o) const { return !(*this == o); }
};

struct Size
{
    float w = 0.0f, h = 0.0f;

    bool operator==(const Size& o) const { return w == o.w && h == o.h; }
    bool operator!=(const Size& o) const { return !(*this == o); }
};

// vector2d, vector3d and vector4d: what a ShaderEffect's
// vec2..vec4 uniforms are given, besides a point, a size, a rect or a color.
struct Vector2D
{
    float x = 0.0f, y = 0.0f;
    bool operator==(const Vector2D& o) const { return x == o.x && y == o.y; }
    bool operator!=(const Vector2D& o) const { return !(*this == o); }
};
struct Vector3D
{
    float x = 0.0f, y = 0.0f, z = 0.0f;
    bool operator==(const Vector3D& o) const { return x == o.x && y == o.y && z == o.z; }
    bool operator!=(const Vector3D& o) const { return !(*this == o); }
};
struct Vector4D
{
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 0.0f;
    bool operator==(const Vector4D& o) const { return x == o.x && y == o.y && z == o.z && w == o.w; }
    bool operator!=(const Vector4D& o) const { return !(*this == o); }
};

// DIL's value types. `rect` and `size` are Rect and Size above, with DIL's field
// names mapped onto them (width is w); these are the other three.
struct Point
{
    float x = 0.0f, y = 0.0f;

    bool operator==(const Point& o) const { return x == o.x && y == o.y; }
    bool operator!=(const Point& o) const { return !(*this == o); }
};

// MouseEvent: what a MouseArea handler written `(mouse) => { ... }` has,
// and hands on to a function taking one. Where the pointer
// was, in the area's own dp, and which button. `accepted` is kept for code
// that writes it; DIL's MouseArea takes what it handles.
struct MouseEvent
{
    float x = 0.0f, y = 0.0f;
    int   button    = 0;
    int   modifiers = 0;
    bool  accepted  = true;

    bool operator==(const MouseEvent& o) const
    {
        return x == o.x && y == o.y && button == o.button && modifiers == o.modifiers &&
               accepted == o.accepted;
    }
    bool operator!=(const MouseEvent& o) const { return !(*this == o); }
};

// What text is drawn with: a family, a size, a weight and a slant. A weight of
// 0 means none was given.
struct Font
{
    std::string family;
    float       pixel_size = 0.0f;
    int         weight     = 0;
    bool        italic     = false;

    bool operator==(const Font& o) const
    {
        return family == o.family && pixel_size == o.pixel_size && weight == o.weight &&
               italic == o.italic;
    }
    bool operator!=(const Font& o) const { return !(*this == o); }
};

// What a DIL property of type `image` holds: where an image comes from. An
// Image element takes one of these, or the plain string it is written as.
struct ImageSource
{
    std::string source;

    bool operator==(const ImageSource& o) const { return source == o.source; }
    bool operator!=(const ImageSource& o) const { return !(*this == o); }
};

// The box handed down through measure(). An axis whose max is kUnbounded is
// free: the child may be as large as its content wants.
struct Constraints
{
    float min_w = 0.0f, max_w = kUnbounded;
    float min_h = 0.0f, max_h = kUnbounded;

    // The max is the parent's size, for percentages and `fill` to resolve
    // against, rather than a limit. An Item hands its children this: it puts
    // each one where it says at its own size, so a child written wider than
    // its parent is that wide. A layout hands down a real limit.
    bool reference = false;
};

// How an item decides its extent on one axis.
//
//   Fill    - take the whole available extent (falls back to content if free)
//   Content - shrink-wrap whatever is inside
//   Affine  - frac * available + off
//
// Affine is one form covering what used to be three: a plain `height: 40` is
// frac 0, a `width: 50%` is off 0, and `width: 100% - 40` -- the thing you would
// otherwise reach for parent.width to express -- is both.
enum class SizeMode : uint8_t { Fill, Content, Affine };

// Cross-axis placement inside a layout, and glyph placement inside a Text.
// Implicit is a Text's or text field's alignment when none was written:
// implicit alignment, which follows the direction of the text (left for a
// left-to-right paragraph, right for a right-to-left one), where an explicit
// Start is `AlignLeft` and is mirrored with the layout.
// Justify is Text.AlignJustify, which only a Text's and a TextEdit's lines take.
enum class Align : uint8_t { Start, Center, End, Stretch, Implicit, Justify };

// The point an item's `rotation` and `scale` turn and grow about, one of nine.
enum class TransformOrigin : uint8_t
{
    TopLeft, Top, TopRight,
    Left,    Center, Right,
    BottomLeft, Bottom, BottomRight,
};

// One entry of an item's `transform:` list -- Rotation, Scale and
// Translate, which are values here rather than objects because nothing ever
// looks one up by id.
// matrix4x4: Dil.matrix4x4(m11, m12, ..., m44), a row at
// a time, acting on (x, y, z, 1) as a column.
struct Matrix4x4
{
    float m11 = 1.0f, m12 = 0.0f, m13 = 0.0f, m14 = 0.0f;
    float m21 = 0.0f, m22 = 1.0f, m23 = 0.0f, m24 = 0.0f;
    float m31 = 0.0f, m32 = 0.0f, m33 = 1.0f, m34 = 0.0f;
    float m41 = 0.0f, m42 = 0.0f, m43 = 0.0f, m44 = 1.0f;

    bool operator==(const Matrix4x4& o) const
    {
        return m11 == o.m11 && m12 == o.m12 && m13 == o.m13 && m14 == o.m14 && m21 == o.m21 && m22 == o.m22 &&
               m23 == o.m23 && m24 == o.m24 && m31 == o.m31 && m32 == o.m32 && m33 == o.m33 && m34 == o.m34 &&
               m41 == o.m41 && m42 == o.m42 && m43 == o.m43 && m44 == o.m44;
    }
    bool operator!=(const Matrix4x4& o) const { return !(*this == o); }
};

// The same matrix for coordinates `s` times larger -- dp to device pixels,
// which is what dilc scales a length by: what it moves grows, what it divides
// by shrinks.
inline Matrix4x4 operator*(Matrix4x4 m, float s)
{
    m.m14 *= s;
    m.m24 *= s;
    m.m34 *= s;
    if (s != 0.0f)
    {
        m.m41 /= s;
        m.m42 /= s;
        m.m43 /= s;
    }
    return m;
}

struct TransformStep
{
    // Matrix4x4: The graphics work.
    enum class Kind : uint8_t { Rotation, Scale, Translate, Matrix4x4 };

    Kind  kind  = Kind::Translate;
    float ox    = 0.0f, oy = 0.0f;   // origin, for Rotation and Scale
    float angle = 0.0f;              // Rotation, in degrees, clockwise
    float sx    = 1.0f, sy = 1.0f;   // Scale
    float dx    = 0.0f, dy = 0.0f;   // Translate

    // Rotation's axis: about z, the plane's own turn; any other,
    // a turn out of the plane, seen in perspective as a projection.
    Vector3D axis{ 0.0f, 0.0f, 1.0f };

    // Matrix4x4's, in device pixels (dilc scales it from dp).
    dil::Matrix4x4 matrix;

    // Changes nothing as it stands: a turn of 0 about any axis, a scale of 1,
    // a move of 0, the identity matrix. A Button's mirror Scale is one of
    // these unless the button is mirrored, and an item whose every step is
    // one is not drawn under a transform at all.
    bool identity() const
    {
        switch (kind)
        {
        case Kind::Rotation:  return angle == 0.0f;
        case Kind::Scale:     return sx == 1.0f && sy == 1.0f;
        case Kind::Translate: return dx == 0.0f && dy == 0.0f;
        case Kind::Matrix4x4: return matrix == dil::Matrix4x4{};
        }
        return false;
    }
};

// One colour at one place along a gradient: GradientStop. An object of
// its own in the generated class, so its colour and its position can be bound
// and animated like any other property.
struct GradientStopDef
{
    float at = 0.0f;
    Color color{};
};

// `gradient: Gradient { ... }`. `angle` is degrees clockwise from top-to-bottom,
// so 0 runs down, 90 runs to the right and 180 runs up; 
// Gradient.Vertical is 0 and Gradient.Horizontal is 90.
struct GradientDef
{
    std::vector<GradientStopDef*> stops;
    float angle = 0.0f;

    // The most a gradient may have. Enough for anything a UI draws, and it is
    // what keeps painting one from allocating.
    static const int kMaxStops = 16;
};

// What `transform:` holds: the steps in the order they were written. Pointers,
// because each step is an object of its own in the generated class -- that is
// what lets its angle or its origin be a binding, be animated, and be scaled
// from dp like any other property.
struct TransformList
{
    std::vector<TransformStep*> steps;
};

enum class Axis : uint8_t { Vertical, Horizontal };

inline float main_of(Axis a, Size s)  { return a == Axis::Vertical ? s.h : s.w; }
inline float cross_of(Axis a, Size s) { return a == Axis::Vertical ? s.w : s.h; }

//-----------------------------------------------------------------------------
// Per-frame context
//-----------------------------------------------------------------------------

struct Ctx
{
    DrawList* dl    = nullptr;
    float     scale = 1.0f;       // density / 160; a bare DIL number is scaled by this
    float     dt    = 0.0f;       // seconds since the last frame, for inertia
    Rect      bounds{};           // the area the root is laid out into

    // Surface pixels per device pixel, which is what a `px` length means. 1 on
    // a device, where the surface is the screen; in the desktop preview it is
    // the zoom, so a hairline is as thin on a shrunken phone as on the phone.
    float     px    = 1.0f;

    // Seconds from some fixed point, on the same clock as dt: for what has to
    // be timed across frames, such as a long press.
    double time = 0.0;

    // This frame's input, in the order the host pushed it (dil_input.h). A
    // component's build() routes it; nothing else reads it.
    const InputEvent* events      = nullptr;
    int               event_count = 0;

    // Which host queue this frame's input came from and which key state it
    // answers wants_keys() with; null means the one implicit Session every
    // screen has always used. Only a host running more than one live
    // component tree at once (the desktop preview) ever sets this.
    input::Session* session = nullptr;
};

class Item;
class Flickable;
class TextInput;

// What a static subtree painted, and what it was painted under.
// A member of the generated component beside the item it belongs to, so a
// screen dilc found nothing static in carries none.
class Item;

struct PaintCache
{
    DrawRecording      rec;
    std::vector<float> key;                // the static key, with dynamic caching off
    bool               valid    = false;
    bool               disabled = false;   // painted something a recording cannot carry
    // ...and when to try recording again (frame_serial()): what could not be
    // carried may be gone by then -- a fade that put a layer under it ended --
    // and a cache refused once is otherwise lost to its container for good.
    // Each refusal in a row waits twice as long.
    uint64_t           retry_at = 0;
    uint8_t            refusals = 0;

    // What the recording was made from (P1, "Paint caches" in dil.cpp): the
    // item's paint stamp then, and what the whole frame drew it under.
    uint32_t stamp = 0, epoch = 0, font_gen = 0, atlas = 0;
    int      gfx = 0;
    float    scale = 0.0f, px = 0.0f, opacity = 0.0f, w = 0.0f, h = 0.0f;
    float    fx = -1.0f, fy = -1.0f;   // the sub-pixel phase it was drawn at
    bool     mirrored = false;
    // Items under it whose drawing has state of their own (an editor's caret,
    // a picture that landed): each with its paint_sig() when recorded.
    std::vector<std::pair<const Item*, uint64_t>> watch;
    // The recording's extent relative to the item's corner, for culling (P2).
    ClipRect bounds;

    PaintCache() = default;
    // Takes what its recording holds out of the budget (PaintCacheCounters::
    // bytes): dilc's are members of the generated class, so every delegate
    // copy that goes takes one with it.
    ~PaintCache();
};

// Drops every recording, for whatever writes an item's fields from outside the
// component -- the preview's inspector. Recorded again the next time each is
// drawn.
void invalidate_paint_caches();

// Counted since the process started: subtrees drawn from a recording, and
// recordings made. What the tests and the inspector read.
struct PaintCacheCounters
{
    unsigned long long replayed = 0;
    unsigned long long recorded = 0;
    unsigned long long culled   = 0;   // replays skipped: wholly outside the clip (P2)
    // Why recordings were made again (P1): the item's stamp moved, what the
    // frame draws it under changed (scale, opacity, fonts, phase, epoch), or
    // a watched item's drawing state moved; and how often everything was
    // thrown out at once (repaint_all, relayout_all).
    unsigned long long miss_stamp = 0, miss_context = 0, miss_watch = 0, epochs = 0;
    size_t             bytes    = 0;   // held by every recording now
    // The most watched-item entries one recording has kept: one an item
    // under it, however deep the recordings nest.
    size_t             watch_max = 0;
};
PaintCacheCounters paint_cache_counters();
// Starts the counts (and watch_max) again from zero; `bytes` is what is held
// now and stays. For a test that reads a high-water mark in a process other
// tests have drawn in (tests\regress\dtest-run.ps1 -Bundle).
void reset_paint_cache_counters();

// Off paints every static subtree the ordinary way, every frame: what a test
// compares the recordings against. On by default.
void set_paint_caching(bool on);

// P1: any subtree that has drawn the same twice running is kept as a
// recording, not only the ones dilc proved static, and replayed while its
// paint stamp holds. Off: only dilc's static subtrees, keyed by their layout
// as before -- the kill switch. On by default.
void set_dynamic_paint_caching(bool on);
bool dynamic_paint_caching();

// The safety net (preview --check-paint, DIL_PAINT_CHECK=1): every replay is
// painted afresh as well and compared; a difference is a missing mark, and
// the fresh drawing is the one used.
struct PaintMismatch
{
    const Item* item = nullptr;
    size_t      vtx_cached = 0, vtx_fresh = 0;
};
void set_paint_check(bool on);
bool paint_check();
const std::vector<PaintMismatch>& paint_mismatches();
void clear_paint_mismatches();
struct DragAttached;   // dil_handlers.h: what `Drag.*` puts beside an item
struct KeysAttached;            // dil_focus.h: `Keys.*`
struct KeyNavigationAttached;   // dil_focus.h: `KeyNavigation.*`
struct KeyEvent;                // dil_focus.h: a key, as a handler sees it
struct AccessibleAttached;      // dil_a11y.h: `Accessible.*`
struct TipAttached;             // dil_tip.h: `ToolTip.*`
void   focus_forget(Item* it);  // dil_focus.cpp: an item going away gives up focus
// dil_focus.cpp: how the focus last came to an item -- 1 by Tab, -1 by Backtab
// (Shift+Tab), 0 any other way (asked for, a press). What a control with more
// than one stop inside it asks when the focus reaches it: a RangeSlider come
// to backwards starts on its second handle.
int    focus_arrival();
void   fast_forget(Item* it);   // dil_fast.cpp: an item going away leaves the fast frames
// An item that carries `Drag.*` going away: a drag of it ends, as its
// destructor would end one (review 2026-11-02f). In dil.cpp, so
// a program without dil_drop.cpp links; that file installs what it runs.
void   drag_item_gone(Item* it);
void   wrote_px_item_gone(Item* it);   // see wrote_px() below
void   set_drag_item_gone_hook(void (*hook)(Item* it));
// An item a grab_to_file() is waiting for going away: the grab fails rather
// than drawing freed memory (review 2026-11-02g). dil_grab.cpp installs it.
void   grab_item_gone(Item* it);
void   set_grab_item_gone_hook(void (*hook)(Item* it));

// A fragment shader of the screen's own, over whatever it is written inside.
//
// Elsewhere a ShaderEffect an item with `source` properties; here it is the
// layer of the item it is written in, which is the case that matters and needs
// no second way of naming a texture. Writing one turns the item's layer on.
//
// The source names `source` for the texture and `dil_TexCoord0` for the
// coordinate, and `u0` to `u7` for the numbers below.
class Image;
class Item;

// `mesh: GridMesh { resolution }`: the cells a vertex stage
// runs over.
struct GridMeshDef
{
    Size resolution{ 1.0f, 1.0f };
};

struct ShaderEffectDef
{
    std::string fragment;
    std::string vertex;   // the graphics work: `vertex { }`, empty without one

    // u0..u7, or the shader's own uniforms laid out by dilc:
    // sixteen floats, all handed over; the ones never written are zero.
    float u[16] = {};

    // `uniform sampler2D` 1..3: an Image's picture, or an item
    // drawn into a layer of its own for it.
    struct Source
    {
        Image* image = nullptr;
        Item*  item  = nullptr;
    } src[3];

    GridMeshDef* mesh = nullptr;

    // What hands it to the draw list (dil_shader_effect.cpp), set by dilc on
    // each one a screen writes; without it the layer is drawn plain.
    void (*apply)(const ShaderEffectDef& sh, const Ctx& c, EffectParams& fx) = nullptr;

    // An Image's texture, for a sampler bound to one: set by dilc only then,
    // so a ShaderEffect without pictures links no picture loading.
    TextureId (*image_texture)(Image& img, const Ctx& c) = nullptr;
};

void      shader_effect_apply(const ShaderEffectDef& sh, const Ctx& c, EffectParams& fx);
TextureId effect_image_texture(Image& img, const Ctx& c);

// What dilc writes a vec2..vec4 uniform with: the value's
// numbers into the block, in order. A colour goes as straight RGBA, 0 to 1.
inline void effect_put(float* u, float v)            { u[0] = v; }
inline void effect_put(float* u, const Vector2D& v)  { u[0] = v.x; u[1] = v.y; }
inline void effect_put(float* u, const Vector3D& v)  { u[0] = v.x; u[1] = v.y; u[2] = v.z; }
inline void effect_put(float* u, const Vector4D& v)  { u[0] = v.x; u[1] = v.y; u[2] = v.z; u[3] = v.w; }

// A ShaderEffect's Direct3D 11 bytecode, registered by generated code on a
// Windows build under the GLSL it was translated from (dilc --hlsl-fxc). The
// D3D11 backend looks it up by that text. Defined only where there is a D3D11
// backend to receive it (dil_gpu.cpp); nothing else calls it.
void register_effect_bytecode(const char* glsl, const unsigned char* code, unsigned size);

// The same for the Vulkan backend (a Linux build, dilc --spirv-embed): a ShaderEffect's SPIR-V, `bytes` long, under the
// GLSL it was made from. Defined where there is a Vulkan backend (dil_gpu.cpp); without one it does nothing.
void register_effect_spirv(const char* glsl, const unsigned* words, unsigned bytes);

// The same for the Metal backend (a macOS build, dilc --msl-embed): a ShaderEffect's MSL source (NUL-terminated, a
// complete library with the entry point `dil_effect`; dil/compiler/dil_msl.h) under the GLSL it was made from. Defined
// where there is a Metal backend; generated code calls it only under DIL_HAVE_METAL.
void register_effect_msl(const char* glsl, const char* msl);

struct LayerAttached;
struct MultiEffectDef;

// What draws a layer whose effect is more than the backend's one pass:
// layer.effect's colour kinds, OpacityMask and InnerShadow, and
// a MultiEffect, as layers nested one inside the next, each drawn back through
// the one before it (dil_effects.cpp). dilc points LayerAttached::fx_ops at it
// where a screen writes one, so an app that writes none links none of it.
struct LayerFxOps
{
    float (*spread)(const LayerAttached& l);
    // `flat`: the item's coordinates are the display's (Item::render), so a
    // box of its own is fitted as fit_layer_box() fits one.
    void  (*render)(Item& it, const Ctx& c, ClipRect box, bool flat);
};

// A layer's box as Item::render() makes it, where `flat` says the coordinates
// are the display's: cut to the display, and then out to whole pixels -- for
// all but a texture a ShaderEffect maps over the item, one of a size of its
// own, or a part of the item (`source`, layer.sourceRect), each of which spans
// exactly what it says.
ClipRect fit_layer_box(const LayerAttached& l, ClipRect box, bool flat, bool source);

// The same for a layer an item's paint() opens itself (a Canvas's bitmap, a
// translucent vector icon), in the coordinates being drawn in: when they are
// the display's, cut to it and out to whole pixels, so what the layer holds is
// not resampled half a pixel off as it is drawn back; as it is otherwise.
ClipRect fit_paint_layer_box(const DrawList& dl, ClipRect box);

// What draws a Rectangle's layer shadow with no layer (dil_rect_shadow.cpp):
// dilc points LayerAttached::box_shadow at it from a Rectangle that writes
// Layer.Shadow, or a MultiEffect with nothing but a shadow.
struct LayerShadowOps
{
    // Whether the layer would draw nothing but the shadow and the Rectangle
    // as it is, this frame: then the shadow is drawn per pixel instead.
    bool (*fits)(const Item& it, const Ctx& c);
    // Draws it, in the item's own coordinates, before the item paints.
    void (*draw)(const Item& it, const Ctx& c);
};

// What `layer.*` puts beside an item. Its own object, so an item without one
// carries a pointer and nothing else.
struct LayerAttached
{
    bool enabled = false;

    // What the layer's pixels go through on their way back. `dil::EffectParams`
    // is the draw list's; its lengths -- radius and offsets -- arrive in
    // pixels, scaled by the generated code like any other length.
    EffectParams effect;

    // A ShaderEffect written inside the item. It turns the layer on and gives
    // it its own fragment shader; the eight numbers follow it.
    ShaderEffectDef* shader = nullptr;

    // How far past the item's own bounds the effect reaches, in pixels: a blur
    // and a shadow spread, and anything drawn outside the layer's box is lost.
    float spread() const;

    // layer.textureSize, in pixels (0: the box's own); layer.smooth
    // false draws the texture back unfiltered, layer.mipmap with mipmaps;
    // layer.sourceRect, in the item's own dp (a width of 0: the item), is the
    // part of it that goes into the texture.
    Size texture_size{};
    bool smooth = true;
    bool mipmap = false;
    Rect source_rect{};

    // clipRadius (a DIL extension): the item is drawn into a
    // layer and back through a rounded-rectangle mask over its frame -- its
    // children clipped round. Per corner, below zero means `clip_radius`. In
    // pixels, scaled by dilc.
    float clip_radius = 0.0f;
    float clip_tl = -1.0f, clip_tr = -1.0f, clip_br = -1.0f, clip_bl = -1.0f;

    // layer.blendMode: how the layer mixes with what is under it.
    BlendMode blend = BlendMode::Normal;

    // A ShaderEffect samples this item: drawn into a layer of its
    // own, ahead of everything; hide_source leaves it out where it is.
    bool texture_source = false;
    bool hide_source    = false;

    // A visible ShaderEffectSource with hideSource: true draws this item; it
    // is not drawn where it is (Item::render skips it but for that drawing).
    bool drawn_elsewhere = false;

    // layer.maskSource: the item Layer.OpacityMask draws this one
    // through. `multi`: a MultiEffect's numbers -- `layer.effect: MultiEffect
    // { }`'s, or a MultiEffect item's own. `fx_ops`: what draws them and the
    // other kinds the backend does not (see LayerFxOps); without it, a plain
    // layer.
    Item*             mask_source = nullptr;
    MultiEffectDef*   multi       = nullptr;
    const LayerFxOps* fx_ops      = nullptr;

    // A Rectangle's shadow drawn without the layer when it can be (see
    // LayerShadowOps); null, and the layer is drawn, otherwise.
    const LayerShadowOps* box_shadow = nullptr;

    // Whether any of it asks for a layer of its own, layer.enabled or not.
    bool forces_layer() const
    {
        return clip_radius > 0.0f || clip_tl > 0.0f || clip_tr > 0.0f || clip_br > 0.0f ||
               clip_bl > 0.0f || blend != BlendMode::Normal || texture_source;
    }
};

//-----------------------------------------------------------------------------
// Anchors
//-----------------------------------------------------------------------------

// A line on an item that an anchor can follow.
enum class AnchorLine : uint8_t { None, Left, Right, HCenter, Top, Bottom, VCenter, Baseline };

// One anchored edge: the item it follows -- the parent, or a sibling -- and
// which of that item's lines.
struct AnchorRef
{
    Item*      item = nullptr;   // null: this edge is not anchored
    AnchorLine line = AnchorLine::None;
};

// The target a component root's `anchors.x: parent.x` has: whatever holds
// the root while it runs, which the container placing it reads as itself.
Item* anchor_parent();

// Perspective, dil_perspective.cpp: what an item turned out of
// the plane is asked through. use_perspective() installs it; dilc calls that
// from a component that writes a Rotation axis or a Matrix4x4.
struct PerspectiveOps
{
    bool (*is)(const Item& it);
    Mat3 (*local)(const Item& it);
    bool (*unproject)(const Item& it, Vec2& p);
    void (*grid)(DrawList& dl, const Mat3& m, ClipRect box, uint32_t tint);
};
void                  set_perspective_ops(const PerspectiveOps* ops);
const PerspectiveOps* perspective_ops();
void                  use_perspective();

// How `it`'s layer is drawn back into what holds it: layer.smooth and
// layer.mipmap, its blend mode, hideSource, clipRadius.
LayerBack layer_back(const Item& it);

// What dilc points Image::mipmapper at: gpu::make_mipmapped().
bool image_mipmap(TextureId tex);

// effect_put() for the value types defined after ShaderEffectDef.
inline void effect_put(float* u, const Point& v) { u[0] = v.x; u[1] = v.y; }
inline void effect_put(float* u, const Size& v)  { u[0] = v.w; u[1] = v.h; }
inline void effect_put(float* u, const Rect& v)  { u[0] = v.x; u[1] = v.y; u[2] = v.w; u[3] = v.h; }
inline void effect_put(float* u, const Color& c)
{
    const uint32_t p = c.u32();
    u[0] = (float)(p & 0xFFu) / 255.0f;
    u[1] = (float)((p >> 8) & 0xFFu) / 255.0f;
    u[2] = (float)((p >> 16) & 0xFFu) / 255.0f;
    u[3] = (float)((p >> 24) & 0xFFu) / 255.0f;
}

// A per-edge margin nobody gave, which falls back to `margins`.
constexpr float kUnsetMargin = -1.0e30f;

// An AnchorAnimation moving an anchored item: where the item was when the
// change began, from its parent's child_origin(), px, and how far along it is
// to where its anchors put it. The container blends the two as it places it.
struct AnchorMotion
{
    Rect  from{};
    float k    = 1.0f;
    bool  live = false;
};

// What an anchored item follows, as dilc resolved it: `fill` and `centerIn`
// are already edges and centres here, and whatever the anchors' precedence overrides
// is already gone. Lengths are px. Held by the generated component beside the
// element, and reached through Item::anchors.
// An edge whose line is chosen while running (`anchors.left: wide ? parent.left :
// undefined`, or `anchors.left = undefined` in a handler): dilc lists the lines it
// may follow, and its binding or assignment writes the number of one, or -1 for
// none, which puts that line on the edge at once.
struct AnchorPick
{
    AnchorRef*       edge    = nullptr;
    const AnchorRef* choices = nullptr;
    int              count   = 0;
    int              picked  = -1;

    AnchorPick& operator=(int i)
    {
        picked = i;
        if (edge)
            *edge = (i >= 0 && i < count) ? choices[i] : AnchorRef{};
        return *this;
    }
    operator int() const { return picked; }
};

struct Anchors
{
    AnchorRef left, right, hcenter;
    AnchorRef top, bottom, vcenter, baseline;

    // The edges chosen while running, in the order above; set up by the
    // generated constructor, which points each at its edge and its choices.
    AnchorPick pick[7];

    float margins         = 0.0f;
    float left_margin     = kUnsetMargin;
    float right_margin    = kUnsetMargin;
    float top_margin      = kUnsetMargin;
    float bottom_margin   = kUnsetMargin;
    float hcenter_offset  = 0.0f;
    float vcenter_offset  = 0.0f;
    float baseline_offset = 0.0f;

    // anchors.alignWhenCentered, true by default: a centred item's half
    // width and height, and the half of the item it is centred on, are rounded
    // to whole units (width / 2, rounded), so
    // what is centred is not drawn on half a pixel (review 2026-11-02f).
    bool align_centered = true;

    // The arrange pass that last placed the item, so a sibling following it
    // can have it placed first without placing it twice.
    uint32_t placed = 0;

    // Set while an AnchorAnimation moves the item.
    AnchorMotion* motion = nullptr;

    float margin(float m) const { return m > kUnsetMargin ? m : margins; }

    bool horizontal() const { return left.item || right.item || hcenter.item; }
    bool vertical()   const { return top.item || bottom.item || vcenter.item || baseline.item; }
};

// Layout.* on a child of a VerticalLayout, a HorizontalLayout or a GridLayout,
// beyond the minimum, maximum, spans and alignment every Item already holds.
// Held by the generated component beside the element, for a child that writes
// any Layout.*. A field nobody wrote leaves DIL's own behaviour in place.
struct LayoutAttached
{
    int8_t fill_w = -1;          // Layout.fillWidth: 1 grow and shrink, 0 fixed, -1 not written
    int8_t fill_h = -1;
    float  pref_w = -1.0f;       // Layout.preferredWidth: < 0 not given
    float  pref_h = -1.0f;
    // Layout.horizontalStretchFactor / verticalStretchFactor: once any child
    // of a layout gives one above 0, room to spare is shared by the factors
    // among the children that fill, none below its preferred size or above
    // its maximum. < 0 not given.
    int    stretch_h = -1;
    int    stretch_v = -1;
    float  margins       = 0.0f;
    float  left_margin   = kUnsetMargin;
    float  right_margin  = kUnsetMargin;
    float  top_margin    = kUnsetMargin;
    float  bottom_margin = kUnsetMargin;
    int    row    = -1;          // a GridLayout cell; < 0 flows into the next free one
    int    column = -1;
    Align  v_align = Align::Stretch;   // Layout.alignment's vertical flag, in a GridLayout
    // Layout.alignment's flag ALONG a VerticalLayout's / HorizontalLayout's
    // line (Dil.AlignRight in a RowLayout): the child's cell then keeps the room
    // its share gives it past its maximum, and the child sits inside the cell
    // by this. Stretch: not written, the cell is the child's own size.
    Align  along   = Align::Stretch;
    // Layout.centerIn: what `anchors.centerIn: parent` on a layout's child
    // becomes. The children the layout places are moved along its axis into
    // the middle of whatever room they leave, as an anchored child is centred
    // in an Item; across, it is Layout.alignment's centre.
    bool   center = false;

    // A SplitView's drag writes the pane's size into pref_w (pref_h), over
    // what its binding gave: `drag_from` is what the binding had said and
    // `drag_to` what the drag left, both px at `drag_scale` (0: not dragged).
    float  drag_from  = 0.0f;
    float  drag_to    = 0.0f;
    float  drag_scale = 0.0f;

    float margin(float m) const { return m > kUnsetMargin ? m : margins; }
};

// What a binding of Layout.preferredWidth (or Height; SplitView.* is the same)
// leaves in `pref`, given that it works out to `v`. A binding that reads
// geometry runs again whenever content changes anywhere -- a menu opening is
// enough -- and one that says what it said before a SplitView's drag has
// nothing new to ask: the dragged size stays.
inline float bound_preferred(LayoutAttached& l, float pref, float v, float scale)
{
    if (l.drag_scale > 0.0f && scale > 0.0f && pref == l.drag_to)
    {
        const float k = scale / l.drag_scale;
        const float d = v - l.drag_from * k;
        if (d < 0.01f + 1.0e-4f * v && -d < 0.01f + 1.0e-4f * v)
        {
            l.drag_from  = v;
            l.drag_to    = pref * k;
            l.drag_scale = scale;
            return l.drag_to;
        }
    }
    l.drag_scale = 0.0f;
    return v;
}

//-----------------------------------------------------------------------------
// Item - the base of every element
//-----------------------------------------------------------------------------
//
// Two passes, the usual arrangement:
//
//   measure(ctx, constraints) -> Size    "how big would you like to be?"
//   arrange(ctx, rect)                   "here is what you got; place yourself"
//
// Generated code writes the public fields directly -- that is what a binding
// compiles to -- and never touches the protected half.

#if defined(DIL_HOOKS)
class Item;
// The type names an item answers to, for dil::test's `Button{...}` selectors
// and the inspector: what generated constructors tag it with (an element's
// kind, then each component it is the root of). dil_reflect.cpp.
void kinds_forget(const Item* it);
#endif

// The roots of Windows destroyed (dil_window.cpp): a `property Window` may
// still hold one, and window_of() must not walk from it. An Item made at one
// of those addresses is live again, and comes off the list. Kept in dil.cpp,
// so a program without dil_window.cpp links; that file installs the hook.
//
// Item's constructor reaches them through a function, not the variables: the
// preview's runtime is a DLL that exports its functions only, and an inline
// read of a variable in another module does not link there.
extern bool g_window_roots_gone;
extern void (*g_window_root_reborn)(const Item* it);
void window_root_check(const Item* it);

class Item
{
public:
    Item()
    {
        window_root_check(this);
    }
    virtual ~Item()
    {
#if defined(DIL_HOOKS)
        kinds_forget(this);
#endif
        if (wants_focus || has_focus_proxy)
            focus_forget(this);
        if (own_cache_ || paint_watch_)
            paint_forget(this);
        if (fast_target_)
            fast_forget(this);
        if (drag)
            drag_item_gone(this);
        if (grab_pending_)
            grab_item_gone(this);
        if (wrote_px_)
            wrote_px_item_gone(this);
    }

    // ---- inputs, written by generated bindings ----------------------------
    SizeMode w_mode = SizeMode::Fill;
    SizeMode h_mode = SizeMode::Content;
    float    w_frac = 0.0f, w_off = 0.0f;   // Affine: frac * available + off
    float    h_frac = 0.0f, h_off = 0.0f;
    float    min_w  = 0.0f, max_w = kUnbounded;
    float    min_h  = 0.0f, max_h = kUnbounded;
    float    stretch = 0.0f;         // share of a layout's leftover main axis
    Align    align   = Align::Stretch;
    bool     visible = true;

    int      column_span = 1;        // GridLayout only
    int      row_span    = 1;

    // Where a child of an Item or a Rectangle goes, from its parent's top-left,
    // in px. Every other container places its children itself and never reads
    // these. `z` orders painting and taps among siblings: higher is on top, and
    // equal z keeps the order the children were added in.
    float    x = 0.0f, y = 0.0f;
    float    z = 0.0f;

    // implicitWidth / implicitHeight given a value: the size the item reports
    // for its content in place of what the content measures to. < 0 is none.
    float    implicit_w = -1.0f, implicit_h = -1.0f;

    // Set when the item is anchored: an Item or a Rectangle places it by these
    // instead of by x and y, on each axis something is anchored on.
    Anchors* anchors = nullptr;

    // Set when the item writes Layout.*; read by the layouts.
    LayoutAttached* layout = nullptr;

    // Set when the item writes Drag.*: what it carries while it is dragged, and
    // where on it the drag is held. See dil_handlers.h.
    DragAttached* drag = nullptr;
    // Whether its drag is on: `Drag.active` read back (dil_drop.cpp). Not
    // drag_active(): that is dil::drag_active(), any drag at all, which a
    // DropArea's own members call unqualified.
    bool drag_attached_active() const;

    // ---- how it is painted, rather than where it is laid out ---------------
    //
    // None of these moves anything in the box model: an item keeps the frame
    // layout gave it, and these change only what comes out of the draw list and
    // where a pointer has to be to be on it. So they never start a layout pass,
    // which is what lets one of them animate for nothing.
    //
    // `opacity` multiplies down the tree, and is applied to each
    // vertex -- so two overlapping children of a half-transparent item show
    // through each other. `layer.enabled` is the group-opacity answer.
    float opacity = 1.0f;

    // Clockwise degrees and a uniform factor, both about `transform_origin`.
    float rotation = 0.0f;
    float scale    = 1.0f;

    TransformOrigin transform_origin = TransformOrigin::Center;

    // `transform:`, when the item writes one. Applied before `scale` and
    // `rotation` in reading order -- `transform: [A, B]` is the matrix A*B, so
    // B acts on a point first.
    TransformList* transform = nullptr;

    // `layer.enabled`: the item and everything under it are drawn
    // into a texture of their own, and that texture is drawn where they were.
    //
    // Two things follow. `opacity` then applies to the group rather than to
    // each vertex, so two overlapping children of a half-transparent item stop
    // showing through each other -- the reason for having layers at all. And
    // there is something for an effect to read, which is the other one.
    //
    // It costs a texture the size of the item and a second pass over its
    // pixels, so it is asked for rather than inferred.
    LayerAttached* layer = nullptr;

    bool transformed() const
    {
        if (rotation != 0.0f || scale != 1.0f)
            return true;
        if (transform)
            for (const TransformStep* s : transform->steps)
                if (s && !s->identity())
                    return true;
        return false;
    }

    // The item's own transform, in the coordinates its frame is in. Identity
    // when it has none, which is the usual case and costs one branch.
    Mat2D local_transform() const;

    // whether that transform turns the item out of the plane --
    // a Rotation about any axis but z, a Matrix4x4 with perspective -- and
    // then the whole of it, projective. Such an item is drawn through a layer.
    // Always false in an app that writes no such transform (use_perspective()).
    bool projective() const;
    Mat3 local_projective() const;

    // scale and rotation alone, about transformOrigin: what local_transform()
    // applies after the list.
    Mat2D prop_transform() const;

    // Where transformOrigin puts the point scale and rotation turn about, in
    // the surface's px: what a PinchHandler keeps under the fingers.
    Vec2 origin_point() const;

    // Its transform with every ancestor's applied over it, and the inverse of
    // that, which is what turns a pointer into the item's own coordinates.
    Mat2D world_transform() const;
    Vec2  to_local(Vec2 p) const;

    // Where a rectangle of the item's own coordinates (its frame, a part of
    // it) is on the screen: itself, unless the item or something holding it
    // is scaled or turned, and then the box round its four corners as they
    // are drawn. What is put beside an item from outside its tree -- a popup
    // under its control, an input method's list at the caret, a screen
    // reader's focus box -- is put beside this, not beside the frame.
    Rect drawn(const Rect& r) const;

    // mapToGlobal(x, y) and mapFromGlobal(x, y), which dilc writes
    // calls of: a point in the item's own dp as a point on the screen (dp,
    // from the top left corner of `c.bounds`), and back -- through the
    // item's and its holders' scale and rotation, as it is drawn and pressed.
    Point map_to_global(const Ctx& c, float x, float y) const;
    Point map_from_global(const Ctx& c, float x, float y) const;

    // LayoutMirroring.enabled as written -- -1 not written, 0 or 1 -- and
    // LayoutMirroring.childrenInherit, which hands the item's mirroring down to
    // what it holds.
    int8_t mirror          = -1;
    bool   mirror_children = false;

    // Whether layout is mirrored for this item. Worked out during arrange, from
    // the item's own settings and what its parent handed down.
    bool mirrored() const { return mirrored_; }
    // Layout.fillWidth and fillHeight as they read back: true only when
    // written true (or given by a nested layout's default), false otherwise.
    bool layout_fill_w() const { return layout && layout->fill_w == 1; }
    bool layout_fill_h() const { return layout && layout->fill_h == 1; }
    // Whether anchors edge i (left, right, hcenter, top, bottom, vcenter,
    // baseline) follows a line now: `x.anchors.left` read back.
    bool anchored_edge(int i) const
    {
        if (!anchors)
            return false;
        const AnchorRef* const e[] = { &anchors->left,   &anchors->right,   &anchors->hcenter,
                                       &anchors->top,    &anchors->bottom,  &anchors->vcenter,
                                       &anchors->baseline };
        return i >= 0 && i < 7 && e[i]->item != nullptr;
    }

    // effectiveHorizontalAlignment, for text: left is right when mirrored.
    Align mirror_align(Align a) const
    {
        if (a == Align::Implicit)
            return mirrored_ ? Align::End : Align::Start;
        return !mirrored_ ? a : a == Align::Start ? Align::End : a == Align::End ? Align::Start : a;
    }

    // Called by whatever arranges the item, before arranging it, with what
    // that container hands its children; the root is handed nothing.
    void resolve_mirror(bool handed, bool inherit)
    {
        const bool given     = mirror >= 0;
        const bool inherits  = inherit || mirror_children;
        const bool passed    = (given && mirror_children) ? mirror == 1 : handed;
        const bool inherited = inherits && passed;
        mirrored_     = given ? mirror == 1 : inherited;
        pass_mirror_  = inherited;
        pass_inherit_ = inherits;
    }

    // Called once, on the root only, right after resolve_mirror(false,
    // false) -- an ambient default from the active language's script when
    // the root left LayoutMirroring.enabled unwritten, cascading to every
    // descendant that leaves it unwritten too, the way Dil.application's own
    // layoutDirection does app-wide (unlike an item's own explicit
    // LayoutMirroring.enabled, which needs childrenInherit to cascade --
    // untouched here; `given` still wins).
    void apply_language_mirror_default(bool rtl)
    {
        if (mirror >= 0)
            return;
        mirrored_     = rtl;
        pass_mirror_  = rtl;
        pass_inherit_ = true;
    }

    // Set by things that are in the tree but are not part of the picture: a
    // Timer. A layout leaves them out of measuring, arranging, painting and
    // taps -- including the spacing between children -- but still ticks them,
    // because ticking is the whole reason they are there.
    bool     no_layout = false;

    // Placed in a ScrollView, it is at least as big as the view
    // TextArea is (text_area.dil sets it on its root).
    bool     fills_view = false;

    // Its background, set on the item a fills_view control draws its frame
    // with: while the control is in a ScrollView the frame is placed on the
    // view and stays put while the content scrolls, as TextArea hands
    // its background to the Flickable it is in.
    bool     view_background = false;

    // Set on what scrolls inside a fills_view control (a TextArea's text):
    // while the control is in a ScrollView it is clipped, besides its own
    // clip, to where a view_background would be placed -- the view inside the
    // item's anchor margins -- so the text stops at the pinned box's top edge
    // rather than running on into the room left above it for a floating label.
    bool     view_clip = false;
    bool     has_view_clip_rect = false;
    Rect     view_clip_rect;

    bool laid_out() const { return visible && !no_layout; }

    // For a view placing what it holds (ListView's touch-up, dil_view.cpp):
    // whether relayout() was called on this item itself -- a property of its
    // own written -- since it last asked, and whether it or anything under it
    // was marked since it was last arranged.
    bool take_relayout_self()
    {
        const bool was = relayout_self_;
        relayout_self_ = false;
        return was;
    }
    bool layout_marked() const { return arrange_dirty_; }

    // `visible` as it reads, which is inherited: false when the item is
    // hidden, when anything holding it is, or when it is a page the thing
    // holding it is not showing -- a StackLayout's other pages, a
    // SwipeView's. What a binding reads; the flag itself stays as written,
    // so a page keeps its own `visible` while it waits its turn.
    bool effective_visible() const
    {
        for (const Item* it = this; it; it = it->parent)
        {
            if (!it->visible)
                return false;
            if (it->parent && !it->parent->shows(it))
                return false;
        }
        return true;
    }

    // `enabled`: false keeps pointers away from the item and from everything
    // it holds. What a binding reads is effective_enabled().
    bool enabled = true;

    // The container holding it, set by that container's add(); null for a
    // root. Only input looks up the tree.
    Item* parent = nullptr;

    // The pointer handlers on it: its onClicked, and the pointer handlers.
    PointerHandler* handlers = nullptr;

    // `enabled` as it reads: false when the item, or anything holding it,
    // is disabled.
    bool effective_enabled() const
    {
        for (const Item* it = this; it; it = it->parent)
            if (!it->enabled)
                return false;
        return true;
    }

    // Focus; see dil_focus.h. `focus: true` is set_focus(true):
    // the last item in a focus scope to ask has it, which has_focus() reads
    // back. active_focus() is whether keys reach it. A FocusScope is an Item
    // with focus_scope set.
    bool     wants_focus         = false;
    bool     focus_scope         = false;
    bool     active_focus_on_tab = false;   // activeFocusOnTab: a stop in the tab chain
    // Set by set_focus_proxy(): forceActiveFocus() here goes to another item
    // (kept in dil_focus.cpp's side table, so no Item pays a pointer for it).
    bool     has_focus_proxy     = false;
    // active_focus() is true while anything inside it has the keys, though it
    // is no scope of its own: a TabBar, whose tabs are each a stop, and which
    // is a FocusScope (`bar.activeFocus` while a tab has the focus).
    bool     focus_within        = false;
    // Set on an item whose children keys may not reach although they are
    // shown: a SwipeView's row of pages (only those in view take keys) and a
    // StackView's box (only the top page does, also while one slides out).
    // keys_gate_fn, set by dil_nav.cpp, says which; see keys_reach().
    bool     keys_gate           = false;
    uint32_t focus_stamp         = 0;

    // Whether keys may reach `child`, one of the items this one holds: it is
    // shown (shows()) and, where keys_gate is set, the item's owner lets them
    // in. What focus, the tab chain, Keys.forwardTo and Shortcut ask; a binding's
    // `visible` and painting stay with shows() alone.
    bool keys_reach(const Item* child) const
    {
        return shows(child) && (!keys_gate || !keys_gate_fn || keys_gate_fn(*this, *child));
    }
    // Shown, and reachable by keys, all the way up: inherited `visible`
    // plus keys_reach() at every level. Enabled-ness is not asked.
    bool keys_visible() const
    {
        for (const Item* it = this; it; it = it->parent)
            if (!it->visible || (it->parent && !it->parent->keys_reach(it)))
                return false;
        return true;
    }
    static bool (*keys_gate_fn)(const Item& holder, const Item& child);

    // Where forceActiveFocus() on this item goes instead: a control that is
    // an editor with a frame around it (TextField, TextArea) hands focus to
    // the editor inside, which is what TextField -- itself the editor --
    // takes when a screen calls field.forceActiveFocus(). Null clears it.
    void set_focus_proxy(Item* proxy);

    KeysAttached*          keys   = nullptr;   // Keys.*, when the element writes any
    KeyNavigationAttached* keynav = nullptr;   // KeyNavigation.*

    // Accessible.*, when the element writes any -- read by dil::a11y to
    // build the accessibility tree. Most items leave this null and cost
    // nothing beyond the pointer.
    AccessibleAttached* accessible = nullptr;

    // ToolTip.*, when the element writes any -- dil_tip.h.
    TipAttached* tip = nullptr;

    // Set by dilc on the top of a subtree it found static -- no
    // binding, state, animation, handler, picture or layer anywhere inside,
    // so nothing in it can change what is drawn except where layout puts it.
    // What the subtree paints is then recorded once and drawn again from the
    // recording while its layout, the scale, the opacity it is drawn at and
    // the fonts stay the same. See "Static subtrees" in dil.cpp.
    PaintCache* paint_cache = nullptr;

    // P1 ("Paint caches" in dil.cpp). Moved by repaint() -- and relayout(),
    // and a move inside what holds it -- whenever this item or anything under
    // it changes how it draws: a recording made at one stamp holds while the
    // stamp does.
    uint32_t paint_stamp_ = 1;

    // An item whose drawing has state of its own, not in any field a binding
    // writes -- an editor's caret, a picture that has landed, a canvas's ops --
    // says so from its constructor, and answers paint_sig() with something
    // that moves whenever that state does.
    void             watch_paint();
    virtual uint64_t paint_sig() const { return 0; }

    void set_focus(bool on);
    bool has_focus() const;
    bool active_focus() const;
    void force_active_focus();

    // What the item holds, in tree order, for what walks the tree without
    // knowing what kind of container each item is -- the tab chain. Null for
    // anything that holds nothing.
    virtual const std::vector<Item*>* child_list() const { return nullptr; }

    // How far it paints past its own frame, in px, on any side: a glow, a
    // shadow. What a popup in a window of its own leaves round itself so the
    // window does not cut it off square (Popup::place_window).
    virtual float paint_outset() const { return 0.0f; }

    // Whether it may be moved by moving its frame -- and its children's, when
    // they say the same -- when what holds it shifts it without changing its
    // size ("Incremental layout" in dil_item.cpp): false for
    // an item whose arrange() does work of its own about where it is.
    virtual bool shifts_by_frame() const { return true; }

    // Whether it shows `child`, one of the items it holds: false for the pages
    // a StackLayout is not showing, which keep `visible` as written.
    virtual bool shows(const Item* child) const
    {
        (void)child;
        return true;
    }

    // Whether it clips what it holds to its frame (`clip`, where it has one).
    virtual bool clips() const { return false; }

    // The rect a fills_view child's view_background is placed on, when this
    // item is a view that pins one (a ScrollView: its viewport).
    virtual bool view_rect(Rect& out) const
    {
        (void)out;
        return false;
    }

    // This item as the Flickable it is, or null: what a control asks of the
    // parent it was written in (a TextArea lends its scroll bar to a bare
    // ScrollView it fills) without RTTI, which the runtime builds without.
    virtual Flickable* as_flickable() { return nullptr; }

    // This item as the Image it is, or null: what a Canvas's drawImage() and
    // createPattern() ask of an element they are handed.
    virtual Image* as_image() { return nullptr; }

    // This item as the TextInput (or TextEdit) it is, or null: what a Dialog
    // asks of what it holds, to find the field a form starts in.
    virtual TextInput* as_text_input() { return nullptr; }

    // Keys, for an item that edits text itself, once its Keys and
    // KeyNavigation have had them and not accepted them. True when it took
    // the key; one it does not take goes on to what holds it.
    virtual bool key_press(const Ctx& c, KeyEvent& ev)
    {
        (void)c;
        (void)ev;
        return false;
    }
    virtual bool key_release(const Ctx& c, KeyEvent& ev)
    {
        (void)c;
        (void)ev;
        return false;
    }

    // A key press offered, before the item with focus hears it, to each item
    // holding that one, nearest first: for an item that closes or commits what is
    // inside it on a key the item inside would take, as a table does with Return
    // and Escape in a cell's editor. True when it took the key.
    virtual bool pre_key(const Ctx& c, KeyEvent& ev)
    {
        (void)c;
        (void)ev;
        return false;
    }

    // Whether it takes this key before any Shortcut hears it: the replaceable handler's
    // ShortcutOverride, which an editor takes for typing and editing keys.
    virtual bool overrides_shortcut(const KeyEvent& ev) const
    {
        (void)ev;
        return false;
    }

    // ---- output -----------------------------------------------------------
    Rect frame{};

    // Who hears that this item's size changed when `parent` does not say: a
    // ScrollBar's background and handle, which the bar arranges without
    // holding them. Only relayout() reads it. See "Incremental layout" in
    // dil_item.cpp.
    Item* layout_owner = nullptr;

    // ---- protocol ---------------------------------------------------------
    //
    // In a preview build these are counted: how often a screen measures and
    // arranges is the cost of its layout, and the inspector shows it per frame.
    //
    // measure() answers from what it worked out before when nothing under the
    // item has changed since and it is asked with the same constraints; see
    // "Incremental layout" in dil_item.cpp.
    Size measure(const Ctx& c, Constraints con);
    Size measured() const { return cached_; }

    // What a container calls to place a child: arrange(), unless nothing under
    // the child has changed since it was last arranged at exactly `r`, with
    // the same mirroring -- then its frame, and everything under it, already
    // is what arrange() would make it.
    void arrange_to(const Ctx& c, Rect r);

    // Where a hidden item would be, for a sibling anchored to it: a hidden item keeps a
    // hidden item's geometry, and `anchors.left: icon.right` beside a hidden
    // icon sits where the icon would end (review 2026-11-02f; it was the
    // screen's corner). Only its frame: nothing under it is arranged, and the
    // first arrange once it is shown is a whole one.
    void place_unshown(Rect r)
    {
        frame       = r;
        placed_gen_ = 0;
    }

    // What the content would measure to with no constraints at all: DIL's
    // implicitWidth / implicitHeight. Measured on demand, between layout
    // passes; layout re-measures everything it uses, so nothing is disturbed.
    // Never under its own minimum or over its maximum: a TextField's outline
    // is its minHeight (the background's implicit height), and an implicitHeight
    // of just its text left what was sized from it short of the box it drew.
    virtual Size implicit_size(const Ctx& c)
    {
        return implicit_bounded(measure_content(c, Constraints{}));
    }

    // A measured implicit size as it is read back: a written implicitWidth /
    // implicitHeight in place of the measure, then held to the item's own
    // minimum and maximum. The clamp comes last: a TextField's implicitHeight
    // is its text and paddings, and `myField.height` read from it came out
    // short of the minHeight box it drew.
    Size implicit_bounded(Size s) const
    {
        if (implicit_w >= 0.0f) s.w = implicit_w;
        if (implicit_h >= 0.0f) s.h = implicit_h;
        s.w = s.w < min_w ? min_w : (s.w > max_w ? max_w : s.w);
        s.h = s.h < min_h ? min_h : (s.h > max_h ? max_h : s.h);
        return s;
    }

#ifdef DIL_PREVIEW
    virtual void arrange(const Ctx&, Rect final_rect);
#else
    virtual void arrange(const Ctx&, Rect final_rect) { frame = final_rect; }
#endif
    virtual void paint(const Ctx& c) = 0;

    // From the top of the item to the baseline of its first line of text, in
    // px: what `anchors.baseline` lines up. 0 for anything that is not text.
    virtual float baseline() const { return 0.0f; }

    // Runs every frame, after layout and before paint, for anything that
    // animates on its own -- scroll inertia today, property animation later.
    virtual void tick(const Ctx&) {}

    // The screen stops showing it -- a Popup closed with it inside -- so
    // nothing will tick it again: whatever it holds because it has focus, an
    // editor's keyboard and handles, it lets go of now. Its `focus` is left
    // as it was, so it has focus again when the popup opens again.
    virtual void blur() {}

    // Whether it is holding what focus gave it right now -- an editor's
    // keyboard. What lets focus::settle() tell an item that had focus when it
    // was hidden from one that merely asked for it while hidden.
    virtual bool holds_focus() const { return false; }

    // Something inside this item -- an editor the keyboard would cover -- wants
    // `r` (screen px) in view. What can scroll moves its content so it is, and
    // says so; the rest do nothing, and the caller asks the next item out.
    virtual bool reveal(Rect r, float margin) { (void)r; (void)margin; return false; }

    // Collects the pointer handlers under `p`, topmost first: those of what it
    // holds, then its own. Nothing hidden or disabled takes part. `p` is in the
    // item's own coordinates -- hit_at() is what puts it there.
    virtual void hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out);

    // ---- what to call, rather than what to override ------------------------
    //
    // paint() and hit() are what an item implements; these two are what anything
    // painting or hit-testing an item calls. They are where `opacity` and the
    // transforms are applied, so that every item gets them without a line of
    // its own -- and so that a subtree's clip rectangle is transformed with it.

    void render(const Ctx& c);

private:
    void paint_through_cache(const Ctx& c);   // "Static subtrees" in dil.cpp

public:
    void hit_at(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out);

    // Something outside the tree that its size depends on may have changed --
    // a picture landed. True when it did, and the item is then measured again.
    // Asked only of the items that asked to be (watch_content()).
    virtual bool content_changed() { return false; }

    // Where it puts its children moved since it last arranged them, without
    // anything marking it -- a Flickable a finger dragged. Asked at the start
    // of each pass of the items that asked to be (watch_placement()).
    virtual bool placement_stale() const { return false; }

protected:
    // The intrinsic size, before the common width/height/min/max rules apply.
    virtual Size measure_content(const Ctx& c, Constraints con) = 0;

    // measure() answered with what it worked out before, for `con`, without
    // calling measure_content(). For an item that keeps something from
    // measuring that is read later -- a Text's contentWidth -- to have it
    // match the answer again.
    virtual void measure_reused(const Ctx& c, Constraints con)
    {
        (void)c;
        (void)con;
    }

    // Its own handlers that cover `p`.
    void hit_self(Vec2 p, std::vector<PointerHandler*>& out) const;

    Size cached_{};

    // See resolve_mirror(): this item's mirroring, and what it hands its children.
    bool mirrored_     = false;
    bool pass_mirror_  = false;
    bool pass_inherit_ = false;

private:
    // "Incremental layout" in dil_item.cpp. The last two sizes measure()
    // worked out and what each was asked with, while memo_gen_ is the
    // current layout generation; where the item was last arranged, and
    // whether anything under it has changed since.
    struct MeasureMemo
    {
        Constraints con;
        Size        size;
    };
    Size measure_uncached(const Ctx& c, Constraints con);   // measure(), worked out

    // A clean subtree moved without a new size: whether it may be shifted,
    // and shifting it.
    bool shift_ok_(int depth) const;
    void shift_by_(float dx, float dy, uint32_t gen);
    void forget_placed_(int depth);

    MeasureMemo memo_[2];
    // Where the last whole arrange put its corner: a subtree shifted back
    // there is arranged anew, not left one float step off (review 2026-11-24b).
    Vec2        arranged_at_{};
    uint32_t    memo_gen_      = 0;      // 0: nothing kept
    uint32_t    placed_gen_    = 0;
    Rect        placed_{};
    uint8_t     memo_n_        = 0;
    uint8_t     memo_next_     = 0;
    uint8_t     placed_mirror_ = 0xff;
    bool        arrange_dirty_ = true;
    bool        relayout_self_ = false;   // take_relayout_self()
public:
    // A grab_to_file() of it is waiting for the frame's end (dil_grab.cpp);
    // in what was padding, so no Item grows for it.
    bool        grab_pending_  = false;
    // A handler wrote one of its lengths (wrote_px(), below); beside the flag
    // above, in the same padding.
    bool        wrote_px_      = false;
private:

    // P1: where arrange put it relative to what holds it (a move marks the
    // holder), the stamp seen at the last render and for how many renders
    // running, and the cache it made itself.
    Vec2        paint_rel_{ -1.0e30f, -1.0e30f };
    uint32_t    paint_seen_   = 0;
    uint8_t     paint_clean_  = 0;
    bool        paint_watch_  = false;
    // Fast frames (dil_fast.h): something a running fast animation moves, as
    // the frame being built began. render() notes where its drawing went.
    // Beside the flags above, in what was padding: no Item grows for it.
    bool        fast_target_  = false;
    // How many caches of its own went running without one replay: each
    // makes it wait twice as long before the next (P1, dil.cpp).
    uint8_t     paint_drops_  = 0;
    PaintCache* own_cache_    = nullptr;

    friend void relayout(Item* it);
    friend void rearrange(Item* it);
    friend void repaint(Item* it);
    friend void paint_forget(Item* it);
    friend struct PaintCacheOps;
    friend struct FastOps;
};

// ---- lengths a handler wrote ------------------------------------------------
//
// A length is kept in pixels: a binding works it out again when the display's
// scale changes, but one a handler assigned (`box.width = 200`, a splitter
// put back from the settings) replaced its binding and was left in the pixels
// of the scale it was written at -- on a window dragged to a monitor of another
// DPI everything followed but what handlers had sized (review 2026-11-14).
// Generated code says so after each such write, with the field and the scale
// its pixels are for, and the item brings them to the frame's scale the next
// time it is measured or arranged. The owners are the element written and
// what it is written inside, nearest first: the first that is an Item follows
// the field -- a PathLine's x is its Shape's to bring along. Only float
// fields are followed.
namespace detail {
void note_wrote_px(Item& it, float* field, float scale);
void rescale_wrote_px(Item& it, float scale);
} // namespace detail

template <class Field>
inline void wrote_px(Field*, float)
{
}

template <class Field, class Owner, class... Outer>
inline void wrote_px(Field* field, float scale, Owner& owner, Outer&... outer)
{
    if constexpr (!std::is_same<Field, float>::value)
    {
        (void)field;
        (void)scale;
        (void)owner;
    }
    else if constexpr (std::is_base_of<Item, Owner>::value)
        detail::note_wrote_px(owner, field, scale);
    else
    {
        (void)owner;
        wrote_px(field, scale, outer...);
    }
}

// ---- incremental layout ----------------------------------------------------
//
// A layout pass measures and arranges only what changed since the last one;
// "Incremental layout" in dil_item.cpp says how. What changes an item's size
// says so with relayout(), what moves only its children with rearrange().
// Generated code does both for every property it writes; runtime code does it
// for state of its own -- an editor's text, a picture landing.

// `it`'s size may have changed: it, and everything holding it, are measured
// and arranged again at the next layout pass.
void relayout(Item* it);
// How many relayout() calls since the process started: a frame log's.
unsigned long long relayout_count();

namespace detail {
template <class T, class U, class = void>
struct set_compares : std::false_type {};
template <class T, class U>
struct set_compares<T, U, std::void_t<decltype(static_cast<bool>(std::declval<const T&>() == std::declval<const T&>()))>>
    : std::integral_constant<bool, std::is_convertible<U, T>::value && std::is_move_assignable<T>::value> {};
} // namespace detail

// A binding's value written into a field: false, and nothing written, when it
// is the value already there, so the write's relayout() and repaint are left
// out -- as a property, which says nothing when given the value it has.
// A delegate copy given a new row runs all its bindings again, and most of
// them (a margin, a size, a colour) come out as they were; each relayout()
// had marked the copy, its view and every item up to the root, and the view
// placed all its rows again for it (an app's grid, 2026-10-31). A type with no
// == is always written.
// Whether a getter's value is `v` already: false when the two cannot be
// compared. For a write through a setter (an Image's source), which is always
// made -- the setter may do something with the same value, as an Image trying
// a failed picture again -- and marks the layout only when the value moved.
template <class A, class B>
inline auto same_value(const A& a, const B& b, int) -> decltype(static_cast<bool>(a == b))
{
    return static_cast<bool>(a == b);
}
template <class A, class B>
inline bool same_value(const A&, const B&, long)
{
    return false;
}
template <class A, class B>
inline bool same_value(const A& a, const B& b)
{
    return same_value(a, b, 0);
}

template <class T, class U>
inline bool set_changed(T& slot, U&& v)
{
    if constexpr (detail::set_compares<T, U&&>::value)
    {
        T now = std::forward<U>(v);
        if (static_cast<bool>(slot == now))
            return false;
        slot = std::move(now);
    }
    else
    {
        slot = std::forward<U>(v);
    }
    return true;
}
// A debugging aid, as set_want_probe(): `probe` hears every relayout().
void set_relayout_probe(void (*probe)(void* caller));

// P1: what `it` draws, or anything under it, has changed: every recording
// holding it is made again. Generated code calls it for every property it
// writes that is drawn (dilc's paint marks); relayout() and a move do it too.
void repaint(Item* it);
// Everything at once: a write dilc could not place.
void repaint_all();
// An item going away: its own cache and its watch go with it.
void paint_forget(Item* it);

// For runtime code that rebuilds a container's child list itself (a view
// placing its delegates): a list that differs once it is done marks the
// container (P1). Lives for the rebuild.
struct ChildrenWatch
{
    Item*                     owner;
    const std::vector<Item*>& kids;
    std::vector<Item*>        was;
    ChildrenWatch(Item* o, const std::vector<Item*>& k) : owner(o), kids(k), was(k) {}
    ~ChildrenWatch()
    {
        if (was != kids)
            repaint(owner);
    }
};

// What generated code marks through: the first of the pointers that is an
// Item -- the element written, or what holds it when that is a gradient
// stop, a path element, a transform step.
inline Item* paint_owner(Item* it) { return it; }
inline Item* paint_owner(const void*) { return nullptr; }
// What a paint_sig() is built with.
inline uint64_t paint_mix(uint64_t h, uint64_t v)
{
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h * 0xBF58476D1CE4E5B9ull;
}
// A drawing that may change on any frame with nothing to say so (an app's own
// PaintedItem, a bar fading): never the same signature twice running.
uint64_t paint_sig_volatile();

template <class... T>
inline void repaint_first(T*... xs)
{
    Item* it = nullptr;
    Item* found[] = { paint_owner(xs)... };
    for (Item* f : found)
        if (f)
        {
            it = f;
            break;
        }
    if (it)
        repaint(it);
    else
        repaint_all();
}

// Where `it` puts its children changed, but not its own size: it, and
// everything holding it, are arranged again.
void rearrange(Item* it);

// Everything is measured and arranged again: the scale, a font or the
// density changed.
void relayout_all();

// Off, every pass lays out the whole tree, as DIL did before. On by default.
void set_incremental_layout(bool on);
bool incremental_layout();
// Moved by relayout_all(): what was measured or arranged before is not kept.
uint32_t layout_generation();
// Moves whenever anything is marked to be laid out, arranged or painted again
// (relayout(), rearrange(), repaint(), relayout_all()): unchanged, nothing a
// layout pass would place differently has been asked for since it was read.
uint64_t layout_mark_clock();

// What changes for every item at once, compared by the generated layout()
// at the start of each pass. A component keeps one.
struct LayoutEnv
{
    float    scale       = 0.0f;
    float    px          = 0.0f;
    uint32_t font_gen    = 0;
    unsigned content_rev = 0;
    bool     seen        = false;
};

// The start of a pass: whatever `env` says changed is made to be measured
// again -- everything for the scale or a font, only the items watching it
// for a picture that landed.
void layout_begin(const Ctx& c, LayoutEnv& env);

// Items whose size depends on something outside the tree (an Image's
// picture): content_changed() is asked of each when the content revision
// moves.
void watch_content(Item* it);
void unwatch_content(Item* it);

// Items that move their children on their own between passes (a Flickable):
// placement_stale() is asked of each at the start of a pass, and one that
// says so is arranged again.
void watch_placement(Item* it);
void unwatch_placement(Item* it);

// The check: after each incremental pass the generated layout() lays out
// the whole tree again, and every item the second pass puts somewhere else
// than the first is recorded. The preview's --check-layout and dil::test's
// -layout-check turn it on.
struct LayoutMismatch
{
    const Item* item;
    Rect        incremental;   // where the incremental pass put it
    Rect        full;          // where laying out everything put it
};
void                               set_layout_check(bool on);
bool                               layout_check();
void                               layout_check_begin();
void                               layout_check_end();
const std::vector<LayoutMismatch>& layout_mismatches();
void                               clear_layout_mismatches();

//-----------------------------------------------------------------------------
// Leaf primitives
//-----------------------------------------------------------------------------

// Which of a container's children: all of them, those with a negative z --
// which is drawn below the container's own content, and asks for a pointer
// after the container itself -- or the rest, above it.
enum class ZPass : uint8_t { All, Below, Above };

// A filled, rounded box with an optional border: what a Rectangle is, and what
// a container paints behind its children when it is given a colour.
//
// One class so there is one answer to how such a box is drawn, and so the
// compiler can offer `color`, `radius` and `border` on a layout using the same
// table it already had for Rectangle. A default-constructed Color is fully
// transparent, so a layout that was given none draws nothing at all.
class Panel : public Item
{
public:
    Color color{};
    Color border_color{};
    float radius = 0.0f;
    float border = 0.0f;
    // border.pixelAligned: drawn a whole number of device pixels wide.
    bool  border_aligned = true;

    // Per-corner radii, clockwise from the top left. Less than 0 is "whatever `radius` is",
    // which is what an element that names none of them keeps.
    float radius_tl = -1.0f, radius_tr = -1.0f, radius_br = -1.0f, radius_bl = -1.0f;

    // Per-side border widths, DIL's own. Less than 0 is "whatever `border` is".
    // Drawn as four bars, so a side of its own needs square corners; dilc says
    // so rather than letting it look wrong.
    float border_l = -1.0f, border_t = -1.0f, border_r = -1.0f, border_b = -1.0f;

    // `gradient: Gradient { ... }`, when one is written: it paints instead of
    // `color`.
    GradientDef* gradient = nullptr;

    Corners corners() const
    {
        return Corners(radius_tl >= 0.0f ? radius_tl : radius,
                       radius_tr >= 0.0f ? radius_tr : radius,
                       radius_br >= 0.0f ? radius_br : radius,
                       radius_bl >= 0.0f ? radius_bl : radius);
    }

protected:
    void paint_panel(const Ctx& c) const;

    // The panel and `kids` in paint order: those with a negative z below the
    // panel, the rest above it, all inside the clip when it clips -- and for a
    // pointer, the rest first, then the container itself, then the ones below
    // (the order presses are offered in). `swap` is a positioner's
    // hook, run round each walk of the children.
    void paint_panel_and(const Ctx& c, const std::vector<Item*>& kids, void (*swap)(void*) = nullptr,
                         void* swap_ctx = nullptr);
    // One pass of `kids`, inside the clip when it clips: for an item that draws
    // something of its own (an Image's picture, a Canvas) between the two.
    void paint_kids(const Ctx& c, const std::vector<Item*>& kids, ZPass pass);
    void hit_self_and(const Ctx& c, const std::vector<Item*>& kids, Vec2 p,
                      std::vector<PointerHandler*>& out, void (*swap)(void*) = nullptr, void* swap_ctx = nullptr);
};

// Whether any of `kids` has a negative z: a container that draws something of
// its own draws them first (paint_children(.., ZPass::Below)), then itself,
// then the rest (review 2026-11-02f: a `z: -1` shadow covered its card).
bool any_below(const std::vector<Item*>& kids);

// Paints `kids` lowest z first. Equal z keeps the order they were added in, so
// a screen that never writes a z paints exactly as it is written. A z that is
// NaN counts as 0.
void paint_children(const Ctx& c, const std::vector<Item*>& kids, ZPass pass = ZPass::All);

// Collects the handlers under `p` among `kids`, from the top down: the reverse
// of painting.
void hit_children(const Ctx& c, const std::vector<Item*>& kids, Vec2 p,
                  std::vector<PointerHandler*>& out, ZPass pass = ZPass::All);

// A container that puts each child where the child says: at its own x and y,
// at its own size, painted in z order. It is what `Item` is -- a Panel nothing
// ever gives a colour, so it paints nothing -- and what `Rectangle` is: the same
// thing with a fill, where a Rectangle is an Item that draws.
//
// Its content size is its children's extent: the furthest right and bottom
// edge any of them reaches from its own top-left. With no children that is
// nothing, so a Rectangle with none measures exactly as it always has.
//
// Defined in dil_item.cpp.
class ItemContainer : public Panel
{
public:
    // default: a child may reach outside, as a badge over a corner does.
    bool clip = false;
    bool clips() const override { return clip; }

    // A Popup's contentItem (popup.dil, dialog.dil): with one child alone, its
    // implicit size is the content's even when the child fills it -- 
    // implicitContentWidth/Height -- where any other item leaves an anchored
    // child out of its extent.
    bool popup_content = false;

    std::vector<Item*> children;
    const std::vector<Item*>* child_list() const override { return &children; }

    void add(Item* i) { i->parent = this; children.push_back(i); relayout(this); }

    // Where a child's x and y are measured from, as the last layout placed
    // them: the corner, or a Flickable's content moved by its position.
    virtual Vec2 child_origin() const { return frame.tl(); }

    void arrange(const Ctx& c, Rect final_rect) override;
    void paint(const Ctx& c) override;
    void tick(const Ctx& c) override;
    void hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;

private:
    void place_anchored(const Ctx& c, Item* it, uint32_t pass);
    float line_of(const AnchorRef& r, float scale) const;
};

// ParentChange: moves `it` out of the container holding it and into `to`, at
// `at` in its children (at the end when `at` is past it), and says whether it
// moved. Both are containers that place children by x and y, which dilc checks;
// nothing is allocated beyond what the children vector already holds. Defined
// in dil_item.cpp.
bool move_item(Item* it, ItemContainer* to, int at);

// ParentAnimation's `via`: `it` is held in `via` while `owner` runs, on its way
// to `home`, at `at`. Its x and y stay in home's terms, so the container
// holding it meanwhile adds the difference between the two as it places it.
// transit_end() takes every item `owner` holds home; transit_drop() forgets
// `it`'s trip without moving it; transit_home() says where `it` is going, or
// null when it is not on its way anywhere. Defined in dil_item.cpp; a screen
// with no ParentAnimation never calls any of them.
void           transit_begin(Item* it, ItemContainer* via, ItemContainer* home, int at,
                             const void* owner);
void           transit_end(const void* owner);
void           transit_drop(const Item* it);
// Every trip `owner` holds forgotten, nothing moved: a ParentAnimation going
// away mid-run, with the items it held going with its component.
void           transit_forget(const void* owner);
ItemContainer* transit_home(const Item* it);

// A filled, rounded box, which may hold children placed as an Item places them.
class Rectangle : public ItemContainer
{
};

// A position the runtime wrote itself (a MouseArea dragging its target): the
// next frame lays the screen out again. The generated root compares the
// counter once a frame.
void     request_layout();
uint32_t layout_requests();

// What holds `it` while it runs, as a rectangle: a component root's `parent`
// Empty while nothing does.
inline Rect parent_frame(const Item& it) { return it.parent ? it.parent->frame : Rect{}; }
// A component root's parent: a Popup's or a Dialog's root sits in the
// overlay with no parent of its own, and its parent in the .dil is the element it is
// written in (Component::dil_overlay_parent_) -- `width: parent.width * 0.9`
// on a Dialog read 0 without this.
inline Rect parent_frame(const Item& it, const Item* overlay_parent)
{
    return it.parent ? it.parent->frame : overlay_parent ? overlay_parent->frame : Rect{};
}

// One run of rich text with a look of its own: dil/runtime/dil_rich.h, which
// dilc shares so that markup written as a literal is parsed at build time with
// the same code that parses a built one at run time.
using RichSpan = rich::Run;

// font.capitalization, less SmallCaps: what case the string is shown in.
// `text` keeps what was written; only what is drawn and measured changes.
// SmallCaps leaves the string as it is and draws it so (font::Style::small_caps).
enum class Capitalization : uint8_t { MixedCase, AllUppercase, AllLowercase, Capitalize, SmallCaps };
// Text.style: the glyphs drawn again in style_color -- around the text
// (Outline), one step below it (Raised) or above it (Sunken) -- before the text
// itself. What keeps a label legible over a picture without knowing the picture.
enum class TextStyle : uint8_t { Normal, Outline, Raised, Sunken };

class Text;

// What makes a Text's links tappable: see Text::on_link_activated.
class TextLinkTap final : public PointerHandler
{
public:
    explicit TextLinkTap(Text& t) : PointerHandler(Kind::Tap), t_(t) {}
    void handle_press(const Ctx& c, EventPoint& p) override;
    void handle_release(const Ctx& c, EventPoint& p) override;
    void handle_cancel(const Ctx& c, EventPoint& p) override;
    // The hand over a link; nothing of its own anywhere else in the text.
    int  cursor_at(const Ctx& c, Vec2 at) const override;

private:
    Text&       t_;
    int32_t     point_ = -1;
    std::string link_;
};

class Text : public Item
{
public:
    std::string text;
    Color       color      = Color::rgba(0, 0, 0, 255);   // black
    float       pixel_size = 0.0f;          // 0 = the default size the host set
    bool        wrap       = false;         // the short form of wrapMode: WordWrap
    Align       h_align    = Align::Implicit;
    Align       v_align    = Align::Start;  // where the lines sit in a taller box
    // clip: what reaches past the box -- lines a wrap made taller than
    // the height it was given -- is cut at it.
    bool        clip       = false;

    // ---- faces, wrapping, clamping and elision -------------------------------

    // Empty is the default family. The face is looked up through the registry,
    // so a weight or a slant that was never registered falls back to the
    // nearest one there is; see dil/render/dil_font.h.
    std::string font_family;
    int         font_weight = 0;            // 0 is normal; 700 is bold
    bool        font_italic = false;
    bool        font_bold   = false;        // the short form of weight 700

    // font.strikeout and font.underline: a line through each line of
    // the text, or under it, in its colour. Paint only.
    bool        font_strikeout = false;
    bool        font_underline = false;

    // Written in the app's own files rather than in a control's: an empty
    // family and a zero size then mean the app font (font::set_app_font), as
    // a Text follows the application font. dilc sets it.
    bool        app_font    = false;

    // Markup keeps the case it was written in: its runs are offsets into the
    // string, which a case change may make longer.
    Capitalization capitalization = Capitalization::MixedCase;

    // font.letterSpacing and font.wordSpacing, in pixels (dilc scales
    // them): after every character, and after every space too.
    float letter_spacing = 0.0f;
    float word_spacing   = 0.0f;

    // fontSizeMode: 0 FixedSize, 1 HorizontalFit, 2 VerticalFit, 3 Fit.
    // Fitting draws the text at the largest whole dp size between
    // minimum_pixel_size (pixels, 12 dp unless written) and its own at
    // which it fits the box -- no wider, no taller, or neither, and no lines
    // past maximumLineCount. Its implicit size stays its own size's.
    int   font_size_mode     = 0;
    float minimum_pixel_size = -1.0f;

    // padding: room between the box and the text, inside the box. It
    // adds to what the text measures to, the text wraps and elides in the box
    // less it, and the lines are drawn inset by it. Each side falls back to
    // `padding`.
    float padding        = 0.0f;
    float left_padding   = kUnsetMargin;
    float right_padding  = kUnsetMargin;
    float top_padding    = kUnsetMargin;
    float bottom_padding = kUnsetMargin;
    float pad_left()   const { return left_padding   > kUnsetMargin ? left_padding   : padding; }
    float pad_right()  const { return right_padding  > kUnsetMargin ? right_padding  : padding; }
    float pad_top()    const { return top_padding    > kUnsetMargin ? top_padding    : padding; }
    float pad_bottom() const { return bottom_padding > kUnsetMargin ? bottom_padding : padding; }

    // `style` and `styleColor` (black by default).
    TextStyle text_style  = TextStyle::Normal;
    Color     style_color = Color::rgba(0, 0, 0, 255);

    // `renderType: Text.DilRendering`, written out: drawn from distance-field
    // glyphs (font::Style::sdf), which stay sharp however the text is scaled.
    bool distance_field = false;

    font::Wrap  wrap_mode = font::Wrap::None;
    font::Elide elide     = font::Elide::None;

    // 0 is no limit. A text with more lines than this shows this many, and
    // `elide` decides what the last one ends with.
    int maximum_line_count = 0;

    // Break words with a hyphen where the language's patterns say (HYPHENATION in
    // the app's build, dil/render/dil_hyphen.h); `hyphenation_language` names one
    // ("de"), else the active language. Soft hyphens work without either.
    bool        hyphenation = false;
    std::string hyphenation_language;

    // lineHeight: a multiple of the font's line height, or an absolute
    // number of dp when `line_height_fixed`.
    float line_height       = 1.0f;
    bool  line_height_fixed = false;

    // linkColor: what a link in markup or Markdown (`<a href>`) is drawn
    // in, unless the markup gives it a colour of its own.
    Color link_color = Color::rgba(0, 0, 255, 255);   // #0000ff

    // ---- what it came to, read back ----------------------------------------
    //
    // From the last time it was measured or painted, which is what
    // contentWidth, contentHeight, lineCount and truncated report.
    float content_width() const  { return shown().w; }
    float content_height() const { return shown().h; }
    int   line_count() const     { return (int)shown().lines.size(); }
    bool  truncated() const      { return shown().truncated; }

    // The face and size this text draws with, which TextMetrics reads too.
    // `scale` is the frame's, which an absolute lineHeight is in dp against.
    font::Style style(float scale = 1.0f) const;
    // The same at `px` pixels rather than the size it is drawn at.
    font::Style style_at(float scale, float px) const;

    // The plain string and the runs over it, for text written as markup: from
    // dilc when it was a literal, from RichText's parser when it was not.
    // Passing no runs puts the element back to plain text.
    void set_rich(const std::string& plain, const RichSpan* spans, int count);

    // The addresses of its `<a href>` links, which a run's `link` indexes:
    // dilc adds a literal's after set_rich() (which forgets the last ones);
    // RichText and MarkdownText add what their parse found.
    void add_link(const std::string& address) { links_.push_back(address); }
    const std::vector<std::string>& links() const { return links_; }

    // linkAt(x, y): the address of the link drawn at (x, y) -- dp, from
    // the element's corner -- as it was last painted; empty on none.
    std::string link_at(float x, float y) const;

    // linkActivated(link): a tap on a link says which. Set by the
    // generated code for `onLinkActivated`; a Text without it takes no taps.
    void (*on_link_activated)(void*, const std::string&) = nullptr;
    void* link_activated_ctx = nullptr;

    Text()
    {
        w_mode = SizeMode::Content;
        h_mode = SizeMode::Content;
    }

    void paint(const Ctx& c) override;
    void paint_text(const Ctx& c);
    // The link under a point in screen pixels, as an event carries it.
    std::string link_at_px(Vec2 p) const;
    float baseline() const override;

    // implicitHeight is the height at the width the text has: a wrapping
    // text laid out at 200 dp reports the lines that come of it. The width stays
    // the natural one, or nothing that is as wide as its text could ever grow.
    Size implicit_size(const Ctx& c) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;

    // A RichText's or MarkdownText's: `text` parsed into the plain text and
    // runs when it changed. Called before anything is measured or painted, so
    // the layout of a frame is that of the text the frame has -- parsed only
    // in tick(), which runs after layout, the size lagged one change behind.
    virtual void refresh_markup() {}

    // contentWidth and lineCount read what was measured last: measured again,
    // which finds the lines it already has for that width and lays out nothing.
    void measure_reused(const Ctx& c, Constraints con) override { measure_content(c, con); }

private:
    float font_px() const;
    font::Wrap effective_wrap() const
    {
        return wrap_mode != font::Wrap::None ? wrap_mode
                                             : (wrap ? font::Wrap::Word : font::Wrap::None);
    }

    // The last layouts, so that contentWidth and the rest have an answer between
    // frames: what measuring asked for (0) and what painting asked for (1),
    // which differ when the text is elided, each with what it was made from.
    // One is made again only when that changed; `last_` is the one
    // made or used most recently, which is what a reader sees.
    struct Laid
    {
        font::Layout lay;
        std::string  body;
        font::Style  st;
        float        wrap_w    = 0.0f;
        font::Wrap   wrap      = font::Wrap::None;
        font::Elide  elide     = font::Elide::None;
        int          max_lines = 0;
        int          weight    = 0;
        uint32_t     rich_gen  = 0;
        uint32_t     link_col  = 0;
        uint32_t     lang_ver  = 0;      // i18n::version() it was made in
        std::string  hyph_lang;
        bool         valid     = false;
        uint32_t     rev       = 0;      // a new number every time it is made
    };
    mutable Laid laid_[2];
    mutable int  last_ = 0;
    // Slot 2, made the first time it is wanted: a wrapping text measured with
    // no width to wrap at -- what a row asks first, to learn how wide the text
    // would like to be, before it asks again at the width it can give. With
    // one measuring slot the two asks took turns in it, and a row laid out
    // again measured its clean, wrapping label four times, each a whole layout
    // of the paragraph (review 2026-12-11 A11). A text that does not wrap
    // never has one.
    mutable std::unique_ptr<Laid> laid_wide_;
    Laid& slot_(int i) const
    {
        if (i != 2)
            return laid_[i];
        if (!laid_wide_)
            laid_wide_.reset(new Laid());
        return *laid_wide_;
    }

    // The layout contentWidth, lineCount and truncated report: the painted
    // one while it is of the text as it now is, whichever was laid last.
    // Measuring lays the text out unelided -- that is what it asks for -- so
    // read from "the last one made", a Text that was measured again and not
    // painted (anything reading its implicitWidth, a layout pass over a
    // subtree whose painting is replayed) said it was not truncated and as
    // wide as the whole string while it stood elided on screen (review
    // 2026-11-11g). Before it has been painted, or once the text or its font
    // changed, the measured one is all there is.
    const font::Layout& shown() const
    {
        const Laid& m = slot_(last_ == 2 ? 2 : 0);   // the one measuring made last
        const Laid& p = laid_[1];
        if (p.valid && (last_ == 1 || (m.valid && m.body == p.body && m.rich_gen == p.rich_gen &&
                                       m.weight == p.weight && m.max_lines == p.max_lines &&
                                       m.st.face == p.st.face && m.st.px == p.st.px &&
                                       m.st.letter_spacing == p.st.letter_spacing &&
                                       m.st.word_spacing == p.st.word_spacing)))
            return p.lay;
        return slot_(last_).lay;
    }

    // fontSizeMode: the size it was fitted to, and what that was worked out
    // from; 0 when it is drawn at its own.
    struct Fit
    {
        std::string body;
        float       box = -1.0f, box_h = -1.0f, px = 0.0f, min_px = 0.0f, scale = 0.0f;
        int         mode = 0, max_lines = 0, wrap = 0, elide = 0;
        float       out  = 0.0f;
        // What it was measured in: another face, spacing or run changes what fits.
        font::Style st;
        uint32_t    rich_gen = 0, font_gen = 0, lang_ver = 0;
    };
    mutable Fit fit_;
    float fit_px(const Ctx& c, const std::string& body_, float box, float box_h, font::Wrap w) const;

    // What paint_text() drew, kept (P5): replayed while everything it was
    // drawn from holds -- the layout (its rev), the colours and styles, the
    // opacity, the atlas, and the sub-pixel phase it landed at (text snaps to
    // whole device pixels, so the same phase is the same drawing moved by
    // whole pixels).
    struct Quads
    {
        DrawRecording rec;
        bool          valid = false;
        uint32_t      rev = 0, col = 0, style_col = 0, epoch = 0, font_gen = 0;
        float         fx = 0.0f, fy = 0.0f, opacity = 0.0f, box = 0.0f, px = 0.0f, scale = 0.0f;
        int           align = 0;
        uint8_t       flags = 0;
    };
    Quads quads_;
    // What paint_text() draws, at that place: the ghosts of a styled text,
    // the text, its lines.
    void draw_text(const Ctx& c, const font::Style& s, const font::Layout& lay, float left, float top, float box,
                   int align);

    const font::Layout& laid(int slot, const font::Style& s, const std::string& body_, float wrap_w,
                             font::Wrap w, font::Elide e) const;

    // The face select() gave for font_family, the weight and the slant, until
    // any of those or the registry changes.
    mutable font::Selected sel_;
    mutable std::string    sel_family_;
    mutable int            sel_weight_  = -1;
    mutable bool           sel_italic_  = false;
    mutable uint32_t       sel_gen_     = 0;
    mutable bool           sel_valid_   = false;

protected:
    // What is actually laid out: `text`, or the plain string markup came to,
    // or `text` in the case capitalization asks for.
    const std::string& body() const
    {
        if (rich_)
            return plain_;
        return capitalization == Capitalization::MixedCase ? text : cased();
    }
    const std::string& cased() const;   // dil.cpp

    // Made when a Text first asks for another case, so the rest pay a pointer.
    struct Cased
    {
        std::string    from;
        std::string    to;
        Capitalization mode = Capitalization::MixedCase;
    };
    mutable std::unique_ptr<Cased> cased_;

    // The runs, in the form the font system wants. Built from rich_spans_ once
    // per layout, into a vector that keeps its room.
    void build_spans(const font::Style& base) const;

    std::vector<std::string> links_;

    std::unique_ptr<TextLinkTap> link_tap_;   // once on_link_activated is set

    // Where paint() last put the text, for link_at(): the origin and box in
    // px, the alignment, and the frame's px per dp.
    mutable float paint_left_  = 0.0f;
    mutable float paint_top_   = 0.0f;
    mutable float paint_box_   = 0.0f;
    mutable int   paint_align_ = 0;
    mutable float paint_scale_ = 1.0f;

    bool                  rich_ = false;
    uint32_t              rich_gen_ = 0;   // bumped by set_rich: the runs may differ
    std::string           plain_;
    std::vector<RichSpan> rich_spans_;
    mutable std::vector<font::Span> fspans_;
};

// A Text whose markup is worked out while it runs, rather than by dilc. Its own
// translation unit (dil_rich.cpp), so a screen with only literal markup links
// no parser.
class RichText : public Text
{
public:
    void tick(const Ctx& c) override;

protected:
    void refresh_markup() override;

private:
    std::string parsed_from_;
};

// A Text whose `text` is Markdown (textFormat: Text.MarkdownText), turned into
// the markup subset (rich::markdown_to_markup) and parsed as it changes. Its
// own translation unit, dil_markdown.cpp, like RichText's; a Markdown literal
// is converted by dilc and needs neither.
class MarkdownText : public Text
{
public:
    void tick(const Ctx& c) override;

protected:
    void refresh_markup() override;

private:
    std::string parsed_from_;
};

//-----------------------------------------------------------------------------
// Pictures
//-----------------------------------------------------------------------------

// How an image fills the box layout gave it -- fillMode.
enum class FillMode : uint8_t
{
    Stretch,             // the whole box, aspect ratio and all
    PreserveAspectFit,   // as large as fits, the rest of the box left empty
    PreserveAspectCrop,  // as large as covers, the overflow clipped away
    Tile,                // repeated at its own size
    TileVertically,      // stretched across, repeated down
    TileHorizontally,    // repeated across, stretched down
    Pad,                 // its own size, placed and clipped
};

// What a picture is doing, in the order of its values, which is what a screen reads back.
enum class ImageStatus : uint8_t { Null = 0, Ready = 1, Loading = 2, Error = 3 };

// The pixels behind an Image, and the texture they were uploaded into. Opaque:
// it lives in dil_image.cpp, which is the only translation unit that decodes or
// uploads, and is shared by every Image naming the same source.
struct ImageData;
struct FramePlayer;  // an AnimatedImage's reader and texture, also dil_image.cpp's
struct VectorIcon;   // dil_vicon.h

// A C++ provider, for `source: "image://name/id"`: given the part after the
// name, it fills in RGBA and a size. Returning false is an error the Image
// reports like any other. Registered once, before any screen asks.
using ImageProvider = bool (*)(const char* id, std::vector<uint8_t>& rgba,
                               int& width, int& height);
void add_image_provider(const char* name, ImageProvider fn);

// The same, for a provider that has the picture as a file holds it -- the bytes
// of a PNG, a JPEG or a GIF, out of an archive or a database or a download -- and
// would rather not decode it: DIL does, on the worker thread when the Image is
// `asynchronous`, and shrunk while it is decoded when the Image has a
// `sourceSize`, which a provider's own full-size RGBA cannot be. `image://name/id`
// names either kind; a name has one provider, and registering it again replaces
// it. What is handed over may be freed as soon as this returns.
//
// Either kind of provider is called on the worker thread for an `asynchronous`
// Image, and on the UI thread otherwise: it has to be safe to call from either.
using ImageBytesProvider = bool (*)(const char* id, std::vector<uint8_t>& bytes);
void add_image_bytes_provider(const char* name, ImageBytesProvider fn);

// Pictures from the web: an Image whose source is an http:// or https:// URL
// has its bytes fetched by this, on a decode worker (such a picture is always
// asynchronous), and decoded as a file's are. dil::net installs it --
// dil::net::enable_image_urls() -- so the runtime needs no network of its own.
// Without one, a URL source is an Error that says so. True with the body;
// false with `error` saying why.
using ImageUrlFetcher = bool (*)(const std::string& url, std::vector<uint8_t>& bytes, std::string& error);
#if defined(DIL_TEST_HOOKS)
// For a harness: returns once no picture is waiting to be decoded or being
// decoded, so that the frame a background load lands on does not depend on
// how fast the machine was.
void test_wait_for_decodes();
#endif
void set_image_url_fetcher(ImageUrlFetcher fn);

// The same, for a provider that makes the picture at whatever size it is asked
// for -- a PDF page rendered at the width it is shown at -- rather than having
// one size to hand over (an asynchronous provider is told the
// Image's `sourceSize`). `want_w`/`want_h` are the Image's `sourceSize` in
// pixels, 0 on an axis it does not set; what comes back is used at the size it
// comes back, never shrunk. Each size asked for is a picture of its own in the
// cache, under the same budget; a size shown before comes back without asking.
using ImageSizedProvider = bool (*)(const char* id, int want_w, int want_h,
                                    std::vector<uint8_t>& rgba, int& width, int& height);
void add_image_sized_provider(const char* name, ImageSizedProvider fn);

// Any still picture DIL reads -- PNG, JPEG, a GIF's first frame, and WebP, AVIF
// or HEIC when the app's dil_app() asks for them -- told apart by its first
// bytes, as an Image's source is. Shrunk by halves toward `max_w` x `max_h`
// (0: that side unasked; a JPEG while it is decoded), so it can come out up to
// twice the size asked. For a module with a file of its own to show
// (dil::media's desktop library). Safe on any thread.
bool decode_image_bytes(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba, int& w, int& h,
                        std::string& error, int max_w = 0, int max_h = 0);

// Pictures found while running -- a file at an absolute path or a `file://` URL,
// or a provider's -- are kept only while they are shown and, after that, while
// their decoded pixels (4 bytes a pixel, whatever the file's own size) add up to
// no more than a budget, least recently shown first out. 64 MB by default. A
// picture that is being shown is never dropped, so a screen with more on it than
// the budget holds goes over it. Nothing that shipped with the app -- its assets,
// what dilc embedded -- is counted or dropped. The graphics memory a picture uses
// is about as much again, and goes when it does. Call from the UI thread.
void   set_image_cache_budget(size_t bytes);
size_t image_cache_budget();
size_t image_cache_bytes();      // pixels of the pictures that can be dropped
int    image_cache_pictures();   // every picture the cache holds, of every kind

// Whether `img` is an Image that has not been destroyed: for what keeps an
// element's address past its own lifetime -- a Canvas's drawImage(item) and
// createPattern(item), replayed every frame until the canvas is cleared. A
// new Image at a freed one's address reads as alive. dil_image.cpp.
void image_born(const Image* img);
void image_died(const Image* img);
bool image_alive(const Image* img);

// Image is an Item, and holds children as one does: a badge over a
// thumbnail, a label over a photo. Its size is still the picture's.
class Image : public ItemContainer
{
public:
    Image()
    {
        image_born(this);
        w_mode = SizeMode::Content;
        h_mode = SizeMode::Content;
        watch_content(this);   // a picture landing changes what it measures to
        watch_paint();         // ...and what it draws: its texture is uploaded as it paints
    }
    ~Image() override;
    uint64_t paint_sig() const override;

    bool content_changed() override;

    // Drawn multiplied by this colour, which is what tints an icon. Fully
    // transparent means untinted, so a picture keeps its own colours.
    Color tint{ 0u };
    uint32_t tint_u32() const { return (tint.u32() & 0xFF000000u) ? tint.u32() : 0xFFFFFFFFu; }

    void embed_rgba(const char* key, const uint8_t* rgba, int width, int height);
    void embed_png(const char* key, const uint8_t* png, size_t size);
    void set_png(const char* key, const uint8_t* png, size_t size);

    // A vector icon dilc compiled (dil/runtime/dil_vicon.h): drawn as paths at
    // whatever size this is, and tinted like a picture. A source that names one
    // -- `icons/add.svg`, found by the name it was compiled under -- gets the
    // same.
    void set_vector(const VectorIcon* icon, const char* name);

    // Reloads only when the path actually changes, so a binding that recomputes
    // the same string every frame costs a string compare.
    void set_source(const std::string& path);
    void set_source(const ImageSource& s) { set_source(s.source); }

    const std::string& source() const { return source_; }

    // ---- how the picture fills its box --------------------------------------

    FillMode fill_mode = FillMode::Stretch;
    Align    h_align   = Align::Center;   // where it sits when it does not fill
    Align    v_align   = Align::Center;
    // `mirror`. Not called mirror: Item's own `mirror` is LayoutMirroring.enabled,
    // and with one name for both `LayoutMirroring.enabled` written on an Image
    // turned its picture over instead (review 2026-11-16).
    bool     mirror_h  = false;
    bool     mirror_v  = false;   // mirrorVertically: turned upside down

    // sourceClipRect: only this part of the picture, in its pixels (after
    // sourceSize), as if it were the whole of it -- size, fill and alignment
    // all go by it. Cut as it is drawn; the picture is kept whole. Empty: all.
    Rect source_clip{};

    // Decode no larger than this, in dp. A photo far bigger than the box it is
    // shown in costs the memory of what it was, not of what is seen, unless it
    // is told otherwise. 0 on an axis means "as large as it is" on that axis:
    // `source_w = 200` alone is "at least 200 wide, whatever the height".
    // What comes out is the smallest of 1/1, 1/2, 1/4 and 1/8 (further, for a PNG)
    // that is still at least that size -- never smaller than asked.
    float source_w = 0.0f, source_h = 0.0f;

    // Decode on a worker thread, so a large picture does not cost a frame.
    // The Image shows nothing until it is ready, and `status` says so.
    bool asynchronous = false;

    // `smooth` and `mipmap`: unfiltered, or filtered
    // through mipmaps. `mipmapper` is set by dilc where a screen writes
    // `mipmap`, so only then is the mipmapping linked.
    bool smooth = true;
    bool mipmap = false;
    bool (*mipmapper)(TextureId) = nullptr;

    // What it is doing, and what it came to. Sizes are in dp.
    int   status() const;
    float natural_width() const;
    float natural_height() const;
    float painted_width() const  { return painted_w_; }
    float painted_height() const { return painted_h_; }

    // Its pixel size, or 0x0 if nothing has loaded. Measured in image pixels,
    // not dp.
    Size pixel_size() const;

    // The part of it that is shown, in its pixels: source_clip inside the
    // picture, or all of it.
    Rect shown_px() const;

    void tick(const Ctx& c) override;
    void paint(const Ctx& c) override;
    Image* as_image() override { return this; }

protected:
    Size measure_content(const Ctx& c, Constraints con) override;
    void paint_picture(const Ctx& c);
    // `tex` drawn as the picture: the sampler `smooth` and `mipmap` ask for
    // (mipmaps only when `mipmaps`), fillMode's tiles, the tint. What
    // AnimatedImage draws its frame with too.
    void paint_texture(const Ctx& c, TextureId tex, bool mipmaps);

    // Takes a decode the worker has finished. tick() does it for an Image on
    // screen; status() does it too, so an Image kept hidden until it is Ready
    // -- `visible: status == Image.Ready`, which is never ticked -- still gets
    // there, as an Image loads whether or not it is visible.
    void collect() const;

    // Where the picture goes inside the frame, and which part of it is shown.
    // Both in the frame's coordinates; `uv` is 0..1 of the texture.
    struct Placed
    {
        Rect box;
        Vec2 uv0{ 0.0f, 0.0f }, uv1{ 1.0f, 1.0f };
        bool clip = false;
    };
    Placed place(const Ctx& c) const;

    void paint_vector(const Ctx& c);

public:
    // The texture to draw this frame, uploading or re-uploading as needed
    // (also what a ShaderEffect samples it through).
    TextureId ready_texture(const Ctx& c);

protected:

    // Whether every frame of an animation is wanted, or only the first. An
    // Image shows a still; an AnimatedImage plays it.
    virtual bool wants_frames() const;

    // Reads and decodes what `source` names, if that has not happened yet.
    //
    // Deferred rather than done inside set_source() because a screen writes its
    // properties in the order they are written in the file: `sourceSize` after
    // `source` would otherwise arrive after the picture had already been
    // decoded at its full size. By the time anything asks how big the picture
    // is -- measuring, painting -- every property for the frame is in.
    void ensure_loaded() const;

    // Points `data_` at a picture, or at none, and keeps the picture's count of
    // the Images showing it: pictures found while running are dropped when
    // nobody shows them and the cache is over its budget.
    void bind_data(ImageData* t) const;
    mutable Size measured_px_{ -1.0f, -1.0f };   // pixel_size() when last measured

    mutable ImageData* data_    = nullptr;
    mutable bool        pending_ = false;   // what is named has not been looked at yet
    std::string         source_;

    // The `sourceSize` the picture was decoded at. A change after that decodes
    // it again, as Image does: an Image whose width a layout settles
    // after its first frame (sourceSize bound to that width) would otherwise
    // keep the tiny picture it was first asked for.
    mutable int loaded_mw_ = -1, loaded_mh_ = -1;

    // Set instead of `data_` when the source is a vector icon; and what the
    // painter keeps between frames.
    mutable const VectorIcon* vector_ = nullptr;
    std::shared_ptr<void>     vector_cache_;
    float               painted_w_ = 0.0f, painted_h_ = 0.0f;
    TextureId           mipped_     = 0;    // the texture make_mipmapped() was run on
    int                 mipped_gen_ = -1;   // in which gpu::generation()
    uint32_t            mipped_ver_ = 0;    // and at which texture_version(): a name given again is a new texture

    // What a literal source left here: dilc read the file at build time and put
    // its bytes, or its pixels, in the binary. Kept rather than decoded on the
    // spot for the same reason a path is -- `sourceSize` is written after
    // `source`, and it has to be in before anything is decoded.
    const uint8_t* embed_       = nullptr;
    size_t         embed_len_   = 0;
    std::string    embed_key_;
    int            embed_w_     = 0, embed_h_ = 0;   // set when the bytes are RGBA
};

// A picture drawn as nine pieces: the four corners at their own size, the four
// edges stretched or repeated along their side, and the middle filling what is
// left. BorderImage, and what a resizable button or panel is drawn with.
class BorderImage : public Image
{
public:
    // The inset of each slice, in the *picture's* pixels.
    float border_l = 0.0f, border_t = 0.0f, border_r = 0.0f, border_b = 0.0f;

    // Round: repeated, each copy shrunk so a whole number of them fills the
    // side (BorderImage.Round).
    enum class TileMode : uint8_t { Stretch, Repeat, Round };
    TileMode h_tile = TileMode::Stretch;
    TileMode v_tile = TileMode::Stretch;

    void paint(const Ctx& c) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;
};

// A GIF -- or an animated WebP or AVIF, in an app that asked for them -- played.
// The frames are read one at a time, a frame ahead of the one shown, on the
// decode workers: an animation costs a canvas and a texture, not all of its
// frames. Setting `current_frame` backwards replays from the first frame to
// get there, which is what composing frames means.
class AnimatedImage : public Image
{
public:
    ~AnimatedImage() override;

    bool playing = true;
    bool paused  = false;

    int  frame_count() const;
    int  current_frame() const { return frame_; }
    void set_current_frame(int i);

    void tick(const Ctx& c) override;
    void paint(const Ctx& c) override;
    uint64_t paint_sig() const override;

protected:
    bool wants_frames() const override;

private:
    int    frame_ = 0;
    double due_   = -1.0;   // when the frame showing now runs out
    std::shared_ptr<FramePlayer> player_;
};

// Turns an image source into bytes -- an asset inside the APK on Android, a
// file under the preview's asset root on a desktop. Defined by the platform
// glue in dil/support, and called only from dil_image.cpp, so a screen with no
// Image links neither the loader nor the decoder.
bool read_asset(const char* path, std::vector<uint8_t>& out);

// An asset's bytes, kept for the life of the process without a copy: on
// Android the APK entry itself, mapped (a stored entry is not inflated at
// all), and on a desktop the file read once into memory that is never freed.
// What a bundled font is read from. False when there is no such asset.
bool map_asset(const char* path, const void** data, size_t* size);

// The fonts an app bundled with `FONTS` in dil_android_app(): the build packs
// each one as `asset` (fonts/<file name>) and generates a table that hands them
// here from a static initialiser. The host registers them before the first
// frame -- load_bundled_fonts(), after its own default face is up -- so a
// screen, and font::set_app_font() in main.cpp, can name them at once, with no
// FontLoader.
//
// Each is registered under `family` when the build gave one
// (`FONTS fonts/x.otf=Icons`), else under the family the file calls itself
// (font::typographic_family), at the weight and slant its OS/2 table gives.
// On a desktop `file` -- where the font is on the machine that built it -- is
// tried first, so the preview needs nothing packed.
struct BundledFont
{
    const char* asset;
    const char* file;
    const char* family;   // "" for the file's own
};
void add_bundled_fonts(const BundledFont* fonts, int count);
// Registers what has been added since the last call; cheap when nothing has.
void load_bundled_fonts();

// Bumped whenever the graphics context goes away and every texture with it --
// on Android, the window being torn down. An Image notices and uploads again.
// It lives in dil.cpp so that a host can call it without linking any of the
// image machinery.
void graphics_lost();
int  graphics_generation();

//-----------------------------------------------------------------------------
// Containers
//-----------------------------------------------------------------------------

// One implementation for both directions. Everything below is written in terms
// of a main axis and a cross axis, so VerticalLayout and HorizontalLayout differ
// only by which is which.
class BoxLayout : public Panel
{
public:
    Axis  axis    = Axis::Vertical;
    float spacing = 0.0f;
    float padding = 0.0f;
    float left_padding   = kUnsetMargin;   // each falls back to `padding`
    float right_padding  = kUnsetMargin;
    float top_padding    = kUnsetMargin;
    float bottom_padding = kUnsetMargin;
    // layouts clip nothing: what reaches past the box is painted (a
    // TextField's floating label rides above its top edge). A layout written
    // `clip: true` cuts at its edges, as any Item does.
    bool  clip    = false;
    bool clips() const override { return clip; }
    bool  right_to_left = false;   // layoutDirection: Dil.RightToLeft

    float pad_left()   const { return left_padding   > kUnsetMargin ? left_padding   : padding; }
    float pad_right()  const { return right_padding  > kUnsetMargin ? right_padding  : padding; }
    float pad_top()    const { return top_padding    > kUnsetMargin ? top_padding    : padding; }
    float pad_bottom() const { return bottom_padding > kUnsetMargin ? bottom_padding : padding; }

    std::vector<Item*> children;
    const std::vector<Item*>* child_list() const override { return &children; }

    void add(Item* i)
    {
        i->parent = this;
        children.push_back(i);
        if (order_fn)
            order_due = true;
        relayout(this);
    }

    // The order the children are laid out, painted, hit and tabbed through in,
    // as the app wants it rather than as they were written (an app's bar, whose
    // buttons the user arranges). `order_fn` is handed the children and puts
    // them in order in place; it is run again before the next measure or
    // arrange every time the children change -- a Repeater whose model
    // changes builds the layout's children again in the written order -- and
    // when the app calls reorder() because what it wants changed. Unset, a
    // layout pays one test of a bool.
    void (*order_fn)(void* ctx, std::vector<Item*>& kids) = nullptr;
    void* order_ctx = nullptr;
    bool  order_due = false;
    void  reorder()
    {
        if (!order_fn)
            return;
        order_due = true;
        relayout(this);
        // A component lays out only when something asked: the change is
        // native, so no binding of it did.
        request_layout();
    }
    void apply_order_()
    {
        order_due = false;
        if (order_fn)
            order_fn(order_ctx, children);
    }

    // Children the row does not lay out for now, whatever their `visible`
    // says (an EditableToolBar's, dil_toolbar.h): `drawn` false is taken out
    // -- not laid out, painted, hit or tabbed to (a piece gone into ⋯) --
    // and true is floated: drawn and hit where `fit_fn` puts it (the end
    // buttons pinned over the pieces while they are arranged). Empty, a
    // layout pays one test of an empty vector.
    struct Aside
    {
        const Item* item  = nullptr;
        bool        drawn = false;
    };
    std::vector<Aside> aside;
    // Asked at the start of arrange() (phase 0: `content` is the room inside
    // the padding; it may fill `aside`) and at its end (phase 1: it places
    // what it floated, with arrange_to()). Unset, one test of a pointer.
    void (*fit_fn)(void* ctx, const Ctx& c, BoxLayout& self, Rect content, int phase) = nullptr;
    void* fit_ctx = nullptr;
    // `aside` is sorted by item (arrange() sorts it after phase 0), so this is
    // a binary search: paint and hit ask it of every child each frame.
    const Aside* aside_of(const Item* it) const
    {
        size_t lo = 0, hi = aside.size();
        while (lo < hi)
        {
            const size_t mid = lo + (hi - lo) / 2;
            if ((uintptr_t)aside[mid].item < (uintptr_t)it)
                lo = mid + 1;
            else
                hi = mid;
        }
        return lo < aside.size() && aside[lo].item == it ? &aside[lo] : nullptr;
    }
    void sort_aside_();
    bool shows(const Item* child) const override
    {
        if (aside.empty())
            return true;
        const Aside* a = aside_of(child);
        return !a || a->drawn;
    }
    // Laid out by the row: shown, and neither taken out nor floated.
    bool placed_(const Item* it) const { return it->laid_out() && (aside.empty() || !aside_of(it)); }
    // What paint() and hit() go through while some are taken out.
    const std::vector<Item*>& shown_kids_();
    std::vector<Item*>        shown_;

    // A pager's row (a SwipeView's, dil_nav.cpp): every child is this long
    // along the axis and fills across it, whatever it says for itself. Below 0,
    // an ordinary row. Held at each measure and arrange rather than written
    // once: a page that is a component with a size of its own (a ComboBox, a
    // card `width: big ? 200 : 100`) writes that size again whenever its
    // binding's value changes, after the pager has, and was then that wide
    // for good, with every page after it out of place (review 2026-11-14d).
    float page_len = -1.0f;

    void arrange(const Ctx& c, Rect final_rect) override;
    void paint(const Ctx& c) override;
    void tick(const Ctx& c) override;
    void hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out) override;

    // A column's implicit height at the width it was last given, as a wrapping
    // Text's is: what holds one by its implicit height -- a Pane, whose column
    // fills it -- is as tall as the wrapped lines in it.
    Size implicit_size(const Ctx& c) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;

private:
    void hold_pages_();   // page_len

    // One shown child's size along the main axis while room is shared out.
    struct Share
    {
        float size = 0.0f, min = 0.0f, max = kUnbounded;
        float weight   = 0.0f;    // its share of room to spare: stretch, or 1 for fill
        bool  shrinks  = false;   // gives room back when there is too little: fill
        bool  attached = false;   // wrote Layout.*, so layout rules share its excess
        bool  full     = false;   // reached its maximum
        bool  cell     = false;   // Layout.alignment along the line: keeps room past max
        int   factor   = -1;      // Layout.*StretchFactor along the line; < 0 not given
        float margin   = 0.0f;    // its Layout margins along the line
    };
    std::vector<Share> shares_;
    // Room to spare shared by stretch factors; false (and
    // nothing changed) where stretch factors do not apply -- more room
    // than every child's maximum together.
    bool share_by_stretch(float slack, float& unused);
};

class VerticalLayout : public BoxLayout
{
public:
    VerticalLayout()
    {
        axis   = Axis::Vertical;
        h_mode = SizeMode::Content;
    }
};

class HorizontalLayout : public BoxLayout
{
public:
    HorizontalLayout()
    {
        axis   = Axis::Horizontal;
        h_mode = SizeMode::Content;
    }
};

// Row-major grid with column and row spans.
//
// Columns start at their content width and are scaled down together if that is
// too wide. Leftover width goes to columns holding a child with stretch > 0, or
// is shared evenly when there are none. Rows are sized to their content.
class GridLayout : public Panel
{
public:
    int   columns      = 1;
    float spacing      = 0.0f;   // between columns
    float row_spacing  = -1.0f;  // between rows; < 0 means "same as spacing"
    float padding      = 0.0f;
    bool  clip         = false;  // a layout clips nothing unless told to
    bool clips() const override { return clip; }
    bool  right_to_left = false;   // layoutDirection: Dil.RightToLeft
    bool  uniform       = false;   // uniformCellSizes: every cell as big as the biggest

    std::vector<Item*> children;
    const std::vector<Item*>* child_list() const override { return &children; }

    GridLayout() { h_mode = SizeMode::Content; }

    void add(Item* i) { i->parent = this; children.push_back(i); relayout(this); }

    void arrange(const Ctx& c, Rect final_rect) override;
    void paint(const Ctx& c) override;
    void tick(const Ctx& c) override;
    void hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;

private:
    // Resolved track geometry, shared between measure and arrange.
    struct Track { float pos = 0.0f, size = 0.0f; };
    struct Cell  { int col = -1, row = -1, span_c = 1, span_r = 1; };

    void solve(const Ctx& c, float avail_w);
    static float extent(const std::vector<Track>& t, int first, int span, float gap);

    std::vector<Track> cols_;
    std::vector<Track> rows_;
    std::vector<Cell>  cells_;
    float              content_w_ = 0.0f;
    float              content_h_ = 0.0f;
};

//-----------------------------------------------------------------------------
// Positioners
//-----------------------------------------------------------------------------
//
// Row, Column, Flow and Grid. Unlike a layout they never stretch a child
// or share out room: each child keeps the size it measures to, and the
// positioner only decides where it goes. They do not clip unless told to, and
// they are as big as what they hold unless given a size.

class Positioner;

// What a positioner with `add`, `move` or `populate` transitions
// asks as it places its children -- where each is shown while it slides, and
// what it looks like meanwhile. dil::ViewTransitioner (dil_view_transition.h)
// is the one there is; a positioner without transitions holds none and links
// none of it.
class PositionerHook
{
public:
    virtual ~PositionerHook() {}

    // Before placing, with the positioner's frame already set: which children
    // are new since the last time.
    virtual void scan(const Ctx& c, const Positioner& p) = 0;

    // Child `index`, laid out at `at` from the positioner's corner, px: where
    // it is shown instead.
    virtual Vec2 place(Item* it, int index, Vec2 at) = 0;

    // After placing: forgets the children it was not given.
    virtual void done() = 0;

    // Swaps the opacity, scale and rotation of every child it is moving with
    // the values it is moving them through; a second call puts them back.
    // Painting and taps happen between the two.
    virtual void swap() = 0;
};

class Positioner : public Panel
{
public:
    float spacing        = 0.0f;
    float padding        = 0.0f;
    float left_padding   = kUnsetMargin;   // each falls back to `padding`
    float right_padding  = kUnsetMargin;
    float top_padding    = kUnsetMargin;
    float bottom_padding = kUnsetMargin;
    bool  right_to_left  = false;          // layoutDirection: Dil.RightToLeft
    bool  clip           = false;
    bool clips() const override { return clip; }

    std::vector<Item*> children;
    const std::vector<Item*>* child_list() const override { return &children; }

    // Its add, move and populate transitions, when it has any.
    PositionerHook* hook = nullptr;

    // Whether a child measured `s` is given a place: positioners leave out
    // one with no width or no height, so it takes no room, cell or spacing --
    // a section collapsed to height: 0 leaves no gap (DIL review 2026-10-24).
    // `across_w` / `across_h`: that side runs across the line (a Column's
    // width, a Row's height). A side that fills is never none: measured with
    // nothing to fill -- a Column a Popup or childrenRect sizes, unbounded --
    // it is 0. And across the line only a 0 of the child's own content counts:
    // a written size (`width: parent.width`) is read off the frame placed
    // last, 0 on the first pass, and nothing measures the line again once it
    // is not. Either way the child was left out of the positioner's size while
    // the arrange after it placed the child: an app's tools menu cut short
    // and settings sections shorter than their switches (2026-10-25).
    static bool positioned(const Item& it, Size s, bool across_w, bool across_h)
    {
        auto side = [](float v, SizeMode m, bool across) {
            return v > 0.0f || m == SizeMode::Fill || (across && m != SizeMode::Content);
        };
        return side(s.w, it.w_mode, across_w) && side(s.h, it.h_mode, across_h);
    }

    Positioner()
    {
        w_mode = SizeMode::Content;
        h_mode = SizeMode::Content;
    }

    void add(Item* i) { i->parent = this; children.push_back(i); relayout(this); }

    void paint(const Ctx& c) override;
    void tick(const Ctx& c) override;
    void hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out) override;

protected:
    float pad_left()   const { return left_padding   > kUnsetMargin ? left_padding   : padding; }
    float pad_right()  const { return right_padding  > kUnsetMargin ? right_padding  : padding; }
    float pad_top()    const { return top_padding    > kUnsetMargin ? top_padding    : padding; }
    float pad_bottom() const { return bottom_padding > kUnsetMargin ? bottom_padding : padding; }

    // The rect inside the padding.
    Rect inner(Rect r) const;

    // Where child `index`, laid out at `r`, goes: there, or wherever a
    // transition is showing it.
    Rect shown(Item* it, int index, Rect r) const
    {
        if (!hook)
            return r;
        const Vec2 p = hook->place(it, index, Vec2(r.x - frame.x, r.y - frame.y));
        return Rect{ frame.x + p.x, frame.y + p.y, r.w, r.h };
    }

    // Where something `size` long goes in `extent` from `start`. A positioner
    // never stretches, so "stretch" -- every element's default -- is the start.
    static float align_in(Align a, float start, float extent, float size);
};

// Row and Column: one line of children, along the axis. Defined in dil_row.cpp.
class LinePositioner : public Positioner
{
public:
    Axis axis = Axis::Horizontal;

    void arrange(const Ctx& c, Rect final_rect) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;
};

class Row : public LinePositioner
{
public:
    Row() { axis = Axis::Horizontal; }
};

class Column : public LinePositioner
{
public:
    Column() { axis = Axis::Vertical; }
};

// Flow: lines that wrap when the next child would not fit. Left to right it
// wraps at its width, so it fills the width it is offered, as a paragraph does;
// top to bottom it wraps at its height. Defined in dil_flow.cpp.
class Flow : public Positioner
{
public:
    bool top_to_bottom = false;   // flow: Flow.TopToBottom

    Flow() { w_mode = SizeMode::Fill; }

    void arrange(const Ctx& c, Rect final_rect) override;
    Size implicit_size(const Ctx& c) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;

private:
    // Walks the children in lines that wrap at `wrap`, placing them inside
    // `into` when it is given, and returns the extent of the content.
    Size lay(const Ctx& c, float wrap, const Rect* into);
};

// Grid: rows and columns, each as big as the largest child in it. the rule
// for the shape: `columns` if given, else as many as `rows` needs, else four.
// Defined in dil_grid.cpp.
class Grid : public Positioner
{
public:
    int   columns        = -1;      // < 0: not given
    int   rows           = -1;
    float row_spacing    = -1.0f;   // < 0: spacing
    float column_spacing = -1.0f;
    bool  top_to_bottom  = false;   // flow: Grid.TopToBottom
    Align h_item_align   = Align::Start;
    Align v_item_align   = Align::Start;

    void arrange(const Ctx& c, Rect final_rect) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;

private:
    struct Track { float pos = 0.0f, size = 0.0f; };

    // Measures every child into its cell and sizes the tracks; how many
    // children were placed.
    int solve(const Ctx& c);

    std::vector<Track> cols_;
    std::vector<Track> rows_;
    int                shape_cols_ = 1;
    int                shape_rows_ = 1;
};

// StackLayout: every child in the same place and only the one at
// currentIndex shown -- painted, ticked and tapped. As big as its largest child.
// Only the page shown is laid out: another is when it is
// shown, so a hidden page's geometry is where it was last laid out -- nowhere,
// if it never was. Its bindings keep running. Defined in dil_stack.cpp.
class StackLayout : public Panel
{
public:
    // Which page shows. Writing another marks the stack, so the page is laid
    // out in the next pass, whoever writes it: generated code, native code, a
    // test building the tree by hand.
    struct Index
    {
        StackLayout* stack;
        int          value = 0;
        Index& operator=(int i)
        {
            if (i != value)
            {
                value = i;
                // ...and asks for that pass: which page shows is no binding's
                // geometry, so with nothing else changing none ran, and a page
                // shown for the first time stayed 0 by 0 -- blank -- until
                // something else laid the screen out (review 2026-11-14d).
                if (stack)
                {
                    rearrange(stack);
                    request_layout();
                }
            }
            return *this;
        }
        Index& operator=(const Index& o) { return *this = o.value; }
        operator int() const { return value; }
    };
    Index current_index{ this };
    bool clip          = true;
    bool clips() const override { return clip; }

    std::vector<Item*> children;
    const std::vector<Item*>* child_list() const override { return &children; }

    StackLayout() { h_mode = SizeMode::Content; }

    void add(Item* i) { i->parent = this; children.push_back(i); relayout(this); }

    // The child currentIndex names, counting what takes part in layout, or
    // null when it is out of range.
    Item* current() const;
    // `count`: how many pages there are, by the same counting.
    int count() const;

    bool shows(const Item* child) const override { return child->no_layout || child == current(); }

    void arrange(const Ctx& c, Rect final_rect) override;
    void paint(const Ctx& c) override;
    void tick(const Ctx& c) override;
    void hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out) override;

    // Its height at the width it was last given, as a wrapping Text's is: a
    // slot's holder whose content wraps -- a Switch's contentItem -- is as
    // tall as the lines it has, not as one unwrapped line.
    Size implicit_size(const Ctx& c) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;
};

// Time, rather than anything to look at: it sits in the element tree, takes no
// room and paints nothing, and the only thing the tree does with it is tick it.
//
// Driven by the frame clock, so it is as accurate as the frames are. If a frame
// stalls past several intervals the missed ones are dropped and the next is
// timed from now, a timer that catches up would fire a
// burst of handlers nobody asked for.
//
// Defined in dil_timer.cpp, so a screen with no Timer links none of it.
//-----------------------------------------------------------------------------
// Loader
//-----------------------------------------------------------------------------
//
// An Item holding the one element its sourceComponent makes, which the
// generated code makes and destroys. Unless it is given a size it is as big as
// that element; given one on an axis, the element takes it. Defined
// in dil_loader.cpp, so a screen with no Loader links none of it.
class Loader : public ItemContainer
{
public:
    enum Status : int { Null = 0, Ready = 1, Loading = 2, Error = 3 };

    // onLoaded: once a new element has been made, in the tick of that frame.
    void (*on_loaded)(void*) = nullptr;
    void*  loaded_ctx        = nullptr;

    Loader()
    {
        w_mode = SizeMode::Content;
        h_mode = SizeMode::Content;
    }

    ~Loader() override;   // dil_loader.cpp

    int status() const { return status_; }

    // From the generated code, once it has made or removed the element: whether
    // there is one now, and whether it was just made.
    void set_loaded(bool has, bool made);

    // onLoaded, if a new element is waiting to say so: from tick(), and from
    // the sweep for a Loader the tree does not reach (tick_if_unreached).
    void fire_loaded();

    void arrange(const Ctx& c, Rect final_rect) override;
    void tick(const Ctx& c) override;

private:
    int  status_ = Null;
    bool fire_   = false;
};

//-----------------------------------------------------------------------------
// Fonts as elements
//-----------------------------------------------------------------------------
//
// None of these is in the picture: each is `no_layout`, like Timer, so it takes
// no room, paints nothing and hears no pointer. They live in
// dil_fontelems.cpp, so a screen that uses none links none of them.

// `FontLoader { source: "fonts/Inter-Bold.ttf" }`: reads a face out of the
// APK's assets, or off the disk in the preview, and registers it under the
// family it calls itself -- or under `family`, for a file whose internal name
// is unhelpful. A Text then asks for it by `font.family: loader.name`.
class FontLoader : public Item
{
public:
    enum class Status : uint8_t { Null, Ready, Error };

    // What to register it as. Empty takes the name out of the file.
    std::string family;
    int         weight = 0;
    bool        italic = false;

    FontLoader() { no_layout = true; }
    ~FontLoader() override;   // dil_fontelems.cpp

    void set_source(const std::string& s);
    const std::string& source() const { return source_; }

    // The family the face went in under, once it has loaded. Empty until then.
    const std::string& name() const { return name_; }
    int status() const { return (int)status_; }

    void tick(const Ctx& c) override;
    void paint(const Ctx&) override {}

protected:
    Size measure_content(const Ctx&, Constraints) override { return { 0.0f, 0.0f }; }

private:
    std::string      source_;
    std::string      name_;
    font::Face*      face_   = nullptr;
    Status           status_ = Status::Null;
    bool             loaded_ = false;
};

// The font fields FontMetrics and TextMetrics both take, and the face they
// come to. Not an element itself.
class FontHolder : public Item
{
public:
    std::string font_family;
    int         font_weight = 0;
    bool        font_italic = false;
    bool        font_bold   = false;
    float       pixel_size  = 0.0f;
    bool        app_font    = false;   // as Text's: dilc sets it in an app's own files

    FontHolder() { no_layout = true; }

    font::Style style(float scale) const;

    void paint(const Ctx&) override {}

protected:
    Size measure_content(const Ctx&, Constraints) override { return { 0.0f, 0.0f }; }
};

// What a face measures to, whatever is written in it: FontMetrics. Every
// number is in dp, like everything else a screen reads back.
class FontMetrics : public FontHolder
{
public:
    float ascent() const        { return ascent_; }
    float descent() const       { return descent_; }
    float font_height() const   { return height_; }
    float line_spacing() const  { return line_spacing_; }
    float average_width() const { return average_width_; }

    void tick(const Ctx& c) override;

private:
    float ascent_ = 0.0f, descent_ = 0.0f, height_ = 0.0f;
    float line_spacing_ = 0.0f, average_width_ = 0.0f;
};

// What one string measures to in one face: TextMetrics. Given an
// `elideWidth`, it also says whether the string would have to be cut to fit.
class TextMetrics : public FontHolder
{
public:
    std::string text;
    font::Elide elide       = font::Elide::None;
    float       elide_width = 0.0f;   // dp; 0 is no limit
    // Measured as a Text with the same font draws it: the spacing (px) after
    // every character, and the case it is shown in (review 2026-11-22b).
    float          letter_spacing = 0.0f;
    Capitalization capitalization = Capitalization::MixedCase;

    float advance_width() const { return width_; }
    float text_height() const   { return height_; }
    int   line_count() const    { return lines_; }
    bool  truncated() const     { return truncated_; }

    void tick(const Ctx& c) override;

private:
    float width_ = 0.0f, height_ = 0.0f;
    int   lines_ = 0;
    bool  truncated_ = false;
};

class Timer : public Item
{
public:
    float interval = 1000.0f;   // milliseconds
    bool  repeat   = false;
    bool  running  = false;

    // Fire once as soon as it starts, as well as after each interval.
    bool  triggered_on_start = false;

    void (*on_trigger)(void*) = nullptr;
    void*  trigger_ctx        = nullptr;

    Timer();
    ~Timer() override;

    // start() on a running Timer does nothing; restart()
    // stops it and starts it again, from the beginning (and triggeredOnStart
    // fires again). A new interval or repeat while it runs starts the count
    // over (review 2026-11-02f).
    void start();
    void stop();
    void restart();

    void tick(const Ctx& c) override;
    void paint(const Ctx&) override {}

    // Turned on, or given another interval or repeat while it runs, since its
    // tick of this frame: by a binding worked out after the tick (the one a
    // Timer's own handler set off: a Button's autoRepeat going from its delay
    // to its interval) or by a handler run after it. Its count starts at the
    // next tick, so the frame asks for one (end()).
    bool changed_since_tick_() const;

protected:
    Size measure_content(const Ctx&, Constraints) override { return { 0.0f, 0.0f }; }

private:
    // The frame time the count runs from (the last start or trigger), or < 0
    // until the first tick after a start, which sets it (Timer::tick).
    double   since_       = -1.0;
    // The frame time start() was called at, or < 0 (Timer::tick).
    double   started_at_  = -1.0;
    // A program that never says a frame began (serial 0) has no frame clock:
    // its Timers add up dt into this one instead.
    double   own_clock_   = 0.0;
    bool     was_running_ = false;
    uint64_t ticked_in_   = 0;      // the frame_serial() it last counted in
    bool     in_start_    = false;  // inside start()'s own triggeredOnStart call
    // The interval and repeat the count runs for: either written while it
    // runs starts the count over.
    float    seen_interval_ = 1000.0f;
    bool     seen_repeat_   = false;
};

//-----------------------------------------------------------------------------
// Frame helpers
//-----------------------------------------------------------------------------
//
// begin_fullscreen() lays the root out into the whole display, minus whatever
// the platform covers. begin_region() lays it out into a rectangle the host
// names, which is how the preview puts a screen inside a simulated phone and
// how a DIL component drops into a host's own layout.
//
// Both paint into DIL's draw list, which the host hands to dil::gpu::render()
// once the frame is finished -- see draw_list() below.

struct Frame
{
    Ctx  ctx;
    bool owns_window = false;   // kept for hosts that still bracket a frame
    // A frame of the app's own screen. A desktop host that ends a frame for
    // each of its native windows (a Window, a popup menu's) clears it for
    // those: what is drawn over the whole screen -- a Toast.show() toast --
    // is not drawn in them as well.
    bool app_screen = true;
};

// The surface DIL draws into, in framebuffer pixels. The host sets it when the
// window appears and whenever it changes size; safe_area() subtracts the
// platform's insets from it, and a frame with no explicit bounds uses it.
void set_display(Rect r);
Rect display();

// This frame's clock, from the host: `dt` seconds since the last frame and
// `time` seconds from any fixed point. Input already arrives this way.
void set_frame_time(float dt, double time);

// That `time`, for what keeps no Ctx (an Anim's step). What waits for a
// moment -- a Timer, an animation's delay, a scroll bar lingering -- measures
// it on this clock rather than by adding up dt: fast frames ("Fast frames"
// below) build nothing, so the full frame after a run of them has a dt of one
// frame, not of all they took (an app's tooltips, 2026-10-24).
double frame_time();

// The `time` of the program's first frame. The host's clock counts from
// wherever it likes -- a phone's from when it was switched on -- so a time
// handed out as a number of milliseconds (a Canvas's requestAnimationFrame)
// is counted from here: a float or an int of the host's own stops telling
// two frames apart after a few hours, or overflows after 25 days.
// reset_frame_origin() makes the next frame the first again: a test's next
// screen, whose clock starts over.
double frame_origin();
void   reset_frame_origin();

// Counts the frames, one for each set_frame_time(): what tells a second
// visit within one frame from the next frame's first.
uint64_t frame_serial();

// Frames on screen (an app, 2026-12-10). A value an app sets is in the
// next build of the screen, but that is not yet on screen: a frame thread that
// stalls runs two key presses in one frame, and the picture the first one
// asked for is never seen (the press "ignored", the next "moved two").
//
// build_serial() counts the builds of the screen begun (begin_fullscreen());
// one asked for after a value was set is the first build that can show it.
// shown_build_serial() is the newest build whose frame is on screen: what the
// host presented, or found the window already showing. A fast frame shows the
// last build's draw list, so it says that build again.
//
// The Windows host says so as it presents (note_frame_shown()), and that it will before
// its first frame (host_notes_frames_shown()): a build not drawn yet, the graphics device
// still being made, is not on screen by the start of the next frame. A host that
// does not is taken to have shown a build by the start of the next frame
// (set_frame_time()), which is where its loop is by then.
//
// add_frame_shown_hook(): called on the frame thread each time a frame is put
// on screen, after it; nothing an app sets there is in a frame until something
// asks for one -- a hook with work to do posts it (dil::post). At most
// kMaxFrameTaskHooks of them, from the frame thread. last_frame_ms() is how
// long that frame took, from its start (set_frame_time()) to its being shown:
// what a "slow frame" log reads.
uint64_t build_serial();
uint64_t shown_build_serial();
double   last_frame_ms();
void     note_frame_shown();
void     host_notes_frames_shown();
void     add_frame_shown_hook(void (*run)());

// A Timer runs whether or not its item is shown: one inside a hidden
// item, a closed Popup or Dialog, or an overlay (the window's shared ToolTip,
// whose delay is a Timer) counts on all the same. The tree ticks the Timers it
// reaches; a screen's build() calls this right after, for the rest. The first
// Timer made installs what it runs, so an app with none pays a null check.
void tick_unreached_timers(const Ctx& c);
// `restless`: whether a Timer was turned on or given another interval after
// its tick of this frame (Timer::changed_since_tick_()); end() asks then.
void set_timer_sweep(void (*sweep)(const Ctx&), bool (*restless)() = nullptr);

// The same for the elements whose handlers ride their tick: these run a
// Request's onFinished, a Loader's onLoaded, a FontLoader's load whether or
// not the element is shown, and the tree does not tick what is hidden (review
// 2026-11-02f: a Request inside a `visible: false` item never finished). One
// that has something to deliver asks with tick_if_unreached(); the same sweep
// calls `fn` for it once, after the tree's tick -- which has delivered it
// already when the element is shown, and then `fn` finds nothing to do. Its
// destructor calls forget_unreached(). Frame thread.
void tick_if_unreached(Item* it, void (*fn)(Item& it, const Ctx& c));
void forget_unreached(const Item* it);

// Whether the screen needs another frame, and when. What changes by
// itself says so while a frame is drawn: an animation running, a flick
// coasting, a timer waiting, a caret about to blink, a picture decoding. The
// host takes the answer after end(): `next` asks for the next frame as soon as
// the display can show one; otherwise `at` is the frame time, in seconds, by
// which something will change by itself, or kNever. Input wakes a frame by
// itself, so nothing asks for one on its behalf. Asking outside a frame counts
// towards the next take.
constexpr double kNever = 1.0e300;

struct FrameWants
{
    bool   next = false;
    double at   = kNever;

    // `next` was asked for only by fast animations (dil_fast.h): a host that
    // knows fast frames may draw the next one with dil::fast_frame() instead
    // of building the screen. `next` is set as well, for a host that does not.
    bool fast_only = false;

    bool idle() const { return !next && at >= kNever; }
};

void       want_next_frame();

// While one of these is alive, animated properties take a new value at once
// instead of moving to it (Anim::to, AnimTree::to). A view that hands a reused
// copy a new row holds one through that: the copy now shows another row, and
// its controls animating from the old row's look -- a Switch sliding from on to
// off -- read as the user's changes (an app's settings window, switching page).
// Frame thread; nests.
inline int g_anim_snap = 0;
struct AnimSnapScope
{
    AnimSnapScope() { ++g_anim_snap; }
    ~AnimSnapScope() { --g_anim_snap; }
    AnimSnapScope(const AnimSnapScope&)            = delete;
    AnimSnapScope& operator=(const AnimSnapScope&) = delete;
};
inline bool anim_snapping() { return g_anim_snap > 0; }

// A debugging aid: `probe` hears the caller (a return address) of every
// want_next_frame(), to find what keeps a screen drawing. Null: none.
void set_want_probe(void (*probe)(void* caller));

// The next frame, for an animation that only turns, scales or fades items
// (dil_fast.h): one a fast frame can draw.
void       want_fast_frame();
void       want_frame_at(double time);
void       want_frame_in(double seconds);   // from this frame's time
FrameWants take_frame_wants();
// Whether want_next_frame() was called since the last take_frame_wants(),
// left as it is: for a host, between frames, to see that code run from a
// message (a model changed in a WinEvent or WM_COPYDATA handler) wants one.
bool       next_frame_wanted();
// The same for a time: what want_frame_at() / want_frame_in() asked for since
// the last take (kNever: nothing), taken -- `next` left as it is. Asked from a
// message, want_frame_in() counted from the last frame's time (frame_time()),
// so `at - frame_time()` is the wait that was meant; the host counts it from
// its own clock. Taking it early loses nothing: what still waits (a timer, an
// animation) asks again in every frame it is alive. Before this, a host read
// only `next` between frames, and a dil::after() started from a WinEvent
// waited for whatever woke the loop next -- a second, or the clock's minute
// (an app's active-window colour, 2026-11-26).
double     take_frame_wanted_at();

//-----------------------------------------------------------------------------
// Fast frames
//-----------------------------------------------------------------------------
//
// A spinner turning is one item's rotation changing, but a frame builds the
// whole screen to show it: every component synced, the tree ticked and walked
// and its recordings copied -- 37% of a core at 180 Hz for an app's
// toolbar spinner, which a render thread would turn for next to nothing
// (2026-10-20). So an animation dilc proves does nothing but turn, scale or
// fade items (Animation::set_fast: a RotationAnimator, ScaleAnimator or
// OpacityAnimator, or a NumberAnimation on rotation, scale or opacity) asks
// for its frames with want_fast_frame(), and while nothing else asks for one,
// the host draws them with fast_frame(): last frame's draw list, with only
// the vertices those items drew rewritten -- moved by how their transform
// moved, faded by how their opacity did. Partial redraw then shows only the
// tiles that changed.
//
// A full frame notes, as it draws each such item, which of the list's
// vertices it wrote and under what; nothing holding one keeps a paint-cache
// recording while it runs, so those vertices are always its own. What cannot
// be rewritten that way -- the item clips or draws a layer inside itself, it
// is inside a layer of its own, another moving item is inside it, it is
// drawn at opacity 0 -- makes fast_frame() refuse, and the host builds a full
// frame as before. So does an animation about to start, stop or finish: those
// say so through the component. And when nothing they move was drawn at all
// -- a spinner on a page out of view -- a fast frame asks for no more frames
// for them: the next is whatever else wakes the screen, or the time one of
// them is due to end.

// Draws this frame by stepping the fast animations by `dt` and rewriting what
// they move in last frame's draw list. False, with nothing changed, when it
// cannot: the host then builds a full frame.
bool fast_frame(float dt);
bool in_fast_frame();

// What the last fast frame changed on the screen, in framebuffer px: the old
// and new bounds of what it rewrote, cut to their clips. Empty when nothing
// on the screen moved. For DamageTracker::known(), so a fast frame does not
// hash the whole list to find it.
ClipRect fast_frame_damage();

// A fast animation's writer (generated): `it`'s drawing moved this fast frame.
void fast_touch(Item* it);

// An instance's `width` (`vertical` false) or `height`, read from outside, in
// px, when its component's root gives itself a size (`height: col.height +
// 24`): that size, as a property is, while the root holds a plain one --
// its implicit size when a state or layout made it something else.
inline float own_size(Item& it, const Ctx& c, bool vertical)
{
    if (vertical ? (it.h_mode == SizeMode::Affine && it.h_frac == 0.0f)
                 : (it.w_mode == SizeMode::Affine && it.w_frac == 0.0f))
        return vertical ? it.h_off : it.w_off;
    const Size s = it.implicit_size(c);
    return vertical ? s.h : s.w;
}
// A measure a generated binding read, kept beside it: `at` is what the read
// last saw, which the component looks at again once the copies and instances
// inside what was measured have flushed (dilc's measure_checks).
template <class T>
inline const T& seen_size(T& at, const T& v)
{
    at = v;
    return v;
}

// The same from a const function (a component's `function h() -> real`
// reading `inner.height`): measuring only fills the item's cache.
inline float own_size(const Item& it, const Ctx& c, bool vertical)
{
    return own_size(const_cast<Item&>(it), c, vertical);
}
// ...and an element's implicitWidth or implicitHeight, read from either kind.
inline Size implicit_of(const Item& it, const Ctx& c)
{
    return const_cast<Item&>(it).implicit_size(c);
}

// The kill switch (DIL_NO_FAST=1, `adb shell setprop debug.dil.fast 0`):
// off, every frame is a full one.
void set_fast_frames(bool on);
bool fast_frames_enabled();

// A Flickable motion trace (`adb shell setprop debug.dil.flick 1`): each frame
// a view moves, and each press, drag start and release, as one line to `sink`
// (the host's log). Null turns it off. Debugging scrolling on a device.
void set_flick_trace(void (*sink)(const char* line));

// Counted since the process started.
struct FastCounters
{
    unsigned long long drawn   = 0;   // fast frames drawn
    unsigned long long refused = 0;   // asked for and refused: a full frame instead
    // ...of which nothing they move was on the screen: no more frames asked
    // for them until something else draws one
    unsigned long long unseen  = 0;
};
FastCounters fast_counters();

// Milliseconds spent painting the tree into the draw list (the outermost
// Item::render()) since the last call: what a frame log splits a build by.
double paint_ms_take();

// Where a full build's time goes, for the frame logs (the hosts' DIL_FRAMES /
// debug.dil.frames, tools/scene-graph-measure): routing input, layout (the
// outermost measure() or arrange_to(), wherever it was called from), and
// dil::end(). Painting is paint_ms_take(); what is left of a build is the
// animations' steps, the bindings' recompute and the ticks. Summed since the
// last take, with the draw list's size at each end().
struct PhaseTimes
{
    double             input_ms = 0.0, layout_ms = 0.0, end_ms = 0.0;
    unsigned long long verts = 0, cmds = 0, ends = 0;
};
PhaseTimes phase_times_take();
// A build's steps in order, for the same logs: phase_mark(k) adds the time
// since the last mark (or phase_begin()) to step k. dilc's build() marks its
// steps (kPhase*), the hosts theirs.
enum : int
{
    kPhaseHostBefore,   // the host's frame tasks, per-frame hook, pointer
    kPhaseDeferred,     // build(): attach, deferred signals, dirty checks
    kPhaseAnims,        // animations stepped
    kPhaseInput,        // input routed
    kPhaseSync,         // the recompute: sync(), created, instances, update()
    kPhaseChanged,      // change handlers
    kPhaseTick,         // ticks, timers, the scroll poll, update() again
    kPhaseGeo,          // the geometry re-sync
    kPhaseLater,        // Dil.callLater
    kPhaseRender,       // render()
    kPhaseEnd,          // dil::end()
    kPhaseHostAfter,    // the host after the build (accessibility snapshot)
    kPhaseCount
};
// One window's steps: summed ms per step, and the builds they came from.
struct PhaseSteps
{
    double ms[kPhaseCount] = {};
    double last            = 0.0;
    int    builds          = 0;
};
// Where the marks go: a host whose frame log is on hands each window's table
// in before that window builds. Null (the default) is off: phase_begin() and
// phase_mark() then do nothing, not even read the clock.
void        phase_steps_use(PhaseSteps* s);
void        phase_begin();
void        phase_mark(int k);
const char* phase_name(int k);
// What `s` summed since the last take, and `s` zeroed.
PhaseSteps  phase_steps_take(PhaseSteps& s);
double     phase_clock_ms();
void       phase_add_input(double ms);
// Times the outermost measure() / arrange_to() into PhaseTimes::layout_ms.
struct LayoutTimer
{
    LayoutTimer();
    ~LayoutTimer();
    double t0 = 0.0;
    bool   outer;
};

// Whether a frame is being built: between dil::begin_*() and dil::end().
bool in_frame();

// Drawn by dil::end() after everything else, over the whole screen: what
// dil::toast installs the first time a toast is shown, so an app that shows
// none links none of it. Any thread may install it.
using EndPaintHook = void (*)(const Ctx& c);
void set_end_paint_hook(EndPaintHook hook);

// What end() runs last, after everything has been painted and while the
// graphics context is current: dil_grab.cpp's off-screen renders
// (dil::grab_to_file), installed when one is first asked for.
void set_frame_grab_hook(EndPaintHook hook);
// The live inspector's (dil/debug/dil_inspect.cpp, a debug build's): after the
// overlay and the toasts, the outline of the item it shows.
void set_inspect_paint_hook(EndPaintHook hook);

// Run by gpu::frame_begin() on the backends that record a frame and submit it
// whole (Vulkan, Metal), before the frame opens: the one moment such a backend
// can render off screen. dil_grab.cpp parks the readbacks those backends
// refuse mid-frame here. Frame thread only.
void set_gpu_frame_begin_hook(void (*hook)());
void run_gpu_frame_begin_hook();

// Work that has to run inside a frame -- a global signal emitted from C++
// between frames, whose listeners' handlers need the frame they run in. Run,
// in the order it was deferred, by the screen's build() once every component
// in it is attached to the frame; asks for that frame. Frame thread only.
void defer_to_frame(void (*run)(void* ctx), void* ctx);
void run_deferred_to_frame();

// A global's signal (`global UI { signal settingsRequested() }`), and a
// component's fan of one of its own: who hears it. A ring of dil::Signal links
// (dil_signal.h): what dilc wires is a raw listener -- a context and a function
// whose real type the generated emitter knows and calls through its invoker --
// and what C++ connects is a typed one. Emitting walks the ring in place, so it
// allocates nothing. Frame thread only, like everything a .dil touches.
class GlobalSignal : public SignalBase
{
public:
    using Raw = sig::RawFn;

    // Connecting {ctx, fn} again connects nothing more.
    void connect(void* ctx, Raw fn) { sig::connect_raw(head_, ctx, fn, nullptr); }
    void disconnect(void* ctx, Raw fn) { sig::disconnect_raw(head_, ctx, fn); }

    // The generated emitter: `argv[1..]` point at the arguments (`argv[0]` is
    // a sender's slot, null here), `inv` calls a raw listener with them.
    void emit_raw(const void* const* argv, sig::RawInvoker inv) const
    {
        if (head_)
            sig::emit(head_, argv, inv);
    }
};

// One component's connection to a global signal, undone when the component
// goes: what a `Connections { target: UI; onSettingsRequested: ... }` holds.
class GlobalSignalLink
{
public:
    GlobalSignalLink() = default;
    GlobalSignalLink(const GlobalSignalLink&)            = delete;
    GlobalSignalLink& operator=(const GlobalSignalLink&) = delete;
    ~GlobalSignalLink() { detach(); }

    void attach(GlobalSignal& s, void* ctx, GlobalSignal::Raw fn)
    {
        detach();
        l_   = sig::connect_raw(s.dil_head_(), ctx, fn, nullptr);
        gen_ = l_->gen;
    }
    void detach()
    {
        if (l_ && l_->gen == gen_ && (l_->flags & sig::kLive))
            sig::disconnect_link(l_);
        l_ = nullptr;
    }

private:
    sig::Link* l_   = nullptr;
    uint32_t   gen_ = 0;
};

// For a host that sleeps while nothing wants a frame. Work that
// finishes on another thread -- a picture decoded on a worker, text from the
// input method -- calls wake_host(), from any thread, and the host draws a
// frame, in which the work is taken. The hook is the host's: ALooper_wake()
// on Android. With none installed, what would have woken the host asks for
// frames instead, which is right for a host that draws every frame anyway.
void set_wake_hook(void (*wake)());
void wake_host();
bool host_wakes();

// A drag leaving the app: an element whose `Drag.dragType` is
// Drag.Automatic, handed to the host as its drag starts, to carry on as the
// platform's own -- OLE's DoDragDrop, an NSDraggingSession, XDND, the Wayland
// data device, View.startDragAndDrop. The host starts it from the pointer that
// is down in `window` and calls `ended` on the frame thread once it is over,
// saying whether something took it. A host that cannot (none installed, or it
// returns false) leaves the drag in the app, as Drag.Internal's.
//
// A pointer in always-linked code, so a host that carries drags pulls in
// nothing of dil_drop.cpp until a screen drags something.
struct WindowState;
struct DragOut
{
    std::vector<std::pair<std::string, std::string>> data;   // MIME type, bytes: Drag.mimeData
    std::vector<std::string> urls;                          // Drag.urls
    const WindowState*       window = nullptr;              // where it started; null: the app's own
    void (*ended)(bool dropped) = nullptr;
    // What it allows (Drag.supportedActions, numbered as OLE's
    // DROPEFFECT_* too), and -- for a host that can tell -- the action it
    // ended with (IgnoreAction for none), called instead of `ended`.
    int  supported = 1 | 2 | 4;
    void (*ended_action)(int action) = nullptr;
    // The drag passing over the app's own window, for a host that takes no
    // other app's drops and so has no drop target calling external_drag_*
    // (Android): 1 over `at` (px), 2 gone off it, 3 let go at `at`.
    void (*over)(int what, Vec2 at) = nullptr;
};
using DragOutHost = bool (*)(const DragOut& out);
void        set_drag_out_host(DragOutHost host);
DragOutHost drag_out_host();

// The Window element's window an item is shown in, null for the app's own --
// for what has to tell windows apart (a drag, a drop) without linking
// dil_window.cpp. dil_window.cpp installs it once a Window element exists;
// until then there is one window, and the hook is null. Defined in
// dil_screen.cpp, which reads it.
using WindowOfHook = const WindowState* (*)(const Item* it);
void         set_window_of_hook(WindowOfHook hook);
WindowOfHook window_of_hook();

// Whether the window an item is shown in is the active one (has the keyboard,
// in the app the system has in front) -- what a tip asks before it shows, as
// the system's own tips do: one of a window under another stays away.
// dil_window.cpp installs the hook with the one above; with no Window element
// there is one window, and every item's is taken as active.
using WindowActiveHook = bool (*)(const WindowState* w);
void set_window_active_hook(WindowActiveHook hook);
bool item_window_active(const Item* it);

// Work that finished off the frame thread and has to be handed over on it.
//
// wake_host() gets a frame out of an idle host; this is what runs in it. A
// module with such work -- dil::net, whose response handlers may touch a
// screen -- installs a hook the first time it has any, and the host calls
// run_frame_tasks() at the top of every frame it draws, before the screen is
// built, so what arrived is visible in that same frame. A module nothing uses
// installs nothing, and a host that uses none pays one comparison a frame.
//
// Installing the same hook twice installs it once. At most kMaxFrameTaskHooks
// of them; one beyond that is refused, and says so on stderr (and in logcat),
// since whatever it would have delivered then never arrives. An app with
// timers, requests, reachability, UDP and a SplitView already has seven.
// Install from the frame thread: the list is read there every frame and is
// not locked.
constexpr int kMaxFrameTaskHooks = 16;

void add_frame_task_hook(void (*run)());
void run_frame_tasks();

// Whether any of an item can be seen: shown (effective_visible()), not
// see-through to nothing (an opacity of 0 on it or on anything holding it),
// and not wholly outside something that clips it or outside its window -- a
// page of a SwipeView that is not the one up, a row scrolled out of a list.
// `visible` alone says none of the last two, and a control that moves by
// itself (a BusyIndicator, an indeterminate ProgressBar, a Skeleton) kept the
// whole screen drawing sixty times a second where nobody could see it
// (controls audit 2027-01-01g). Under a rotation, a scale or a `transform:`
// the frames say too little, and the answer is yes.
//
// watch() has `told` called when the answer changes -- looked at as every
// frame ends, so with the places this frame's layout gave -- and once at the
// first look if it is false; forget() before `ctx` goes away. The controls'
// SightProbe (controls/common/sight_probe.dil) is what calls these.
namespace sight {
typedef void (*ToldFn)(void* ctx, bool seen);
bool seen(const Item& item);
void watch(Item* item, ToldFn told, void* ctx);
void forget(void* ctx);
void look();   // dil::end()'s
} // namespace sight

// The trees of the app's other windows (a Window element's, a popup's own
// OS window) laid out from inside the screen's build, each at its window's
// scale and size: what a binding reads of their geometry is then settled by
// the build's own geometry re-sync, in this frame. A desktop host that draws
// those windows after the main frame installs it (dil_app_win32.cpp); with
// none, they are laid out in their own frames as before -- and a binding
// reading a size there (a clear button at a box's width, a button's label
// centred on its height) was drawn a frame or two late (Files, 2026-11-17).
// Called by dilc's build(): after the recompute, and after each re-sync.
// With the hook or without, every Window its host does not lay out itself
// -- hidden, or up and not drawn yet -- is laid out here too, at its own size
// (dil_window.h lay_out_window()): no Window is ever one that has not been.
void set_window_layout_hook(void (*fn)(const Ctx& c));
// ...and that for the Windows no host lays out: dil_window.cpp's, installed as
// the first Window registers (an app with none, or a test that links no
// dil_window.cpp, has nothing to lay out).
void set_unhosted_windows_layout(void (*fn)(const Ctx& c));
void lay_out_windows(const Ctx& c);
// The same, again in the build's geometry re-sync: skipped when nothing has
// been marked for layout since the windows were last laid out (review
// 2026-11-20: each of the re-sync's passes laid every window out again).
void lay_out_windows_again(const Ctx& c);

// Whether a host is drawing frames, and so calling run_frame_tasks() itself.
// The Android host says so while it has a window. A background job's runner
// (dil/work) pumps run_frame_tasks() only while no host does -- a job started
// in a process whose activity is in the background still gets its dil::net
// completions. run_frame_tasks() is locked, so the two never overlap.
void set_host_pumping(bool on);
bool host_pumping();

// dil::post()'s way in (dil_after.h): a drain run_frame_tasks() calls first,
// settable from any thread. Not for apps; they call dil::post().
void set_post_drain(void (*drain)());

// Bumped when something outside the reactive graph changes how big an item
// wants to be: a picture that was being decoded on a worker arriving, or one
// that turned out not to decode at all. No binding named it, so no binding can
// depend on it -- a screen watches the number itself and lays out again when it
// moves. See dil_flush_() in the generated code.
// Inline: every component at rest asks it, several times a frame (dil::Wake).
//
// Data, which generated code reads: in the preview, dil_runtime is a DLL
// (dil/preview/CMakeLists.txt) whose WINDOWS_EXPORT_ALL_SYMBOLS exports data
// but cannot import it -- the exe and ui_reload.dll reach it only through
// __declspec(dllimport), and without it the preview did not link. CMake
// defines dil_runtime_EXPORTS while building the DLL itself.
#if defined(_WIN32) && defined(DIL_PREVIEW) && !defined(dil_runtime_EXPORTS)
#define DIL_RUNTIME_DATA __declspec(dllimport)
#else
#define DIL_RUNTIME_DATA
#endif
namespace detail {
extern DIL_RUNTIME_DATA unsigned g_content_revision;
extern DIL_RUNTIME_DATA unsigned long long g_flush_skips;   // counted by generated code in a build with hooks
extern DIL_RUNTIME_DATA unsigned long long g_sync_skips;    // ...and these
}
// How many recomputes a component at rest was spared since the process
// started (dil::Wake; counted only in a build with hooks: the tests).
inline unsigned long long flush_skips() { return detail::g_flush_skips; }
// How many syncs a hidden component was spared (dil_sync_if_; hooks too).
inline unsigned long long sync_skips() { return detail::g_sync_skips; }
inline unsigned content_revision() { return detail::g_content_revision; }
void            bump_content_revision();

// Moves whenever any global property may have changed: a global's setter (its
// version), the screen, the app's state or the language (what a computed
// global reads). Unmoved, nothing a global says can have changed -- a
// component's poll of the globals it reads, and a computed global asked for
// its value, answer at once instead of asking down the chain (2026-10-31: a
// frame of an app's grid spent 2.7% in Theme's chains, and more in every
// control polling them). Defined in dil_screen.cpp, beside the counters it adds.
uint32_t globals_epoch();
void     bump_globals_epoch();

namespace a11y {
// Whether anything reads what Accessible.name and Accessible.description say:
// true unless the host says no screen reader is running (Android, with
// TalkBack off). While it is false, generated code leaves those bindings
// unwritten -- a list's copy rebuilding "Photo, 29 Oct 2026, backed up" for
// every row it is given, for nobody, was string work in every scrolling frame
// -- and when it turns true the generation moves, and every screen works them
// all out again in its next recompute (kA11yNameMask in the generated code).
// Safe from any thread; the host asks for a frame after turning it on.
bool names_wanted();
void set_names_wanted(bool on);
namespace detail {
extern std::atomic<unsigned> g_names_gen;
}
// Inline: every component at rest that names something asks it (dil::Wake).
inline unsigned names_generation() { return detail::g_names_gen.load(std::memory_order_acquire); }
} // namespace a11y

// The list everything painted this frame went into. Valid until the next
// begin_*(); the host renders it after end().
DrawList& draw_list();

// `safe` is the area the root is laid out into, in screen coordinates -- pass
// the window minus whatever the platform covers (status bar, navigation bar,
// cutout). The window itself still spans the whole viewport, so the draw list
// and its clip rect are unaffected; only layout is inset. An empty rect means
// "use the whole viewport", which is right on any platform without system bars.
//
// DIL has no idea what an Android inset is, and shouldn't: the host knows.
Frame begin_fullscreen(float scale, Rect safe = Rect{}, const char* id = "##dil");

// `session` is the host queue this frame drains (dil_input.h); null is the one
// implicit Session, which is what every app uses. It has to be named here and
// not set on the Frame afterwards: begin_*() takes the queue as it opens the
// frame, so a session handed over later would arrive after the events it was
// meant to collect. end() puts it back where it came from.
Frame begin_region(Rect r, float scale, input::Session* session = nullptr);
void  end(Frame& f);

//-----------------------------------------------------------------------------
// Component - the base of every generated class
//-----------------------------------------------------------------------------
//
// Lets a host that does not know a component's C++ type create and run it: the
// desktop preview loads whatever a .dil declares, through the table that
// `dilc --registry` writes (dil_registry.h), whose entries are dil::rooted():
// build() is reached through a pointer only a root carries, never a vtable
// (Component::build()). Nothing here needs RTTI.
//
// type_name() rather than name(): a .dil property called `name` generates a
// name() getter, and the two could not coexist. A property called `type_name`
// is an error in dilc for the same reason.

//-----------------------------------------------------------------------------
// Instances and handles
//-----------------------------------------------------------------------------
//
// An Instance is anything the tree can hold more than one of while running: a
// component, a copy of a repeated block. It can be driven without knowing its
// C++ type -- which is how a component drives what was created into its
// containers -- and it can be named by a handle.
//
// A handle is a slot in a process-wide table and the generation that slot had
// when the handle was taken. An instance that is destroyed gives its slot
// back with the generation moved on, so a handle kept past it resolves to
// nothing: reads give defaults and writes do nothing, instead of reaching
// freed memory. Slot 0 is no instance at all.

struct HandleRef
{
    uint32_t slot = 0;
    uint32_t gen  = 0;
};

// Free functions, so a typed handle on either side converts.
inline bool operator==(HandleRef a, HandleRef b) { return a.slot == b.slot && a.gen == b.gen; }
inline bool operator!=(HandleRef a, HandleRef b) { return !(a == b); }

class Created;

// Whether anything in an instance -- a component, a copy of a block -- or in
// what it holds was marked since its recompute last found nothing to do. Every
// dirty bit set (DirtyBits) and every layout asked for (LayoutFlag) marks it,
// and its holder's, up to the first already marked. A component whose recompute
// has nothing marked returns at once instead of walking all it holds: a page
// not shown, a control at rest (2026-10-31: every control of an app's eight
// pages was walked several times a frame, ~6% of the frame thread). What only
// polling finds -- a global, a scroll position, a geometry -- is still polled
// every frame, and marks it when it finds a change.
struct Wake
{
    Wake* up  = nullptr;   // the holder's, if any
    bool  set = true;      // a new instance has computed nothing yet

    DIL_ALWAYS_INLINE void mark()
    {
        if (!set)
            mark_up();
    }
    void mark_up()
    {
        for (Wake* w = this; w && !w->set; w = w->up)
            w->set = true;
    }
    // Held by `holder` from now on: what is marked already reaches it.
    void link(Wake* holder)
    {
        up = holder;
        if (set && holder)
            holder->mark();
    }
};

class Instance
{
public:
    Instance() = default;
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;
    virtual ~Instance();

    Wake dil_wake_;   // see Wake

    // The item it contributes: a component's root, a copy's element.
    virtual Item& dil_item_() = 0;

    // What whoever holds it does each frame. The generated classes define
    // them; a holder that knows the concrete type calls them directly.
    virtual void dil_attach_(const Ctx* c) = 0;
    virtual void dil_sync_(const Ctx& c) = 0;
    virtual bool dil_flush_(const Ctx& c, int level) = 0;
    virtual bool dil_poll_scroll_() = 0;
    // Whether geometry its bindings read -- its own box, an item's size --
    // differs from what they last read: the holder's layout moved it after
    // this one had recomputed, and the frame runs the recompute once more.
    virtual bool dil_geo_moved_() { return false; }
    virtual bool dil_pending_() const = 0;
    // Whether an on<Property>Changed, in it or below it, waits for a value
    // written after dil_run_changed_() had looked this frame -- by a timer,
    // by a later recompute, by a handler of something that ran after it. It
    // is run in the next frame, which the root asks for (a host that sleeps
    // until asked never drew one, and the handler waited for the next touch).
    virtual bool dil_watch_due_() const { return false; }
    // True when any function Dil.callLater() queued ran, in it or below it.
    virtual bool dil_run_later_(const Ctx& c) = 0;
    virtual void dil_run_changed_(const Ctx& c) = 0;
    virtual bool dil_step_anims_(const Ctx& c)
    {
        (void)c;
        return false;
    }

    // Layout passes its own bindings need; a holder runs at least as many.
    virtual int dil_passes_() const { return 1; }

    // A copy of a block shares its component's slot table: what went dirty
    // there goes dirty in it. A component has a table of its own and ignores it.
    virtual void dil_share_dirty_(const uint64_t* w) { (void)w; }

    // For the inspector: what it is called, and the list of what was created
    // into its containers, when it has one.
    virtual const char*    dil_type_name_() const { return "instance"; }
    virtual const Created* dil_created_list_() const { return nullptr; }

    // Which generated class it is: the address of a static in that class,
    // since the app has no RTTI.
    virtual const void* dil_type_() const = 0;

    // A handle to it, taken the first time one is asked for.
    HandleRef dil_handle_();

    // Whether its item is in the overlay -- a component whose root is a
    // Window, a Popup, a Dialog -- which a container it is created into
    // neither places nor paints; it only remembers that container as where it
    // was written (dil_set_overlay_parent_(), Component::dil_overlay_parent_).
    virtual bool dil_in_overlay_() const { return false; }
    virtual void dil_set_overlay_parent_(const Item* written_in) { (void)written_in; }

    // Set while a Created list owns it.
    Created* dil_owner_ = nullptr;

    // Set once it sends or receives a connection, so emitting a signal costs a
    // test of this until one does, and going away drops its connections.
    bool dil_connected_ = false;

private:
    uint32_t handle_slot_ = 0;
};

// The instance a handle names, or null when it is gone or never was.
Instance* resolve(HandleRef h);

// ...as an element value: the item it contributes, its component's root --
// what a handle to a component built on Window gives a `property Window`.
inline Item* handle_item(HandleRef h)
{
    Instance* i = resolve(h);
    return i ? &i->dil_item_() : nullptr;
}

// ...and as a particular generated class, or null when it is another.
template <class T>
T* as(HandleRef h)
{
    Instance* i = resolve(h);
    return (i && i->dil_type_() == T::dil_type_id_()) ? static_cast<T*>(i) : nullptr;
}

// Whether a handle names an instance that still exists.
inline bool valid(HandleRef h)
{
    return resolve(h) != nullptr;
}

// A container's children as something to change: null for an item that holds
// none. Every container keeps them in a vector its child_list() hands out.
inline std::vector<Item*>* children_of(Item& it)
{
    return const_cast<std::vector<Item*>*>(it.child_list());
}

// What was created into a scope's containers while running, and is owned by
// them: each instance with the container holding it. Drives them each frame,
// puts them in their containers' child lists, moves them between containers,
// and destroys what is asked to go at the end of the frame, so a handler running
// in one never sees it vanish. Defined in dil_created.cpp.
class Created
{
    Wake* wake_ = nullptr;   // the owner's: what is added wakes it (dil::Wake)

public:
    Created() = default;
    Created(const Created&) = delete;
    Created& operator=(const Created&) = delete;
    ~Created();

    // `inst` joins `container` at `index` among its children (at the end when
    // negative or past it); `drop` destroys it. Attached to `c` at once when
    // there is a frame, so a handler that creates it can use it straight away.
    explicit Created(Wake* owner) : wake_(owner) {}

    HandleRef add(Instance* inst, Item& container, int index, void (*drop)(Instance*),
                  const Ctx* c = nullptr);

    // Destroyed at the end of the frame; gone from its container at once.
    void destroy(Instance* inst);

    // To another container, at `index`.
    void move(Instance* inst, Item& container, int index);

    // To `container` in this list, from whichever list owns it now, which
    // hands over its ownership. Nothing happens to an instance no list owns.
    void adopt(Instance* inst, Item& container, int index);

    // What bindings may read of a container: how many were created into it,
    // and a number that moves whenever that set changes.
    int      count(const Item* container) const;
    uint32_t revision(const Item* container) const;
    uint32_t revision_all() const { return rev_all_; }   // moves with any of them
    void     children(const Item* container, std::vector<HandleRef>& out) const;

    // After a container's child list was rebuilt from what the .dil wrote: its
    // created children go back at the end, in their order.
    void refill(Item& container) const;

    // Destroys what destroy() marked.
    void reap();

    bool empty() const { return items_.empty(); }
    int  size() const { return (int)items_.size(); }

    // Each instance not marked to go, with the container holding it.
    template <class F>
    void each(F f) const
    {
        for (const Entry& e : items_)
            if (!e.dying)
                f(*e.inst, e.container);
    }

    // What a holder does with the list every frame. Empty -- nearly every
    // component, a Label in a page not shown among them, has created nothing --
    // each is one inline test and no call: every component ran all of them
    // every frame, several times (an app's grid, 2026-10-31).
    // Inlined even where the code is built for size (-Oz: an app's generated
    // code), which otherwise kept each a call.
    DIL_ALWAYS_INLINE void attach(const Ctx* c)           { if (!items_.empty()) attach_all(c); }
    DIL_ALWAYS_INLINE void sync(const Ctx& c)             { if (!items_.empty()) sync_all(c); }
    DIL_ALWAYS_INLINE void share(const uint64_t* dirty)   { if (!items_.empty()) share_all(dirty); }
    DIL_ALWAYS_INLINE bool flush(const Ctx& c, int level) { return !items_.empty() && flush_all(c, level); }
    DIL_ALWAYS_INLINE bool poll()                         { return !items_.empty() && poll_all(); }
    DIL_ALWAYS_INLINE bool pending() const                { return !items_.empty() && pending_all(); }
    DIL_ALWAYS_INLINE bool watch_due() const              { return !items_.empty() && watch_due_all(); }
    DIL_ALWAYS_INLINE void run_changed(const Ctx& c)      { if (!items_.empty()) run_changed_all(c); }
    // True when any created one ran queued work.
    DIL_ALWAYS_INLINE bool run_later(const Ctx& c)        { return !items_.empty() && run_later_all(c); }
    DIL_ALWAYS_INLINE bool step(const Ctx& c)             { return !items_.empty() && step_all(c); }
    DIL_ALWAYS_INLINE int  passes() const                 { return items_.empty() ? 0 : passes_all(); }

private:
    void attach_all(const Ctx* c);
    void sync_all(const Ctx& c);
    void share_all(const uint64_t* dirty);
    bool flush_all(const Ctx& c, int level);
    bool poll_all();
    bool pending_all() const;
    bool watch_due_all() const;
    void run_changed_all(const Ctx& c);
    bool run_later_all(const Ctx& c);
    bool step_all(const Ctx& c);
    int  passes_all() const;

    struct Entry
    {
        Instance* inst = nullptr;
        Item*     container = nullptr;
        void (*drop)(Instance*) = nullptr;
        bool      dying = false;
    };
    struct Rev
    {
        const Item* container;
        uint32_t    rev;
    };

    void bump(const Item* container);
    static void take_out(Entry& e);

    std::vector<Entry> items_;
    std::vector<Rev>   revs_;
    uint32_t           rev_all_   = 0;
    bool               any_dying_ = false;
};

// Destroys a handle's instance at the end of the frame, when a Created list
// owns it; anything else -- a copy of a repeated block -- is not the handle's to
// destroy, and nothing happens.
void destroy(HandleRef h);

// A C++ handle, typed.
template <class T>
class Handle
{
public:
    Handle() = default;
    explicit Handle(HandleRef r) : ref(r) {}

    T*   get() const { return as<T>(ref); }
    bool valid() const { return get() != nullptr; }

    // Any handle is an untyped one.
    operator HandleRef() const { return ref; }

    HandleRef ref;
};

// `h as Card`: the same instance, typed, or no instance when it is another type.
template <class T>
Handle<T> handle_as(HandleRef h)
{
    return as<T>(h) ? Handle<T>(h) : Handle<T>();
}

template <class T>
bool valid(const Handle<T>& h)
{
    return h.valid();
}

// `card.closed.connect(onClosed)`: what emitting signal number `signal` of
// the instance `sender` names calls, as `fn(receiver, sender, argv)`, where
// `argv` points at the signal's arguments, one pointer each. One connection
// per (sender, signal, receiver, fn); connecting it again does nothing, and a
// sender that is gone connects nothing. Either end going away drops the
// connection.
using SignalFn = void (*)(void* receiver, HandleRef sender, const void* const* argv);
void connect(HandleRef sender, int signal, Instance* receiver, SignalFn fn);
void disconnect(HandleRef sender, int signal, Instance* receiver, SignalFn fn);

// What an instance's emit_<signal>() calls once it has connections:
// `argv[0]` is the emitter's to fill (the sender's handle), the arguments
// follow. The ring of signal number `signal` of `sender`, made the first time
// (a typed C++ connect, dil::SignalRef).
void        emit_connected(Instance& sender, int signal, const void** argv);

// `UI.toast.connect(f)` in a .dil: a global's signal to a component's
// trampoline, called with a null sender. Once per (signal, receiver, fn); the
// receiver going drops it.
void connect_global(GlobalSignal& s, Instance* receiver, SignalFn fn);
void disconnect_global(GlobalSignal& s, Instance* receiver, SignalFn fn);
sig::Link*& signal_head(Instance& sender, int signal);

// `card.parent = other`: into `container`, owned by `to` -- the list of the
// scope holding that container -- at `index` among its children.
void reparent(HandleRef h, Created& to, Item& container, int index = -1);

// A container's created children, typed when one type is created into it.
template <class T>
std::vector<Handle<T>> children_as(const Created& from, const Item* container)
{
    std::vector<HandleRef> refs;
    from.children(container, refs);
    std::vector<Handle<T>> out;
    out.reserve(refs.size());
    for (HandleRef r : refs)
        out.push_back(Handle<T>(r));
    return out;
}

inline std::vector<HandleRef> children_refs(const Created& from, const Item* container)
{
    std::vector<HandleRef> refs;
    from.children(container, refs);
    return refs;
}

struct TypeInfo;   // dil/runtime/dil_reflect.h; preview builds only

class Component : public Instance
{
public:
    // Frees this component's slot in the (small, fixed-size) screen-back
    // registry -- see dil_input.cpp's g_screen_back -- if it ever registered
    // one; harmless when it never did. Without this, a host that creates and
    // destroys many components with an onBackPressed (dil::test's Screen,
    // chief among them, but also a Loader recreating a screen) eventually
    // finds every slot taken by a component long gone.
    ~Component() override { overlay::forget_screen_back(this); }

    Item& dil_item_() override { return root(); }
    const char*    dil_type_name_() const override { return type_name(); }
    const Created* dil_created_list_() const override { return &dil_created_; }

    // Creates a T -- any generated component -- into `container`, one of this
    // component's containers, at `index` among its children (at the end when
    // negative). This component owns it from then on, drives it each frame,
    // and destroys it with itself or when destroy() is called on its handle.
    template <class T>
    Handle<T> create(Item& container, int index = -1);

    void destroy(HandleRef h) { dil::destroy(h); }
    template <class T>
    void destroy(Handle<T> h) { dil::destroy(h.ref); }

    // What was created into this component's containers.
    Created dil_created_{ &dil_wake_ };   // adding wakes this component

    // The last frame's Ctx, kept once build() returns -- its own lives on the
    // host's stack. Handlers also run between frames: a press in a popup or a
    // Window that has an OS window of its own is routed after the screen's
    // frame, and a handler there that reads `c` (a dp written as px) reads
    // the screen's scale and bounds from this. No input rides on it.
    Ctx dil_between_;

    // A component whose root is in the overlay -- a Popup, a Menu, a
    // Drawer -- is not placed by the element it is written inside, but it is
    // still written somewhere, and that is where it belongs on the screen: a
    // menu written in a tool button opens under that button. dilc fills this
    // in where it would otherwise have added the root as a child. Null when
    // the screen itself holds it.
    const Item* dil_overlay_parent_ = nullptr;

    // Runs this component's Component.onDestruction handlers now, once. The
    // hosts never destroy the app's screen, so at quit they call this on it
    // instead -- with the window and the last frame still there -- 
    // engine teardown runs the root's onDestruction. The destructor does not
    // run them again. Only the screen's own handlers run, not those of the
    // components inside it. `scale` is the display's: the last frame's Ctx
    // lived on the host's stack, so the handlers are given one of their own.
    void dil_quit_(float scale)
    {
        if (dil_gone_ran_)
            return;
        dil_gone_ran_ = true;
        Ctx c;
        c.scale = scale;
        dil_attach_(&c);
        dil_on_destruction_();
        dil_attach_(nullptr);
    }
    virtual void dil_on_destruction_() {}
    bool dil_gone_ran_ = false;

    // Dispatches a tap, syncs C++-bound properties, recomputes whatever went
    // dirty, lays out, advances scrolling, and paints.
    //
    // Not virtual: only a screen a host runs is built -- a component held by
    // another (a Button, a page) is driven through dil_sync_() and the rest --
    // and a virtual build() kept every component's frame driver alive through
    // its vtable (2026-11-03: 120 KB of an app's libmain.so, ~1.3 KB a
    // component). The generated class's own build() hides this one; whoever
    // creates a root a host builds through Component& sets dil_build_fn_ with
    // dil::rooted() -- Application::run<S>(), dilc's --registry table.
    void build(Ctx& c) { dil_build_fn_(*this, c); }
    void (*dil_build_fn_)(Component&, Ctx&) = nullptr;

    // The root element, which is the component itself.
    virtual Item& root() = 0;
    // The same, for code that only reads -- a TestCase's const test function
    // reading an inner instance's `enabled` (dilc's Ref::Inner).
    const Item& dil_root_() const { return const_cast<Component*>(this)->root(); }

    // The component's name as declared in the .dil, e.g. "MainScreen".
    virtual const char* type_name() const = 0;

#if defined(DIL_HOOKS)
    // This component's properties, callbacks and elements by name, for a host
    // that never saw its C++ type: the preview's panel edits through it, a hot
    // reload carries values across with it, and dil::test::Screen<T> resolves
    // #id/role:/name: selectors and Spy through it (which
    // reuses these tables under -DDIL_TEST_HOOKS rather than inventing its
    // own). A device build defines neither, so it has neither the tables nor
    // this vtable slot.
    virtual const TypeInfo* type_info() const = 0;
#endif
};

// A holder reads property `p` of instance `t` (a binding, an on<Prop>Changed
// written on the instance): dilc's generated code says so as it makes the
// instance. Only a component with a property a fast animation moves has
// dil_heard_(); for every other this is nothing, chosen when compiling
// ("Fast frames" below; dilc review 2026-10-21).
template <class T>
auto heard_impl(T& t, const char* p, int) -> decltype(t.dil_heard_(p), void())
{
    t.dil_heard_(p);
}
template <class T>
void heard_impl(T&, const char*, long)
{
}
template <class T>
void heard(T& t, const char* p)
{
    heard_impl(t, p, 0);
}

//-----------------------------------------------------------------------------
// String building, for interpolated bindings such as "Count: {count}"
//-----------------------------------------------------------------------------

void append(std::string& s, const char* v);
void append(std::string& s, const std::string& v);
void append(std::string& s, int v);
void append(std::string& s, float v);
void append(std::string& s, double v);
void append(std::string& s, bool v);
void append(std::string& s, Color v);

//-----------------------------------------------------------------------------
// Arithmetic DIL defines and C++ does not, for generated statements
//-----------------------------------------------------------------------------

// `%`. The sign follows the dividend, as in C++ and JavaScript. An int taken
// modulo 0 is 0 rather than a crash; a real one is NaN, as fmodf makes it.
// 0 for a zero divisor, and for -1 without dividing: INT_MIN % -1 traps on x86.
inline int   mod(int a, int b)     { return b != 0 && b != -1 ? a % b : 0; }
inline float mod(float a, float b) { return fmodf(a, b); }
inline double mod(double a, double b) { return fmod(a, b); }

// `/` over a divisor written as a constant: `0 / 0` and `1 / (2 - 2)` are NaN
// and Infinity, as in JavaScript, where C++ written as `0.0 / 0.0` is a
// division by zero the compiler refuses (MSVC C2124).
inline double fdiv(double a, double b) { return a / b; }

// A real as a condition, JavaScript's truthiness: NaN is false, as 0 is.
inline bool truthy(double x) { return x != 0 && x == x; }

// `<<`, `>>` and `>>>`, JavaScript's: the count is taken modulo 32 and the bits
// are those of a 32-bit value. `>>>` is unsigned, so its answer may pass an
// int's range and is a real -- shr_int is the form sema picks when a constant
// count of 1 to 31 keeps it inside.
inline int   shl(int a, int b)     { return (int)((uint32_t)a << ((uint32_t)b & 31)); }
inline int   sar(int a, int b)     { return a >> ((uint32_t)b & 31); }
inline double shr(int a, int b)    { return (double)((uint32_t)a >> ((uint32_t)b & 31)); }
inline int   shr_int(int a, int b) { return (int)((uint32_t)a >> ((uint32_t)b & 31)); }

// Math.floor, ceil, round and trunc: the conversions from real to int, which
// DIL never makes implicitly. round_i takes halves up, as JavaScript does.
// A value past what an int holds stops at the nearest end, and NaN is 0: a
// plain (int) cast of either is undefined in C++ (x86 and ARM disagree).
inline int sat_i(double f)
{
    if (!(f == f))
        return 0;
    if (f >= 2147483648.0)
        return 2147483647;
    if (f <= -2147483648.0)
        return -2147483647 - 1;
    return (int)f;
}
inline int sat_i(float f) { return sat_i((double)f); }
// A .dil's real is a double (dilc review 2026-10-28); the float forms stay for
// what the runtime itself rounds.
inline int floor_i(double v) { return sat_i(floor(v)); }
inline int ceil_i(double v)  { return sat_i(ceil(v)); }
inline int round_i(double v)
{
    // v + 0.5 would itself round once v is past 2^52.
    const double f = floor(v);
    return sat_i(v - f >= 0.5 ? f + 1.0 : f);
}
inline int trunc_i(double v) { return sat_i(v); }
inline int floor_i(float v) { return floor_i((double)v); }
inline int ceil_i(float v)  { return ceil_i((double)v); }
inline int round_i(float v) { return round_i((double)v); }
inline int trunc_i(float v) { return trunc_i((double)v); }

// Math.min, max and abs. Functions rather than the usual macro-shaped ternary,
// so an argument with a call in it is evaluated once.
// A real one as JavaScript's: NaN in, NaN out (Math.max(NaN, 1) was 1), and
// -0 below 0 (dilc review 2026-10-28b).
inline int   min_of(int a, int b)     { return a < b ? a : b; }
inline double min_of(double a, double b)
{
    if (a != a || b != b)
        return a + b;   // NaN
    if (a == b)
        return std::signbit(a) ? a : b;
    return a < b ? a : b;
}
inline float min_of(float a, float b) { return (float)min_of((double)a, (double)b); }
inline int   max_of(int a, int b)     { return a > b ? a : b; }
inline double max_of(double a, double b)
{
    if (a != a || b != b)
        return a + b;   // NaN
    if (a == b)
        return std::signbit(a) ? b : a;
    return a > b ? a : b;
}
inline float max_of(float a, float b) { return (float)max_of((double)a, (double)b); }
// A .dil's list<real> -- doubles -- as the floats the runtime's own lists of
// numbers hold (a dash pattern, a canvas's line dash).
inline std::vector<float> floats(const std::vector<double>& v)
{
    std::vector<float> out(v.size());
    for (size_t i = 0; i < v.size(); ++i)
        out[i] = (float)v[i];
    return out;
}

// INT_MIN has no positive int: it stays itself, as an int's sums wrap (dilc
// review 2026-10-28), rather than -INT_MIN's undefined behaviour.
inline int   abs_of(int v)            { return v < 0 ? (int)(0u - (uint32_t)v) : v; }
inline float abs_of(float v)          { return v < 0.0f ? -v : v; }
inline double abs_of(double v)        { return v < 0.0 ? -v : v; }

// Math.cbrt: a cube of a whole number gives that number. libm's cbrt() may be
// a unit in the last place off (glibc 2.43: cbrt(27) is 3.0000000000000004).
inline double cbrt_of(double v)
{
    const double r = std::cbrt(v), n = std::nearbyint(r);
    return n * n * n == v ? n : r;
}

//-----------------------------------------------------------------------------
// list<T>
//-----------------------------------------------------------------------------
//
// An out-of-range index reads the type's default and writes nothing, rather
// than crash. A preview build also records it with the .dil line, for the
// panel to show; a device build records nothing.

#if defined(DIL_HOOKS)
void index_out_of_range(int line, int index, int size);   // dil_reflect.cpp
#else
inline void index_out_of_range(int, int, int) {}
#endif

template <class T>
const T& at(const std::vector<T>& v, int i, int line)
{
    if (i >= 0 && (size_t)i < v.size())
        return v[(size_t)i];
    index_out_of_range(line, i, (int)v.size());
    static const T fallback{};
    return fallback;
}

// For an enum, whose default is its first value, which need not be 0.
template <class T>
T at_or(const std::vector<T>& v, int i, int line, T fallback)
{
    if (i >= 0 && (size_t)i < v.size())
        return v[(size_t)i];
    index_out_of_range(line, i, (int)v.size());
    return fallback;
}

// Where a write through an index goes, or null when there is nowhere.
template <class T>
T* at_ptr(std::vector<T>& v, int i, int line)
{
    if (i >= 0 && (size_t)i < v.size())
        return &v[(size_t)i];
    index_out_of_range(line, i, (int)v.size());
    return nullptr;
}

// std::vector<bool> keeps bits rather than bools, so there is no bool* to hand
// out: a write through an index into a list<bool> goes through this instead.
struct BitPtr
{
    std::vector<bool>* v = nullptr;
    size_t             i = 0;

    explicit operator bool() const { return v != nullptr; }
    std::vector<bool>::reference operator*() const { return (*v)[i]; }
};

inline BitPtr at_ptr(std::vector<bool>& v, int i, int line)
{
    if (i >= 0 && (size_t)i < v.size())
        return BitPtr{ &v, (size_t)i };
    index_out_of_range(line, i, (int)v.size());
    return BitPtr{};
}

// A map<K,V> read: JS-style, a miss answers V's default
// rather than logging an out-of-range read -- looking up a key that is not
// there is routine (`activeNotes[n] === true`), not the bug a list's
// out-of-bounds index would be.
// The key is the map's own key type, named rather than deduced: `m["apples"]`
// hands a `const char*` to a map<std::string, V>, and a K deduced from both
// the map and the literal matched neither.
template <class K, class V>
V map_get(const std::map<K, V>& m, const typename std::map<K, V>::key_type& k)
{
    const auto it = m.find(k);
    return it == m.end() ? V{} : it->second;
}

// Where a write through a map key goes: always succeeds (insert-or-find, as
// `operator[]` does), so unlike `at_ptr` there is no out-of-range case --
// path_write() still wraps the result in the same `if (auto ...)` shape a
// list's write does, which this satisfies trivially.
template <class K, class V>
V* map_ptr(std::map<K, V>& m, const typename std::map<K, V>::key_type& k)
{
    return &m[k];
}

// The same, telling `added` when the key is new: the map changed even when
// the value written is the one the new key starts with (`m["k"] = 0`), which
// the write's own `*p != v` test cannot see (dilc review 2026-10-28).
template <class K, class V>
V* map_ptr(std::map<K, V>& m, const typename std::map<K, V>::key_type& k, bool* added)
{
    const auto r = m.try_emplace(k);
    if (r.second)
        *added = true;
    return &r.first->second;
}

template <class T>
bool remove_at(std::vector<T>& v, int i, int line)
{
    if (i >= 0 && (size_t)i < v.size())
    {
        v.erase(v.begin() + i);
        return true;
    }
    index_out_of_range(line, i, (int)v.size());
    return false;
}

// xs.insert(i, v): `v` at `i`, what was there and after it one further on.
// `i` is 0 .. the list's length (which is append); any other index is said
// and nothing is put in.
template <class T, class V>
bool insert_at(std::vector<T>& v, int i, const V& value, int line)
{
    if (i >= 0 && (size_t)i <= v.size())
    {
        v.insert(v.begin() + i, value);
        return true;
    }
    index_out_of_range(line, i, (int)v.size());
    return false;
}

//-----------------------------------------------------------------------------
// Dirty bits
//-----------------------------------------------------------------------------
//
// One bit per reactive slot. dilc computes the *transitive* set of slots that
// a write invalidates and emits it as a constant mask, so marking dirty is a
// straight OR -- there is no dependency walk at run time.

template <int NW>
struct Bits
{
    uint64_t w[NW] = {};

    // False only when no word has a bit set: every write sets it, and a clear
    // that leaves nothing takes it back. A clean set answers the questions
    // below without reading its words.
    bool maybe = false;

    void set_all()                  { for (int i = 0; i < NW; ++i) w[i] = ~0ull; maybe = true; }
    void clear()                    { for (int i = 0; i < NW; ++i) w[i] = 0ull; maybe = false; }
    void or_mask(const uint64_t* m) { for (int i = 0; i < NW; ++i) w[i] |= m[i]; maybe = true; }
    // A mask dilc writes sparse (a slot's kM table): { n, word, bits, word,
    // bits, ... }, only the words with a bit set -- or, when that would be
    // longer, ~0 and then every word -- or, when that is shorter still,
    // kMaskRuns, a count, then { first word, words, bits } per run of equal
    // words: a long chain of bindings is mostly whole words of ones, and its
    // masks were n*n/64 words written out (dilc review 2026-11-01).
    static constexpr uint64_t kMaskRuns = ~0ull - 1;
    void or_sparse(const uint64_t* m)
    {
        if (m[0] == ~0ull)
        {
            or_mask(m + 1);
            return;
        }
        if (m[0] == kMaskRuns)
        {
            for (uint64_t r = 0; r < m[1]; ++r)
            {
                const uint64_t* q = m + 2 + 3 * r;
                for (uint64_t k = 0; k < q[1]; ++k)
                    w[q[0] + k] |= q[2];
            }
            maybe = true;
            return;
        }
        for (uint64_t i = 0; i < m[0]; ++i)
            w[m[1 + 2 * i]] |= m[2 + 2 * i];
        maybe = true;
    }

    bool test(int i) const { return (w[i >> 6] >> (i & 63)) & 1ull; }
    void set(int i)        { w[i >> 6] |= 1ull << (i & 63); maybe = true; }

    // These fold every word rather than stopping at the first that answers:
    // a loop without an early exit is one the compiler vectorises, and they
    // are asked of every copy at every flush level.
    bool any() const
    {
        if (!maybe)
            return false;
        uint64_t acc = 0;
        for (int i = 0; i < NW; ++i)
            acc |= w[i];
        return acc != 0;
    }

    bool intersects(const uint64_t* m) const
    {
        if (!maybe)
            return false;
        uint64_t acc = 0;
        for (int i = 0; i < NW; ++i)
            acc |= w[i] & m[i];
        return acc != 0;
    }

    void clear_mask(const uint64_t* m)
    {
        uint64_t acc = 0;
        for (int i = 0; i < NW; ++i)
        {
            w[i] &= ~m[i];
            acc |= w[i];
        }
        maybe = acc != 0;
    }

    bool intersects_both(const uint64_t* a, const uint64_t* b) const
    {
        if (!maybe)
            return false;
        uint64_t acc = 0;
        for (int i = 0; i < NW; ++i)
            acc |= w[i] & a[i] & b[i];
        return acc != 0;
    }
};

// A generated instance's dirty bits: every write marks its Wake as well.
template <int NW>
struct DirtyBits : Bits<NW>
{
    Wake* wake;

    explicit DirtyBits(Wake* w) : wake(w) {}

    void set_all()                    { Bits<NW>::set_all(); wake->mark(); }
    void or_mask(const uint64_t* m)   { Bits<NW>::or_mask(m); wake->mark(); }
    void or_sparse(const uint64_t* m) { Bits<NW>::or_sparse(m); wake->mark(); }
    void set(int i)                   { Bits<NW>::set(i); wake->mark(); }
};

// A generated instance's "the layout must run": set, it marks the Wake.
struct LayoutFlag
{
    Wake* wake;
    bool  on;

    LayoutFlag(Wake* w, bool v) : wake(w), on(v) {}
    LayoutFlag& operator=(bool v)
    {
        on = v;
        if (v)
            wake->mark();
        return *this;
    }
    operator bool() const { return on; }
};

} // namespace dil

// The handlers a screen writes: TapHandler and the rest, and MouseArea, which is
// an Item and so has to come after one.
#include "dil/runtime/dil_handlers.h"

// MultiPointTouchArea: also an Item, so it comes after one too.
#include "dil/runtime/dil_touch.h"

// A copy's memory, kept for the next one, and what Component::create() takes.
#include "dil/runtime/dil_pool.h"

namespace dil {

// One pool per generated class, for what is created while running. Never
// destroyed: a component destroyed at exit gives its instances back to it.
template <class T>
Pool<T>& pool_of()
{
    static Pool<T>* p = new Pool<T>();
    return *p;
}

template <class T>
void drop_created(Instance* i)
{
    pool_of<T>().drop(static_cast<T*>(i));
}

// A root a host builds through Component& (Component::build()): `c`, its
// build() reachable from there. Names C's build() once, so the linker keeps
// only the frame drivers of components something runs as a screen.
template <class C>
void build_as_(Component& c, Ctx& x)
{
    static_cast<C&>(c).build(x);
}
template <class C>
C* rooted(C* c)
{
    c->dil_build_fn_ = &build_as_<C>;
    return c;
}

template <class T>
Handle<T> Component::create(Item& container, int index)
{
    T* t = pool_of<T>().make();
    return Handle<T>(dil_created_.add(t, container, index, &drop_created<T>));
}

} // namespace dil

// Flickable, the ScrollView built on it, and their bars.
#include "dil/runtime/dil_flick.h"

// Focus, Keys, KeyNavigation, FocusScope and Shortcut.
#include "dil/runtime/dil_focus.h"

// Accessible.* and the accessibility tree.
#include "dil/runtime/dil_a11y.h"

// TextInput, and the buffer, validators and font interface it is built on.
#include "dil/runtime/dil_text_edit.h"

// Shape and ShapePath, on the path module in dil/render.
#include "dil/runtime/dil_shape.h"

// RectangularGlow.
#include "dil/runtime/dil_glow.h"

// RectangularShadow, and a Rectangle's layer shadow drawn without the layer.
#include "dil/runtime/dil_rect_shadow.h"

// MultiEffect and the layer.effect kinds drawn as nested layers.
#include "dil/runtime/dil_effects.h"

// DocumentPage: an HTML chapter, laid out and paginated for a reader
// does (dil::doc, dil/doc/dil_doc.h). An app's reader is built on it.
#include "dil/runtime/dil_document_page.h"
