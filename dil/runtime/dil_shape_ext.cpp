// DIL - what only some Shapes use: the path elements past the
// first six, dashed strokes and containsMode. See dil_shape.h.
//
// Nothing in the runtime calls any of this. dilc writes the address of each
// function into the element that needs it -- PathStep::ext, ShapePath::dasher,
// Shape::contains_fn -- so with --gc-sections an app links exactly the ones its
// screens write.
#include "dil/runtime/dil.h"

#include <math.h>

namespace dil {

namespace {

constexpr float kPi = 3.14159265358979323846f;

} // namespace

//-----------------------------------------------------------------------------
// PathAngleArc
//-----------------------------------------------------------------------------

void path_step_angle_arc(Path& out, const PathStep& s, const PathStep*, float, Vec2 origin)
{
    const float rx = fabsf(s.radius_x), ry = fabsf(s.radius_y);
    const Vec2  c(origin.x + s.center_x, origin.y + s.center_y);
    const float a0 = s.start_angle * kPi / 180.0f;
    // More than a turn is one turn, as arcTo has it: the arc
    // ends back where it began, not the leftover angle further on (what comes
    // after a sweep of 400 started 40 degrees round from where it should start).
    float sweep = s.sweep_angle;
    sweep = sweep > 360.0f ? 360.0f : (sweep < -360.0f ? -360.0f : sweep);
    const float da = sweep * kPi / 180.0f;

    const Vec2 first(c.x + cosf(a0) * rx, c.y + sinf(a0) * ry);
    // moveToStart false joins the arc to wherever the path was, with a line.
    if (s.move_to_start || !out.has_current())
        out.move_to(first);
    else
        out.line_to(first);

    if (fabsf(da) < 1e-6f)
        return;
    const float r   = rx > ry ? rx : ry;
    const float tol = out.tolerance();
    float step = r > tol ? 2.0f * acosf(1.0f - tol / r) : kPi;
    if (!(step > 0.0001f))
        step = 0.0001f;
    int n = (int)ceilf(fabsf(da) / step);
    n = n < 1 ? 1 : (n > 1024 ? 1024 : n);
    for (int i = 1; i <= n; ++i)
    {
        const float t = a0 + da * ((float)i / (float)n);
        out.line_to(Vec2(c.x + cosf(t) * rx, c.y + sinf(t) * ry));
    }
}

//-----------------------------------------------------------------------------
// PathRectangle
//-----------------------------------------------------------------------------

void path_step_rectangle(Path& out, const PathStep& s, const PathStep*, float, Vec2 origin)
{
    float x = origin.x + s.x, y = origin.y + s.y, w = s.width, h = s.height;
    if (w < 0.0f) { x += w; w = -w; }
    if (h < 0.0f) { y += h; h = -h; }
    // strokeAdjustment : in by half of it,
    // and nothing at all when that leaves no rectangle.
    const float half = s.stroke_adjustment * 0.5f;
    x += half;
    y += half;
    w -= 2.0f * half;
    h -= 2.0f * half;
    if (!(w > 0.0f) || !(h > 0.0f))
        return;

    // Each corner its own radius, or `radius`; none more than half a side.
    const float lim = (w < h ? w : h) * 0.5f;
    auto pick = [&](float own) {
        float r = own >= 0.0f ? own : s.radius;
        r = r < 0.0f ? 0.0f : r;
        return r > lim ? lim : r;
    };
    const float tl = pick(s.top_left_radius), tr = pick(s.top_right_radius);
    const float br = pick(s.bottom_right_radius), bl = pick(s.bottom_left_radius);

    // A corner from `from` (degrees) through a quarter turn, or cut straight
    // across when bevelled.
    auto corner = [&](Vec2 c, float r, float from) {
        if (s.bevel)
        {
            out.line_to(Vec2(c.x + cosf(from * kPi / 180.0f) * r, c.y + sinf(from * kPi / 180.0f) * r));
            out.line_to(Vec2(c.x + cosf((from + 90.0f) * kPi / 180.0f) * r,
                             c.y + sinf((from + 90.0f) * kPi / 180.0f) * r));
            return;
        }
        out.arc_centre(c, r, from, from + 90.0f);
    };

    out.move_to(Vec2(x + tl, y));
    if (tr > 0.0f) corner(Vec2(x + w - tr, y + tr), tr, 270.0f); else out.line_to(Vec2(x + w, y));
    if (br > 0.0f) corner(Vec2(x + w - br, y + h - br), br, 0.0f); else out.line_to(Vec2(x + w, y + h));
    if (bl > 0.0f) corner(Vec2(x + bl, y + h - bl), bl, 90.0f); else out.line_to(Vec2(x, y + h));
    if (tl > 0.0f) corner(Vec2(x + tl, y + tl), tl, 180.0f); else out.line_to(Vec2(x, y));
    out.close();
    // PathRectangle leaves the current point where its outline began:
    // the end of the top-left corner on the top side (the corner itself only
    // when that one is square), which is where a PathLine after it starts.
    out.move_to(Vec2(x + tl, y));
}

//-----------------------------------------------------------------------------
// PathPolyline and PathMultiline
//-----------------------------------------------------------------------------

namespace {

void polyline(Path& out, const std::vector<Point>& pts, float k, Vec2 origin)
{
    if (pts.size() < 2)
        return;
    out.move_to(Vec2(origin.x + pts[0].x * k, origin.y + pts[0].y * k));
    for (size_t i = 1; i < pts.size(); ++i)
        out.line_to(Vec2(origin.x + pts[i].x * k, origin.y + pts[i].y * k));
}

} // namespace

void path_step_polyline(Path& out, const PathStep& s, const PathStep*, float scale, Vec2 origin)
{
    polyline(out, s.points, scale > 0.0f ? scale : 1.0f, origin);
}

void path_step_multiline(Path& out, const PathStep& s, const PathStep*, float scale, Vec2 origin)
{
    for (const std::vector<Point>& l : s.lines)
        polyline(out, l, scale > 0.0f ? scale : 1.0f, origin);
}

//-----------------------------------------------------------------------------
// PathCurve
//-----------------------------------------------------------------------------

// A Catmull-Rom spline through consecutive PathCurve points:
// each piece runs from the current point to this one, its tangents taken from
// the points either side -- the previous PathCurve's start, and the next
// PathCurve's end -- and becomes a cubic. Where there is no PathCurve on one
// side, the end's own point stands in for it, so the curve leaves and arrives
// straight.
void path_step_curve(Path& out, const PathStep& s, const PathStep* next, float, Vec2 origin)
{
    const Vec2 p2(origin.x + s.x, origin.y + s.y);
    if (!out.has_current())
    {
        out.move_to(p2);
        return;
    }
    const Vec2 p1 = out.current();
    const bool after_curve = out.prev_anchor_by() == reinterpret_cast<const void*>(&path_step_curve);
    const Vec2 p0 = after_curve ? out.prev_anchor() : p1;
    const Vec2 p3 = next && next->kind == PathStep::Kind::Ext && next->ext == &path_step_curve
                        ? Vec2(origin.x + next->x, origin.y + next->y)
                        : p2;
    const Vec2 c1(p1.x + (p2.x - p0.x) / 6.0f, p1.y + (p2.y - p0.y) / 6.0f);
    const Vec2 c2(p2.x - (p3.x - p1.x) / 6.0f, p2.y - (p3.y - p1.y) / 6.0f);
    out.cubic_to(c1, c2, p2);
}

//-----------------------------------------------------------------------------
// PathText
//-----------------------------------------------------------------------------

void path_step_text(Path& out, const PathStep& s, const PathStep*, float, Vec2 origin)
{
    // pixel_size came through scaled, like every length.
    add_text_outline(out, s.font_family.c_str(), s.pixel_size,
                     s.font_bold && s.font_weight < 700 ? 700 : s.font_weight, s.font_italic,
                     s.text.c_str(), Vec2(origin.x + s.x, origin.y + s.y));
}

//-----------------------------------------------------------------------------
// Dashes
//-----------------------------------------------------------------------------

void shape_path_dash(const ShapePath& sp, const Path& in, Path& out)
{
    // The pattern and offset are in stroke widths; a hairline (0) counts as
    // one pixel wide, as the reference has it.
    const float w = sp.stroke_width > 0.0f ? sp.stroke_width : 1.0f;
    float pat[64];
    int   n = 0;
    for (float v : sp.dash_pattern)
    {
        if (n == 63)
            break;
        pat[n++] = v * w;
    }
    if (n == 0)
    {
        // An empty pattern is a solid line.
        out = in;
        return;
    }
    // An odd one is made even with a gap of one width, as setDashPattern
    // does ("Pattern not of even length"), rather than repeated twice over as
    // the canvas's setLineDash() is: [3] is 3 on and 1 off.
    if (n & 1)
        pat[n++] = w;
    dash_path(in, pat, n, sp.dash_offset * w, out);
}

//-----------------------------------------------------------------------------
// containsMode
//-----------------------------------------------------------------------------

bool shape_fill_contains(const Shape& s, Vec2 p)
{
    // The paths are in the Shape's own pixels, its top-left at (0, 0).
    const Vec2 q(p.x - s.frame.x, p.y - s.frame.y);
    auto in = [&](const ShapePath& sp) {
        // FillContains tests the fill whatever colour it is.
        return path_fill_contains(sp.flattened(s.last_scale_), q, sp.fill_rule);
    };
    for (const ShapePath* sp : s.paths)
        if (in(*sp))
            return true;
    for (const Item* it : s.children)
        if (it->visible && in(*static_cast<const ShapePath*>(it)))
            return true;
    return false;
}

} // namespace dil
