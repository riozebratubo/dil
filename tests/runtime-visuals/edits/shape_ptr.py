import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

F = 'dil/runtime/dil_shape.cpp'

edit(F,
'''bool same_step(const PathStep& a, const PathStep& b)''',
'''bool same_step(const PathStep& a, const PathStep& b)''')

edit(F,
'''    if (built_scale_ == scale && built_origin_ == origin &&
        built_start_x_ == start_x && built_start_y_ == start_y &&
        built_.size() == steps.size())
    {
        bool all = true;
        for (size_t i = 0; i < steps.size() && all; ++i)
            if (!same_step(steps[i], built_[i]))
                all = false;
        if (all)
            return path_;
    }

    built_       = steps;
    built_scale_ = scale;''',
'''    if (built_scale_ == scale && built_origin_ == origin &&
        built_start_x_ == start_x && built_start_y_ == start_y &&
        built_.size() == steps.size())
    {
        bool all = true;
        for (size_t i = 0; i < steps.size() && all; ++i)
            if (!same_step(*steps[i], built_[i]))
                all = false;
        if (all)
            return path_;
    }

    built_.clear();
    built_.reserve(steps.size());
    for (const PathStep* s : steps)
        built_.push_back(*s);
    built_scale_ = scale;''')

edit(F,
'''    for (const PathStep& s : steps)
    {
        switch (s.kind)
        {
        case PathStepKind::Move:
            path_.move_to(at(s.x, s.y));
            break;

        case PathStepKind::Line:
            path_.line_to(at(s.x, s.y));
            break;

        case PathStepKind::Quad:
            path_.quad_to(at(s.control_x, s.control_y), at(s.x, s.y));
            break;

        case PathStepKind::Cubic:
            path_.cubic_to(at(s.control1_x, s.control1_y),
                           at(s.control2_x, s.control2_y), at(s.x, s.y));
            break;

        case PathStepKind::Arc:''',
'''    for (const PathStep* sp : steps)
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

        case PathStep::Kind::Arc:''')

edit(F,
'''        case PathStepKind::Svg:''',
'''        case PathStep::Kind::Svg:''')

edit(F,
'''    for (const ShapePath& sp : paths)
    {
        const Path& p = sp.flattened(c.scale, origin);''',
'''    for (const ShapePath* path : paths)
    {
        const ShapePath& sp = *path;
        const Path&      p  = sp.flattened(c.scale, origin);''')

print('ok')
