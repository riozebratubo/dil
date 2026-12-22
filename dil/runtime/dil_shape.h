// DIL - Shape and ShapePath. Included from dil.h, after Item.
//
// Shapes module, less what it does with a scene graph: a Shape is an item
// holding one or more ShapePaths, and a ShapePath is a filled and stroked path
// built out of elements. The geometry is DIL's own -- dil/render/dil_path.cpp
// flattens the curves, strokes the outline and cuts the fill into triangles --
// and a screen with no Shape in it links none of it.
//
// A path's coordinates are the Shape's own, in dp, with 0,0 at its top-left
// corner.
//
// Both lists hold pointers, for the reason `transform:` does: each step is an
// object of its own in the generated class, which is what lets its numbers be
// bindings and be animated.
#pragma once

#include "dil/render/dil_gradient.h"
#include "dil/render/dil_path.h"

namespace dil {

//-----------------------------------------------------------------------------
// The elements a path is written with
//-----------------------------------------------------------------------------

// One element of a path. All of them are one struct rather than a class each: a
// step is a value a binding writes into, never something laid out or drawn on
// its own, and dilc knows which fields each kind reads.
struct PathStep;

// What adds one of the elements only some screens write:
// PathAngleArc, PathRectangle, PathPolyline, PathMultiline, PathCurve and
// PathText. dilc sets `ext` to the one function the element needs, so each is
// linked only by a screen that writes it. `next` is the element after this one
// (PathCurve reads it), or null.
using PathStepFn = void (*)(Path& out, const PathStep& s, const PathStep* next, float scale,
                            Vec2 origin);

struct PathStep
{
    enum class Kind : uint8_t { Move, Line, Quad, Cubic, Arc, Svg, Ext };

    Kind       kind = Kind::Line;
    PathStepFn ext  = nullptr;   // Ext only

    float x = 0.0f, y = 0.0f;           // where it ends

    float control_x = 0.0f, control_y = 0.0f;     // Quad
    float control1_x = 0.0f, control1_y = 0.0f;   // Cubic
    float control2_x = 0.0f, control2_y = 0.0f;

    // Arc, as PathArc has it: two radii, how far the ellipse is turned,
    // whether the long way round is meant, and which way it is swept.
    float radius_x = 0.0f, radius_y = 0.0f;
    float x_axis_rotation = 0.0f;
    bool  use_large_arc   = false;
    bool  sweep_clockwise = true;

    std::string svg;   // Svg only

    // PathAngleArc: a centre, the radii above, and the angles in degrees,
    // clockwise from three o'clock.
    float center_x = 0.0f, center_y = 0.0f;
    float start_angle = 0.0f, sweep_angle = 0.0f;
    bool  move_to_start = true;

    // PathRectangle: at (x, y); a corner radius below zero is "use `radius`".
    float width = 0.0f, height = 0.0f, radius = 0.0f;
    float top_left_radius = -1.0f, top_right_radius = -1.0f;
    float bottom_left_radius = -1.0f, bottom_right_radius = -1.0f;
    bool  bevel = false;
    // strokeAdjustment: the rectangle drawn in by half of it on every side,
    // so a stroke that wide lands inside (x, y, width, height).
    float stroke_adjustment = 0.0f;

    // PathPolyline and PathMultiline, in dp (a list is not scaled on its way
    // in, as a single length is).
    std::vector<Point>              points;
    std::vector<std::vector<Point>> lines;

    // PathText: the string at (x, y), the top of its box, in this font.
    std::string text;
    std::string font_family;
    float       pixel_size  = 0.0f;   // px, scaled; 0 is the default size
    int         font_weight = 400;
    bool        font_bold   = false;
    bool        font_italic = false;
};

// The ext functions dilc points PathStep::ext at, one per element kind. Each
// its own translation unit.
void path_step_angle_arc(Path& out, const PathStep& s, const PathStep* next, float scale, Vec2 origin);
void path_step_rectangle(Path& out, const PathStep& s, const PathStep* next, float scale, Vec2 origin);
void path_step_polyline(Path& out, const PathStep& s, const PathStep* next, float scale, Vec2 origin);
void path_step_multiline(Path& out, const PathStep& s, const PathStep* next, float scale, Vec2 origin);
void path_step_curve(Path& out, const PathStep& s, const PathStep* next, float scale, Vec2 origin);
void path_step_text(Path& out, const PathStep& s, const PathStep* next, float scale, Vec2 origin);

// A PathAttribute or a PathPercent, applying where the path has got to when it
// is written. A PathView reads them; a ShapePath holds a PathPercent and
// ignores it.
struct PathMark
{
    int   attribute = -1;   // which of the view's attributes; -1 for a PathPercent
    float value     = 0.0f;
};

// One element added to `out`, its points moved by `origin`. `scale` is device
// pixels per dp, for the numbers inside an SVG string, which nothing scaled.
// `next` is the element after it, which a PathCurve looks ahead to.
void add_path_step(Path& out, const PathStep& s, float scale, Vec2 origin,
                   const PathStep* next = nullptr);

// Whether two elements would add the same points.
bool same_path_step(const PathStep& a, const PathStep& b);

//-----------------------------------------------------------------------------
// Gradients
//-----------------------------------------------------------------------------

// `fillGradient: LinearGradient { }` (or RadialGradient, ConicalGradient):
// ShapeGradient, one struct for the three as PathStep is for the
// elements. Lengths are in px, scaled by dilc, from the Shape's top-left.
struct ShapeGradient
{
    GradientKind   kind   = GradientKind::Linear;
    GradientSpread spread = GradientSpread::Pad;

    float x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;              // Linear
    float center_x = 0.0f, center_y = 0.0f, center_radius = 0.0f;  // Radial, Conical
    float focal_x = 0.0f, focal_y = 0.0f, focal_radius = 0.0f;     // Radial
    float angle = 0.0f;                                            // Conical

    std::vector<GradientStopDef*> stops;
};

// Copies `stops` into `out` (at most GradientDef::kMaxStops), in the order
// written: what every gradient drawn through dil_gradient.h starts from.
int gradient_stops(const std::vector<GradientStopDef*>& stops, GradientStop* out);

//-----------------------------------------------------------------------------
// ShapePath
//-----------------------------------------------------------------------------

// Painted by the Shape holding it, in the order the paths were written.
//
// An Item that is never laid out, painted or tapped (`no_layout`, as a Timer
// is), so that a repeated block can make one: `for op in ops { ShapePath {
// ... } }` inside a Shape puts each copy among the Shape's children, as a block
// does in any container, and the Shape paints them after the ones written
// once. A ShapePath written once is not a child; it is on the Shape's `paths`.
class ShapePath : public Item
{
public:
    ShapePath() { no_layout = true; }

    void paint(const Ctx&) override {}

    // Where the path starts, before the first element moves it.
    float start_x = 0.0f, start_y = 0.0f;

    // Defaults: both white, and a hairline stroke.
    Color    fill_color   = Color::rgba(255, 255, 255, 255);
    Color    stroke_color = Color::rgba(255, 255, 255, 255);
    float    stroke_width = 1.0f;
    Cap      cap_style    = Cap::Flat;
    Join     join_style   = Join::Miter;
    float    miter_limit  = 2.0f;   // a pen's: miter_from_pen()
    FillRule fill_rule    = FillRule::OddEven;

    // strokeStyle: ShapePath.DashLine, and the pattern and offset in stroke
    // widths. `dasher` is set by dilc only where a screen
    // dashes a stroke, so nothing else links the dasher.
    bool               dashed = false;
    std::vector<float> dash_pattern{ 4.0f, 2.0f };
    float              dash_offset = 0.0f;
    void (*dasher)(const ShapePath& sp, const Path& in, Path& out) = nullptr;

    std::vector<PathStep*> steps;

    // fillGradient: drawn instead of fillColor when set.
    // `gradient_fill` is set by dilc with it, so only a screen that fills a
    // path with a gradient links the gradient shader.
    ShapeGradient* fill_gradient = nullptr;
    void (*gradient_fill)(const Ctx& c, const ShapePath& sp, const Path& p, FillRule rule,
                          Vec2 origin) = nullptr;

    // Rebuilds the flattened path if anything it was built from has changed.
    // `scale` is device pixels per dp. The points are in the Shape's own
    // pixels, its top-left at (0, 0): the Shape draws them under a
    // translation, so moving it rebuilds nothing.
    //
    // Compared field by field rather than through a dirty flag, because a
    // binding writes straight into the step and there would be nothing left to
    // set one. A path is a handful of numbers, and this is a handful of
    // compares against them.
    const Path& flattened(float scale) const;

    // What the fill is drawn from: the flattened path, or -- when its contours
    // cross -- the outline split_crossings() made of it, kept until the path
    // changes. `rule` is then OddEven, whatever fill_rule says.
    const Path& fill_outline(float scale, FillRule& rule) const;

    // The dashed runs, kept until the path or the pattern changes.
    const Path& dashed_path(float scale) const;

    // What the fill and the stroke tessellated to, kept between frames
    // (Shape::paint): replayed while what they were made from holds.
    struct Mesh
    {
        DrawRecording rec;
        bool          valid    = false;
        bool          disabled = false;   // drew what a recording cannot carry
        uint32_t      gen = 0, fill = 0, stroke = 0, dash_gen = 0;
        float         width = 0.0f, miter = 0.0f, opacity = 0.0f, fringe = 0.0f;
        uint8_t       cap = 0, join = 0, rule = 0;
        bool          dashed = false;
    };
    mutable Mesh mesh_;
    uint32_t     built_gen() const { return built_gen_; }
    uint32_t     dash_rev() const { return dash_rev_; }

protected:
    Size measure_content(const Ctx&, Constraints) override { return { 0.0f, 0.0f }; }

private:
    mutable std::vector<PathStep> built_;
    mutable Path                  path_;
    mutable float                 built_scale_   = -1.0f;
    mutable float                 built_start_x_ = 0.0f, built_start_y_ = 0.0f;
    mutable uint32_t              built_gen_ = 0;   // bumped on each rebuild

    mutable Path     split_;
    mutable uint32_t split_gen_  = 0;
    mutable int8_t   split_rule_ = -1;
    mutable bool     split_used_ = false;

    mutable Path               dash_;
    mutable uint32_t           dash_gen_ = 0;
    mutable uint32_t           dash_rev_ = 0;   // bumped on each re-dash
    mutable std::vector<float> dash_pat_built_;
    mutable float              dash_off_built_ = 0.0f, dash_w_built_ = -1.0f;
};

// The dasher dilc points ShapePath::dasher at (dil_shape_dash.cpp).
void shape_path_dash(const ShapePath& sp, const Path& in, Path& out);

//-----------------------------------------------------------------------------
// Shape
//-----------------------------------------------------------------------------

// A container only so that a repeated block has somewhere to put its copies:
// its children are the repeated ShapePaths (dilc lets nothing else in), and it
// paints them itself, after `paths`, in the order they are held.
class Shape : public ItemContainer
{
public:
    Shape()
    {
        // A Shape is a window onto coordinates rather than a box around
        // anything: it has no natural size, so it fills what it is given.
        w_mode = SizeMode::Fill;
        h_mode = SizeMode::Fill;
    }

    // Written by the generated code, one per ShapePath written once, in order.
    std::vector<ShapePath*> paths;

    // Shape also has `asynchronous` and `vendorExtensionsEnabled`, which
    // mean nothing here.
    //
    // containsMode: Shape.FillContains. Set by dilc only then:
    // a tap on the Shape's box but outside every ShapePath's fill does not
    // reach the handlers written inside it.
    bool (*contains_fn)(const Shape& s, Vec2 p) = nullptr;

    // preferredRendererType: Shape.CurveRenderer, the GPU path renderer:
    // dilc points this at fill_path_stencil(), and every colour fill is drawn
    // by stencil and cover -- no crossings split, nothing cut into triangles
    // on the CPU. A gradient fill is drawn as before.
    void (*stencil_fill)(DrawList& dl, const Path& p, uint32_t col, FillRule rule) = nullptr;

    void paint(const Ctx& c) override;
    void hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;

private:
    friend bool shape_fill_contains(const Shape& s, Vec2 p);
    float last_scale_ = 1.0f;   // the scale the paths were last flattened at
};

// What dilc points Shape::contains_fn at (dil_shape_hit.cpp).
bool shape_fill_contains(const Shape& s, Vec2 p);

// What dilc points ShapePath::gradient_fill at (dil_shape_ext.cpp).
void shape_gradient_fill(const Ctx& c, const ShapePath& sp, const Path& p, FillRule rule, Vec2 origin);

//-----------------------------------------------------------------------------
// LinearGradient, RadialGradient, ConicalGradient as items
//-----------------------------------------------------------------------------

// The three gradient items: a box filled with
// `gradient: Gradient { }` along a line, round a centre or about it. One class;
// `kind` says which. Positions are in dp in the item's own coordinates, scaled
// where it paints. (Their `source`, a mask, is not taken: an OpacityMask over
// the item says the same.)
class GradientItem : public Item
{
public:
    GradientKind kind = GradientKind::Linear;

    GradientDef* gradient = nullptr;

    // LinearGradient: from `start` to `end`; `end` left unset (the sentinel
    // below) is the bottom-left corner.
    Point start{};
    Point end{ -1e30f, -1e30f };

    // RadialGradient and ConicalGradient: the centre's offset from the item's.
    float horizontal_offset = 0.0f, vertical_offset = 0.0f;
    // RadialGradient's ellipse, and its turn; ConicalGradient's start angle
    // (straight up at 0, clockwise). A radius left unset (the
    // sentinel) is the item's width or height.
    float horizontal_radius = -1e30f, vertical_radius = -1e30f;
    float angle = 0.0f;

    void paint(const Ctx& c) override;

protected:
    Size measure_content(const Ctx&, Constraints) override { return { 0.0f, 0.0f }; }
};

} // namespace dil
