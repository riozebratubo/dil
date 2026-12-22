"""v9 stage 5, slice C runtime prep: what a ShapePath does with one path element
-- add it to a dil::Path, and tell whether two are the same -- made shared, so a
PathView builds its path with exactly the code a Shape does."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

h = Patch('dil/runtime/dil_shape.h')
h.rep(r'''    std::string svg;   // Svg only
};''', r'''    std::string svg;   // Svg only
};

// One element added to `out`, its points moved by `origin`. `scale` is device
// pixels per dp, for the numbers inside an SVG string, which nothing scaled.
void add_path_step(Path& out, const PathStep& s, float scale, Vec2 origin);

// Whether two elements would add the same points.
bool same_path_step(const PathStep& a, const PathStep& b);''')
h.save()

s = Patch('dil/runtime/dil_shape.cpp')
s.rep(r'''namespace {

bool same_step(const PathStep& a, const PathStep& b)
{''', r'''bool same_path_step(const PathStep& a, const PathStep& b)
{''')
s.rep(r'''           a.svg == b.svg;
}

} // namespace
''', r'''           a.svg == b.svg;
}

void add_path_step(Path& out, const PathStep& s, float scale, Vec2 origin)
{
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
                out.close();
        }
        break;
    }
    }
}
''')
s.rep(r'''            if (!same_step(*steps[i], built_[i]))''', r'''            if (!same_path_step(*steps[i], built_[i]))''')
s.rep(r'''    auto at = [&](float px, float py) { return Vec2(origin.x + px, origin.y + py); };

    path_.move_to(at(start_x, start_y));

    for (const PathStep* sp : steps)
    {
        const PathStep& s = *sp;
        switch (s.kind)
        {
        case PathStep::Kind::Move:
            path_.move_to(at(s.x, s.y));
            break;

        case PathStep::Kind::Line:
            path_.line_to(at(s.x, s.y));
            break;

        case PathStep::Kind::Quad:
            path_.quad_to(at(s.control_x, s.control_y), at(s.x, s.y));
            break;

        case PathStep::Kind::Cubic:
            path_.cubic_to(at(s.control1_x, s.control1_y),
                           at(s.control2_x, s.control2_y), at(s.x, s.y));
            break;

        case PathStep::Kind::Arc:
            // The radii are lengths and came through scaled, like the points;
            // the rotation is an angle and did not.
            path_.arc_to(at(s.x, s.y), s.radius_x, s.radius_y,
                         s.x_axis_rotation, s.use_large_arc, s.sweep_clockwise);
            break;

        case PathStep::Kind::Svg:
        {
            // Parsed in its own coordinates -- dp, since nothing scaled the
            // string -- and then scaled and moved into place. Parsed where it
            // is written rather than rewritten into path calls, because its
            // absolute and relative commands would need a second parser.
            const float k = scale > 0.0f ? scale : 1.0f;
            Path local;
            local.set_tolerance(0.25f / k);
            parse_svg_path(s.svg.c_str(), local, nullptr);
            for (int ci = 0; ci < local.contour_count(); ++ci)
            {
                const Vec2* p = local.contour(ci);
                const int   n = local.contour_size(ci);
                for (int i = 0; i < n; ++i)
                {
                    const Vec2 q = at(p[i].x * k, p[i].y * k);
                    if (i == 0)
                        path_.move_to(q);
                    else
                        path_.line_to(q);
                }
                if (local.contour_closed(ci))
                    path_.close();
            }
            break;
        }
        }
    }
''', r'''    path_.move_to(Vec2(origin.x + start_x, origin.y + start_y));
    for (const PathStep* sp : steps)
        add_path_step(path_, *sp, scale, origin);
''')
s.save()
print('ok')

# The hook a PathView tells a copy through when it moves along the path.
v = Patch('dil/runtime/dil_view.h')
v.rep(r'''    void (*added)(void* copy) = nullptr;
    void (*removing)(void* copy) = nullptr;
};''', r'''    void (*added)(void* copy) = nullptr;
    void (*removing)(void* copy) = nullptr;

    // A PathView's: the copy's place on the path moved, so what it reads of
    // PathView.* -- its attributes, onPath -- is computed again, now. Null when
    // the delegate reads none of them.
    void (*placed)(void* copy, const Ctx* c) = nullptr;
};''')
v.save()
