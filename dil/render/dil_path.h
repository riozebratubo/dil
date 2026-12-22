// DIL - paths: building one, stroking it, and filling it.
//
// Everything a Shape needs that the draw list does not already have. It is its
// own translation unit because a screen with no Shape in it should link neither
// the tessellator nor the stroker, and nothing else here refers to them.
//
// Coordinates are the draw list's: pixels, in whatever space the current
// transform maps from.
#pragma once

#include "dil/render/dil_draw.h"

#include <math.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace dil {

// How a stroke ends, and how it turns a corner. The names, minus the styles
// that are about dashes rather than geometry.
enum class Cap  : uint8_t { Flat, Square, Round };
enum class Join : uint8_t { Miter, Bevel, Round };

// Which side of a crossing counts as inside, when a path has more than one
// contour. They are OddEvenFill and WindingFill.
enum class FillRule : uint8_t { OddEven, Winding };

//-----------------------------------------------------------------------------
// A path
//-----------------------------------------------------------------------------
//
// Flattened as it is built: curves become line segments at a tolerance given
// once, so everything downstream sees points and nothing else. One `Path` can
// hold several contours -- every `move_to` starts another.

class Path
{
public:
    // The greatest distance a flattened curve may stray from the true one, in
    // pixels. A quarter of a pixel is under what anyone can see and keeps the
    // segment counts low.
    void  set_tolerance(float px) { tol_ = px > 0.001f ? px : 0.001f; }
    float tolerance() const       { return tol_; }

    // Contours that meet at points without crossing: what split_crossings()
    // writes, where every crossing of the path it was given is a corner of
    // two of them. fill_path() then cuts the fill a band of y at a time
    // rather than by ear clipping, which takes a ring's points for distinct.
    void set_touching(bool on) { touching_ = on; }
    bool touching() const      { return touching_; }

    void clear();
    bool empty() const { return starts_.empty(); }

    void move_to(Vec2 p);
    void line_to(Vec2 p);
    void quad_to(Vec2 c, Vec2 p);
    void cubic_to(Vec2 c0, Vec2 c1, Vec2 p);

    // An elliptical arc as SVG writes one: the ellipse's radii, how far it is
    // turned, which of the four arcs between here and `to` is meant, and which
    // way round it is swept.
    void arc_to(Vec2 to, float rx, float ry, float x_rotation_deg,
                bool large_arc, bool sweep);

    // A circular arc about a centre, as the draw list's own path does.
    void arc_centre(Vec2 centre, float radius, float from_deg, float to_deg);

    void close();

    // Where the element before the last one ended: the anchor point before
    // current(), which a Catmull-Rom PathCurve takes its incoming tangent from
    // (the flattened point before current() is a curve's last sample, far too
    // close to be a tangent). Kept by whoever adds elements one at a time,
    // with `by` naming the kind of element that ended at current(): this takes
    // the tangent from the anchor only after another PathCurve.
    void set_prev_anchor(Vec2 p, const void* by = nullptr)
    {
        prev_anchor_ = p;
        prev_by_ = by;
        has_prev_anchor_ = true;
    }
    Vec2        prev_anchor() const { return has_prev_anchor_ ? prev_anchor_ : current(); }
    const void* prev_anchor_by() const { return has_prev_anchor_ ? prev_by_ : nullptr; }

    // Closes a contour that is already built, by index: what a Shape does once
    // it sees that a path ended where it started.
    void close_contour(int i) { closed_[(size_t)i] = 1; }

    Vec2 current() const { return pts_.empty() ? Vec2() : pts_.back(); }
    bool has_current() const { return !pts_.empty() && !starts_.empty(); }

    // The contours, as ranges into one array of points.
    int          contour_count() const { return (int)starts_.size(); }
    const Vec2*  contour(int i) const  { return pts_.data() + starts_[(size_t)i]; }
    int          contour_size(int i) const;
    bool         contour_closed(int i) const { return closed_[(size_t)i] != 0; }
    // A contour of one point that had a line drawn to where it already was:
    // a line of no length, which a round cap shows as a dot. One that is only
    // where a move went is nothing at all.
    bool         contour_dot(int i) const { return dot_[(size_t)i] != 0; }

    // The box every point falls in. Empty when the path is.
    void bounds(Vec2& lo, Vec2& hi) const;

    // What fill_path() found out about this path the last time it filled it
    // -- whether its inset rings fold (see there) -- and what it found it
    // for: a number made from the points, the fringe and the rule. A shape
    // that does not change is filled every frame, and is asked once.
    bool fold_known(uint64_t key, bool& folded) const
    {
        folded = fold_ != 0;
        return fold_key_ == key && fold_ >= 0;
    }
    void set_fold(uint64_t key, bool folded) const
    {
        fold_key_ = key;
        fold_     = folded ? 1 : 0;
    }

private:
    void start_if_needed();

    std::vector<Vec2>    pts_;
    std::vector<int>     starts_;
    std::vector<uint8_t> closed_;
    std::vector<uint8_t> dot_;      // contour_dot()
    float                tol_ = 0.25f;
    Vec2                 prev_anchor_;
    const void*          prev_by_ = nullptr;
    bool                 has_prev_anchor_ = false;
    bool                 touching_ = false;
    mutable int8_t       fold_     = -1;   // fold_known(): -1 not asked yet
    mutable uint64_t     fold_key_ = 0;
};

//-----------------------------------------------------------------------------
// Drawing one
//-----------------------------------------------------------------------------

// Two points of a path closer than this, in pixels, are one point. Float
// coordinates a few hundred pixels out drift by more than a millionth: a
// Canvas ellipse's last cubic ended 6e-6 short of its start, and the segment
// of nothing between them -- a direction of rounding error -- was stroked as
// a miter spike 25 pixels long where a dash ran through it.
constexpr float kSamePoint = 1e-4f;

struct StrokeStyle
{
    float width       = 1.0f;
    Cap   cap         = Cap::Flat;
    Join  join        = Join::Miter;
    float miter_limit = 4.0f;   // SVG's ratio: the miter's length over the width
    // Past the limit, the miter cut off square where the limit reaches along
    // each edge -- the miter join a Canvas draws --
    // rather than bevelled, as a Shape's stroker does in the reference.
    bool  miter_clip  = false;
};

// A pen's miterLimit (ShapePath's, Context2D's) as StrokeStyle::miter_limit.
// A miter is measured from the outer edge where the segment ends to its tip,
// in widths, as the reference strokers measure it: kept while half a width times
// tan(half the turn) is at most `pen` widths, which is the SVG ratio
// sqrt(4 pen^2 + 1). Taken as SVG's, ShapePath's default of 2 bevelled a
// 120-degree turn stays sharp.
inline float miter_from_pen(float pen)
{
    return pen > 0.0f ? sqrtf(4.0f * pen * pen + 1.0f) : 1.0f;
}

// Fills every contour of `p` as one shape, closing any that are open, and
// obeying `rule` where they overlap. Concave contours are ear-clipped; a
// contour that counts as a hole is bridged into the one containing it.
void fill_path(DrawList& dl, const Path& p, uint32_t col, FillRule rule);

// Strokes every contour of `p`.
void stroke_path(DrawList& dl, const Path& p, uint32_t col, const StrokeStyle& s);

// Whether a stroke of `p`, `width` wide, may cover a pixel more than once (it
// crosses itself or another of its contours, runs back beside itself, turns
// tighter than half its width). stroke_path() draws such a place once for
// each part of the line that covers it, which a see-through colour shows; a
// caller that wants the stroke painted as one shape (a Canvas) draws it
// opaque into a layer then. Cautious: yes may be said of one that only comes
// near itself at a sharp corner.
bool stroke_overlaps(const Path& p, float width);

// dil_path_stencil.cpp. Fills `p` as fill_path() does -- every contour closed,
// `rule` where they overlap, crossings and all -- but on the GPU, by stencil
// and cover, into a layer of its own: linear in the points on the CPU however
// the shape winds, for a fill too large or too often changed to cut into
// triangles every frame (Shape.CurveRenderer, Canvas.FramebufferObject).
void fill_path_stencil(DrawList& dl, const Path& p, uint32_t col, FillRule rule);

//-----------------------------------------------------------------------------
// The parts only some screens need
//-----------------------------------------------------------------------------
//
// Each is its own translation unit, reached only from code dilc writes for a
// screen that uses it, so an app that never dashes a stroke or tests a tap
// against a fill links none of it.

// dil_path_dash.cpp. Cuts every contour of `in` into the runs a dash pattern
// draws, as open contours in `out` (cleared first). `pattern` alternates on and
// off lengths in pixels, starting with on; `offset` is how far into the
// pattern the first contour starts. A run of no length becomes a contour a
// hair long in the direction of travel, so a round or square cap still draws
// it as a dot. A closed contour whose pattern is on across the point it was
// closed at comes out as one run through that point.
void dash_path(const Path& in, const float* pattern, int count, float offset, Path& out);

// dil_path_split.cpp. When contours of `in` cross one another or themselves,
// writes into `out` (cleared first) the outline of what `rule` fills, as
// contours that no longer cross, and returns true; that outline is filled
// with FillRule::OddEven. False, with `out` untouched, when nothing crosses
// -- the ordinary case, which fill_path() already gets right.
bool split_crossings(const Path& in, FillRule rule, Path& out);

// dil_path_hit.cpp. Whether `q` is inside the fill of `p` under `rule`, every
// contour taken as closed -- what Shape.FillContains and Context2D's
// isPointInPath() ask.
bool path_fill_contains(const Path& p, Vec2 q, FillRule rule);

// dil_path_text.cpp. `text` in a font, as glyph outlines added to `out`, placed
// so that the top of its box is at `top_left.y` and its pen starts at
// `top_left.x` -- PathText. `px` is the font's pixel size; an empty
// family is the default one. No shaping: one glyph per code point, kerned.
// With `on_baseline`, `top_left` is where the baseline starts instead
// (Context2D's text() and strokeText()), wherever the glyphs' ink reaches.
void add_text_outline(Path& out, const char* family, float px, int weight, bool italic,
                      const char* text, Vec2 top_left, bool on_baseline = false);

//-----------------------------------------------------------------------------
// The SVG path subset
//-----------------------------------------------------------------------------
//
// M m L l H h V v C c S s Q q T t A a Z z, with the numbers written any way SVG
// allows. Returns false and says where it gave up; whatever was read before
// that is still in `out`.

bool parse_svg_path(const char* d, Path& out, std::string* error = nullptr);

} // namespace dil
