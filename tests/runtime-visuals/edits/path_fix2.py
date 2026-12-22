import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

F = 'dil/render/dil_path.cpp'

# ---- which side of a corner opens ------------------------------------------
# With y down, turning from a direction to one whose left normal is
# anticlockwise of the first's -- a positive cross -- opens the left side.
edit(F,
'''    // Which way the corner turns decides which pair of rails has a gap in it.
    const bool left_outer = cross(n0, n1) < 0.0f;''',
'''    // Which way the corner turns decides which pair of rails has a gap in it.
    // With y down, a positive cross between the two edge normals is a turn that
    // opens the left side; the right side is then the one on the inside of the
    // bend, which stands still.
    const bool left_outer = cross(n0, n1) > 0.0f;''')

# ---- an arc that starts a contour ------------------------------------------
edit(F,
'''void Path::arc_centre(Vec2 centre, float radius, float from_deg, float to_deg)
{
    start_if_needed();
    const float a0 = from_deg * kPi / 180.0f;''',
'''void Path::arc_centre(Vec2 centre, float radius, float from_deg, float to_deg)
{
    const float a0 = from_deg * kPi / 180.0f;''')

edit(F,
'''    for (int i = 0; i <= n; ++i)
    {
        const float t = a0 + (a1 - a0) * ((float)i / (float)n);
        line_to(Vec2(centre.x + cosf(t) * radius, centre.y + sinf(t) * radius));
    }
}''',
'''    for (int i = 0; i <= n; ++i)
    {
        const float t = a0 + (a1 - a0) * ((float)i / (float)n);
        const Vec2  q(centre.x + cosf(t) * radius, centre.y + sinf(t) * radius);
        // Nothing to continue from: the arc's first point starts the contour
        // rather than being joined to wherever the path happened to be.
        if (i == 0 && starts_.empty())
            move_to(q);
        else
            line_to(q);
    }
}''')

# ---- an SVG path starts where it is, which is a moveto ----------------------
edit(F,
'''        if (strchr("MmLlHhVvCcSsQqTtAaZz", *r.s))
        {
            op = *r.s++;
        }
        else if (op == 0)
        {
            return fail("a path has to start with a command");
        }''',
'''        if (strchr("MmLlHhVvCcSsQqTtAaZz", *r.s))
        {
            // Nothing has a place to start from until a moveto says where.
            if (op == 0 && *r.s != 'M' && *r.s != 'm')
                return fail("a path starts with M or m");
            op = *r.s++;
        }
        else if (op == 0)
        {
            return fail("a path starts with M or m");
        }''')

print('ok')
