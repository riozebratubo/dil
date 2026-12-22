import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

C = 'dil/compiler/dil_sema.cpp'

# The unused table: a Shape has nothing of its own, and falls through to the
# geometry every item has.
edit(C,
'''// v7 stage 5. A Shape is a window onto coordinates: everything it can be given
// is the common geometry, and everything drawn is in the ShapePaths inside it.
const PropSpec kShape[] = {
    { "", TypeKind::Real, false, false, Sink::Field, "" },   // never matched
};

// `ShapePath { ... }` inside a Shape: a path, filled and stroked.''',
'''// v7 stage 5. A Shape has no properties of its own: everything it can be given
// is the geometry every item has, and everything drawn is in the ShapePaths
// inside it -- which is why there is no kShape below.
//
// `ShapePath { ... }` inside a Shape: a path, filled and stroked.''')

# ---- the two new predicates ------------------------------------------------
edit(C,
'''bool is_transform_step(const std::string& kind)
{
    return kind == "Rotation" || kind == "Scale" || kind == "Translate";
}''',
'''bool is_transform_step(const std::string& kind)
{
    return kind == "Rotation" || kind == "Scale" || kind == "Translate";
}

// A path element, written inside a ShapePath. Not an item: it has no geometry,
// nothing is laid out for it, and it holds nothing.
bool is_path_step(const std::string& kind)
{
    return kind == "PathMove" || kind == "PathLine" || kind == "PathQuad" ||
           kind == "PathCubic" || kind == "PathArc" || kind == "PathSvg";
}

// A ShapePath or one of its elements: the two things written inside a Shape
// that are values rather than items.
bool is_shape_part(const std::string& kind)
{
    return kind == "ShapePath" || is_path_step(kind);
}''')

edit(C,
'''    return runtime_class(kind) != nullptr && !is_pointer_handler(kind) &&
           !is_validator(kind) && !is_transform_step(kind) && kind != "Timer" &&
           kind != "Shortcut";''',
'''    return runtime_class(kind) != nullptr && !is_pointer_handler(kind) &&
           !is_validator(kind) && !is_transform_step(kind) &&
           !is_shape_part(kind) && kind != "Timer" && kind != "Shortcut";''')

print('ok')
