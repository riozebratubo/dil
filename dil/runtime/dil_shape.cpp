// DIL - Shape and ShapePath. See dil_shape.h.
//
// A path is written in the Shape's own coordinates, in dp, so it has to be
// flattened again whenever the display scale changes; the tolerance a curve is
// cut to is a fraction of a device pixel, which is what makes the scale part
// of what it was built from. Where the Shape is is not: the points are kept
// relative to its top-left and drawn under a translation, and what they
// tessellate to is kept as a recording (Shape::paint).
#include "dil/runtime/dil.h"

#include <string.h>

namespace dil {

bool same_path_step(const PathStep& a, const PathStep& b)
{
    return a.kind == b.kind &&
           a.x == b.x && a.y == b.y &&
           a.control_x == b.control_x && a.control_y == b.control_y &&
           a.control1_x == b.control1_x && a.control1_y == b.control1_y &&
           a.control2_x == b.control2_x && a.control2_y == b.control2_y &&
           a.radius_x == b.radius_x && a.radius_y == b.radius_y &&
           a.x_axis_rotation == b.x_axis_rotation &&
           a.use_large_arc == b.use_large_arc &&
           a.sweep_clockwise == b.sweep_clockwise &&
           a.svg == b.svg &&
           // The extended elements' own.
           a.ext == b.ext &&
           (a.kind != PathStep::Kind::Ext ||
            (a.center_x == b.center_x && a.center_y == b.center_y &&
             a.start_angle == b.start_angle && a.sweep_angle == b.sweep_angle &&
             a.move_to_start == b.move_to_start &&
             // (a PathRectangle's: left out until 2026-12-08, so a change of it alone
             // kept the old outline; found porting Shapes to rdil)
             a.stroke_adjustment == b.stroke_adjustment &&
             a.width == b.width && a.height == b.height && a.radius == b.radius &&
             a.top_left_radius == b.top_left_radius && a.top_right_radius == b.top_right_radius &&
             a.bottom_left_radius == b.bottom_left_radius &&
             a.bottom_right_radius == b.bottom_right_radius && a.bevel == b.bevel &&
             a.points == b.points && a.lines == b.lines &&
             a.text == b.text && a.font_family == b.font_family && a.pixel_size == b.pixel_size &&
             a.font_weight == b.font_weight && a.font_bold == b.font_bold &&
             a.font_italic == b.font_italic));
}

void add_path_step(Path& out, const PathStep& s, float scale, Vec2 origin, const PathStep* next)
{
    // The anchor before this element, for a PathCurve after it, and what this
    // element was (its ext function), which the PathCurve asks; a move starts
    // afresh.
    const Vec2 before = out.current();
    struct Mark
    {
        Path&       p;
        Vec2        at;
        bool        move;
        const void* by;
        ~Mark()
        {
            if (move)
                p.set_prev_anchor(p.current());
            else
                p.set_prev_anchor(at, by);
        }
    } mark{ out, before, s.kind == PathStep::Kind::Move,
            s.kind == PathStep::Kind::Ext ? reinterpret_cast<const void*>(s.ext) : nullptr };

    if (s.kind == PathStep::Kind::Ext)
    {
        if (s.ext)
            s.ext(out, s, next, scale, origin);
        return;
    }

    auto at = [&](float px, float py) { return Vec2(origin.x + px, origin.y + py); };
    switch (s.kind)
    {
    case PathStep::Kind::Move:
        out.move_to(at(s.x, s.y));
        break;

    case PathStep::Kind::Line:
        out.line_to(at(s.x, s.y));
        break;

    case PathStep::Kind::Quad:
        out.quad_to(at(s.control_x, s.control_y), at(s.x, s.y));
        break;

    case PathStep::Kind::Cubic:
        out.cubic_to(at(s.control1_x, s.control1_y), at(s.control2_x, s.control2_y), at(s.x, s.y));
        break;

    case PathStep::Kind::Arc:
        // The radii are lengths and came through scaled, like the points; the
        // rotation is an angle and did not.
        out.arc_to(at(s.x, s.y), s.radius_x, s.radius_y, s.x_axis_rotation, s.use_large_arc,
                   s.sweep_clockwise);
        break;

    case PathStep::Kind::Svg:
    {
        // Parsed in its own coordinates -- dp, since nothing scaled the string
        // -- and then scaled and moved into place. Parsed where it is written
        // rather than rewritten into path calls, because its absolute and
        // relative commands would need a second parser.
        const float k = scale > 0.0f ? scale : 1.0f;
        Path local;
        local.set_tolerance(out.tolerance() / k);
        parse_svg_path(s.svg.c_str(), local, nullptr);
        for (int ci = 0; ci < local.contour_count(); ++ci)
        {
            const Vec2* p = local.contour(ci);
            const int   n = local.contour_size(ci);
            for (int i = 0; i < n; ++i)
            {
                const Vec2 q = at(p[i].x * k, p[i].y * k);
                if (i == 0)
                    out.move_to(q);
                else
                    out.line_to(q);
            }
            if (local.contour_closed(ci))
            {
                out.close();
                // What is written after a string ending in "z" goes on from
                // where that contour began, in a contour of its own (as after
                // closing a subpath): a PathLine there was added to
                // the closed contour and bent its closing edge round to itself.
                if (ci == local.contour_count() - 1 && n > 0)
                    out.move_to(at(p[0].x * k, p[0].y * k));
            }
        }
        break;
    }

    case PathStep::Kind::Ext:
        break;   // handled above
    }
}

const Path& ShapePath::flattened(float px_scale) const
{
    const Vec2 origin(0.0f, 0.0f);   // the Shape's own top-left
    // Every coordinate already arrives in device pixels: they are lengths, so
    // dilc scaled them from dp where the binding was evaluated, once. `scale`
    // is still wanted for the numbers inside an SVG string, which are text and
    // went through nothing.
    //
    // The origin is folded into the points rather than pushed as a transform,
    // because a transform would scale the anti-aliased fringe with them.
    if (built_scale_ == px_scale &&
        built_start_x_ == start_x && built_start_y_ == start_y &&
        built_.size() == steps.size())
    {
        bool all = true;
        for (size_t i = 0; i < steps.size() && all; ++i)
            if (!same_path_step(*steps[i], built_[i]))
                all = false;
        if (all)
            return path_;
    }

    built_.clear();
    built_.reserve(steps.size());
    for (const PathStep* s : steps)
        built_.push_back(*s);
    built_scale_ = px_scale;
    built_start_x_ = start_x;
    built_start_y_ = start_y;

    path_.clear();
    // A quarter of a device pixel: under what anyone can see, and it keeps the
    // segment counts down on a dense screen.
    path_.set_tolerance(0.25f);

    path_.move_to(Vec2(origin.x + start_x, origin.y + start_y));
    for (size_t i = 0; i < steps.size(); ++i)
        add_path_step(path_, *steps[i], px_scale, origin, i + 1 < steps.size() ? steps[i + 1] : nullptr);
    ++built_gen_;

    // A path whose last point is where it started is a closed one, whatever
    // else it says: it is drawn that way and so does everything else.
    for (int ci = 0; ci < path_.contour_count(); ++ci)
    {
        const int n = path_.contour_size(ci);
        if (n < 3)
            continue;
        const Vec2* p = path_.contour(ci);
        if (fabsf(p[0].x - p[n - 1].x) < 0.01f && fabsf(p[0].y - p[n - 1].y) < 0.01f)
            path_.close_contour(ci);
    }

    return path_;
}

const Path& ShapePath::fill_outline(float px_scale, FillRule& rule) const
{
    const Path& p = flattened(px_scale);
    // Worked out once per path: crossing contours are rare, and finding out
    // that there are none is most of the cost.
    if (split_gen_ != built_gen_ || split_rule_ != (int8_t)fill_rule)
    {
        split_gen_  = built_gen_;
        split_rule_ = (int8_t)fill_rule;
        split_used_ = split_crossings(p, fill_rule, split_);
        if (!split_used_)
            split_.clear();
    }
    if (split_used_)
    {
        rule = FillRule::OddEven;
        return split_;
    }
    rule = fill_rule;
    return p;
}

const Path& ShapePath::dashed_path(float px_scale) const
{
    const Path& p = flattened(px_scale);
    if (dash_gen_ != built_gen_ || dash_w_built_ != stroke_width ||
        dash_off_built_ != dash_offset || dash_pat_built_ != dash_pattern)
    {
        dash_gen_       = built_gen_;
        dash_w_built_   = stroke_width;
        dash_off_built_ = dash_offset;
        dash_pat_built_ = dash_pattern;
        dasher(*this, p, dash_);
        ++dash_rev_;   // a new pattern or offset over the same path: the mesh too
    }
    return dash_;
}

Size Shape::measure_content(const Ctx&, Constraints)
{
    // Nothing: a Shape is a window onto coordinates, not a box around its
    // contents. The rule is the same -- give it a width and a height.
    return { 0.0f, 0.0f };
}

namespace {

// What fills a ShapePath's colour on the GPU, when its Shape asks for that
// (Shape::stencil_fill); null for the ordinary fill.
using StencilFill = void (*)(DrawList& dl, const Path& p, uint32_t col, FillRule rule);

// The fill and the stroke, in the Shape's own pixels (the caller has the
// translation to its top-left pushed).
void tessellate(const Ctx& c, const ShapePath& sp, const Path& p, StencilFill stencil = nullptr)
{
    // A gradient fill, when one is set, instead of the colour.
    if (sp.fill_gradient && sp.gradient_fill)
    {
        FillRule rule;
        const Path& f = sp.fill_outline(c.scale, rule);
        sp.gradient_fill(c, sp, f, rule, Vec2(0.0f, 0.0f));
    }
    // `opaque()` is "its alpha is not zero", which is the question here.
    // By stencil and cover, the path as it is: the GPU sorts out crossings.
    else if (sp.fill_color.opaque() && stencil)
        stencil(*c.dl, p, sp.fill_color.u32(), sp.fill_rule);
    else if (sp.fill_color.opaque())
    {
        FillRule rule;
        const Path& f = sp.fill_outline(c.scale, rule);
        fill_path(*c.dl, f, sp.fill_color.u32(), rule);
    }

    if (sp.stroke_color.opaque() && sp.stroke_width > 0.0f)
    {
        StrokeStyle s;
        s.width       = sp.stroke_width;   // a length: already in pixels
        s.cap         = sp.cap_style;
        s.join        = sp.join_style;
        s.miter_limit = miter_from_pen(sp.miter_limit);
        stroke_path(*c.dl, sp.dashed && sp.dasher ? sp.dashed_path(c.scale) : p,
                    sp.stroke_color.u32(), s);
    }
}

void paint_one(const Ctx& c, const ShapePath& sp, Vec2 origin, StencilFill stencil)
{
    // A ShapePath is an Item that is never laid out, so what a handler wrote
    // on it or on its elements is brought to the frame's scale here, where it
    // is about to be read (dil::wrote_px, review 2026-11-14).
    if (sp.wrote_px_)
        detail::rescale_wrote_px(const_cast<ShapePath&>(sp), c.scale);
    const Path& p = sp.flattened(c.scale);
    if (p.empty())
        return;

    DrawList& dl = *c.dl;
    dl.push_transform(Mat2D::translate(origin.x, origin.y));

    // Kept as a recording while nothing it was made from moves: the path (its
    // generation), the colours, the stroke, the opacity in force and the width
    // of a device pixel. Only under a translation, which is all a recording
    // carries; and never a gradient fill, which is a shader variant.
    // Nor a fill by stencil and cover, which is a layer: there is nothing
    // to keep but a fan and a ring.
    ShapePath::Mesh& m = sp.mesh_;
    const bool can = !m.disabled && !(sp.fill_gradient && sp.gradient_fill) &&
                     !(stencil && sp.fill_color.opaque()) && dl.transform_translation_only();
    if (!can)
    {
        tessellate(c, sp, p, stencil);
        dl.pop_transform();
        return;
    }
    const Vec2 at(dl.transform().tx, dl.transform().ty);
    const bool dashed = sp.dashed && sp.dasher;
    if (dashed)
        sp.dashed_path(c.scale);   // brings the dash generation up to date
    const bool same = m.valid && m.gen == sp.built_gen() && m.fill == sp.fill_color.u32() &&
                      m.stroke == sp.stroke_color.u32() && m.width == sp.stroke_width &&
                      m.miter == sp.miter_limit && m.cap == (uint8_t)sp.cap_style &&
                      m.join == (uint8_t)sp.join_style && m.rule == (uint8_t)sp.fill_rule &&
                      m.dashed == dashed && m.dash_gen == sp.dash_rev() && m.opacity == dl.opacity() && m.fringe == dl.fringe_px();
    if (!same)
    {
        const RecordMark mark = dl.record_begin();
        tessellate(c, sp, p);
        m.valid = dl.record_end(mark, at, m.rec);
        if (!m.valid)
        {
            m.disabled = true;
            tessellate(c, sp, p);
            dl.pop_transform();
            return;
        }
        m.gen     = sp.built_gen();
        m.fill    = sp.fill_color.u32();
        m.stroke  = sp.stroke_color.u32();
        m.width   = sp.stroke_width;
        m.miter   = sp.miter_limit;
        m.cap     = (uint8_t)sp.cap_style;
        m.join    = (uint8_t)sp.join_style;
        m.rule    = (uint8_t)sp.fill_rule;
        m.dashed  = dashed;
        m.dash_gen = sp.dash_rev();
        m.opacity = dl.opacity();
        m.fringe  = dl.fringe_px();
    }
    dl.replay(m.rec, at);
    dl.pop_transform();
}

} // namespace

void Shape::paint(const Ctx& c)
{
    if (!visible || (paths.empty() && children.empty()))
        return;

    const Vec2 origin(frame.x, frame.y);
    last_scale_ = c.scale;

    for (const ShapePath* path : paths)
        paint_one(c, *path, origin, stencil_fill);

    // The repeated ones, which a block put among the children. dilc lets
    // nothing but a repeated ShapePath be a Shape's child, so the cast is what
    // the tree holds.
    for (Item* it : children)
        if (it->visible)
            paint_one(c, *static_cast<const ShapePath*>(it), origin, stencil_fill);
}

void Shape::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    // containsMode: Shape.FillContains. Only the handlers written inside the
    // Shape are its own; a tap outside every fill reaches none of them.
    if (contains_fn && laid_out() && enabled && frame.contains(p) && !contains_fn(*this, p))
        return;
    ItemContainer::hit(c, p, out);
}

} // namespace dil
