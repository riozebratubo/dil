// DIL - gradients on paths and as items. See dil_shape.h.
//
// A ShapePath's fillGradient and the LinearGradient, RadialGradient and
// ConicalGradient items, both drawn through dil/render/dil_gradient.h's shader
// variant. Nothing in the runtime calls any of this: dilc sets
// ShapePath::gradient_fill where a path is filled with a gradient, and the
// items are made only where a screen writes one.
#include "dil/runtime/dil.h"

#include "dil/render/dil_gradient.h"

namespace dil {

int gradient_stops(const std::vector<GradientStopDef*>& stops, GradientStop* out)
{
    int n = 0;
    for (const GradientStopDef* s : stops)
    {
        if (!s || n >= GradientDef::kMaxStops)
            break;
        out[n].at  = s->at;
        out[n].col = s->color.u32();
        ++n;
    }
    sort_stops(out, n);
    return n;
}

void shape_gradient_fill(const Ctx& c, const ShapePath& sp, const Path& p, FillRule rule, Vec2 origin)
{
    const ShapeGradient& g = *sp.fill_gradient;
    GradientStop buf[GradientDef::kMaxStops];
    GradientSpec s;
    s.count = gradient_stops(g.stops, buf);
    s.stops = buf;
    if (s.count == 0)
        return;
    s.kind   = g.kind;
    s.spread = g.spread;
    s.p0     = Vec2(origin.x + g.x1, origin.y + g.y1);
    s.p1     = Vec2(origin.x + g.x2, origin.y + g.y2);
    s.center = Vec2(origin.x + g.center_x, origin.y + g.center_y);
    s.radius = g.center_radius;
    s.focal  = Vec2(origin.x + g.focal_x, origin.y + g.focal_y);
    s.focal_radius = g.focal_radius;
    s.angle_deg    = g.angle;

    DrawIdx mark;
    if (!begin_gradient(*c.dl, s, mark))
    {
        // No room for the ramp this frame: the first stop's colour, rather
        // than nothing.
        fill_path(*c.dl, p, buf[0].col, rule);
        return;
    }
    fill_path(*c.dl, p, 0xFFFFFFFFu, rule);
    end_gradient(*c.dl, s, mark);
}

void GradientItem::paint(const Ctx& c)
{
    if (!visible || !gradient || frame.w <= 0.0f || frame.h <= 0.0f)
        return;
    GradientStop buf[GradientDef::kMaxStops];
    GradientSpec s;
    s.count = gradient_stops(gradient->stops, buf);
    s.stops = buf;
    if (s.count == 0)
        return;
    s.kind = kind;

    const float k  = c.scale;
    const Vec2  tl = frame.tl();
    const Vec2  mid(frame.x + frame.w * 0.5f + horizontal_offset * k,
                    frame.y + frame.h * 0.5f + vertical_offset * k);
    switch (kind)
    {
    case GradientKind::Linear:
        s.p0 = Vec2(tl.x + start.x * k, tl.y + start.y * k);
        s.p1 = end.x > -1e29f ? Vec2(tl.x + end.x * k, tl.y + end.y * k) : Vec2(tl.x, tl.y + frame.h);
        {
            // The lineargradient shader works in the item's 0..1
            // coordinates, turned by the angle the line has in pixels:
            //   t = l ((x - sx) dx / w + (y - sy) dy / h) / |d|,  l = 1 / |(dx / w, dy / h)|
            // -- the projection onto the line only for a square item or a line
            // along an axis. Diagonally over a wider item it runs slower one way
            // than the other (t 0.56 where the projection is 0.64). The same t
            // as a projection onto p0 -> p0 + (a, b) / (a^2 + b^2).
            const float dx = s.p1.x - s.p0.x, dy = s.p1.y - s.p0.y;
            const float D  = sqrtf(dx * dx + dy * dy);
            const float n  = sqrtf((dx / frame.w) * (dx / frame.w) + (dy / frame.h) * (dy / frame.h));
            if (D > 0.0f && n > 0.0f)
            {
                const float a = dx / (frame.w * n * D), b = dy / (frame.h * n * D);
                const float q = a * a + b * b;
                if (q > 0.0f)
                    s.p1 = Vec2(s.p0.x + a / q, s.p0.y + b / q);
            }
        }
        break;
    case GradientKind::Radial:
        // The ellipse as the scale of a unit circle, turned by `angle`.
        s.center    = mid;
        s.focal     = mid;
        s.radius    = 1.0f;
        s.scale     = Vec2(horizontal_radius > -1e29f ? horizontal_radius * k : frame.w,
                           vertical_radius > -1e29f ? vertical_radius * k : frame.h);
        s.angle_deg = angle;
        break;
    case GradientKind::Conical:
        // The shader: 0 at `angle` - 90 degrees, clockwise -- straight
        // up for 0 -- and growing clockwise.
        s.center    = mid;
        s.angle_deg = angle - 90.0f;
        s.clockwise = true;
        break;
    }

    DrawIdx mark;
    if (!begin_gradient(*c.dl, s, mark))
        return;
    c.dl->add_rect_filled(tl, frame.br(), 0xFFFFFFFFu, 0.0f);
    end_gradient(*c.dl, s, mark);
}

} // namespace dil
