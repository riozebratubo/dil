import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

edit('dil/render/dil_path.h',
'''    void close();''',
'''    void close();

    // Closes a contour that is already built, by index: what a Shape does once
    // it sees that a path ended where it started.
    void close_contour(int i) { closed_[(size_t)i] = 1; }''')

edit('dil/runtime/dil_shape.h',
'''    mutable std::vector<PathStep> built_;
    mutable Path                  path_;
    mutable float                 built_scale_ = -1.0f;
    mutable float                 built_start_x_ = 0.0f, built_start_y_ = 0.0f;''',
'''    mutable std::vector<PathStep> built_;
    mutable Path                  path_;
    mutable float                 built_scale_ = -1.0f;
    mutable float                 built_start_x_ = 0.0f, built_start_y_ = 0.0f;
    mutable Vec2                  built_origin_{ -1e30f, -1e30f };''')

edit('dil/runtime/dil_shape.cpp',
'''    const bool same = built_scale_ == scale &&
                      built_start_x_ == start_x && built_start_y_ == start_y &&
                      built_.size() == steps.size();
    if (same)
    {
        bool all = true;
        for (size_t i = 0; i < steps.size() && all; ++i)
            if (!same_step(steps[i], built_[i]))
                all = false;
        if (all && path_.contour_count() > 0)
        {
            // Built from the same numbers, but perhaps not at the same place.
            Vec2 lo, hi;
            path_.bounds(lo, hi);
            (void)lo;
            (void)hi;
            if (built_origin_ == origin)
                return path_;
        }
    }''',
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
    }''')

print('ok')
