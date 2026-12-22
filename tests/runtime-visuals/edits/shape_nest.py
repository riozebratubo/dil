import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

C = 'dil/compiler/dil_sema.cpp'

# A Shape marks the ShapePaths in it, and each ShapePath marks its elements, in
# the same place and for the same reason a Gradient marks its stops: parents
# come before children in info.elements, so by the time a child is reached it
# already carries what it is.
edit(C,
'''            // A stop, which its Gradient checked and marked when it was
            // reached: nothing more to say about it here.
            else if (e->attached_as == "gradientStop")
            {
                if (!e->children.empty())
                    d_.error(e->children[0]->loc, "a GradientStop holds no elements");
            }''',
'''            // A stop, which its Gradient checked and marked when it was
            // reached: nothing more to say about it here.
            else if (e->attached_as == "gradientStop")
            {
                if (!e->children.empty())
                    d_.error(e->children[0]->loc, "a GradientStop holds no elements");
            }

            // `ShapePath { PathLine { } ... }` inside a Shape. Marked rather
            // than laid out: a path is what the Shape paints, not something
            // placed in it.
            else if (e->attached_as == "shapePath")
            {
                int steps = 0;
                for (const ElementPtr& ch : e->children)
                {
                    if (ch->pseudo || ch->repeat || is_pointer_handler(ch->kind))
                        continue;
                    if (!is_path_step(ch->kind))
                    {
                        d_.error(ch->loc, "a ShapePath holds path elements -- PathMove, "
                                          "PathLine, PathQuad, PathCubic, PathArc and "
                                          "PathSvg -- not a " + ch->kind);
                        continue;
                    }
                    if (++steps > 4096)
                        d_.error(ch->loc, "a ShapePath takes at most 4096 elements");
                    ch->attached_as = "pathStep";
                }
            }

            // One of those elements, marked by the ShapePath above.
            else if (e->attached_as == "pathStep")
            {
                if (!e->children.empty())
                    d_.error(e->children[0]->loc, "a " + e->kind + " holds no elements");
            }''')

# The Shape itself, where the marking starts. Put beside the border check, which
# is the other thing said about a specific kind in this loop.
edit(C,
'''            e->is_handler = !e->instance_of && is_pointer_handler(e->kind);''',
'''            // A Shape holds ShapePaths and nothing else. Marked here so that
            // the child walk below does not take them for items -- they have no
            // geometry and nothing lays them out.
            if (!e->instance_of && e->kind == "Shape")
            {
                int paths = 0;
                for (const ElementPtr& ch : e->children)
                {
                    if (ch->pseudo || ch->repeat || is_pointer_handler(ch->kind) ||
                        !ch->attached_as.empty())
                        continue;
                    if (ch->kind != "ShapePath")
                    {
                        d_.error(ch->loc, "a Shape holds ShapePath blocks, not a " + ch->kind);
                        continue;
                    }
                    ++paths;
                    ch->attached_as = "shapePath";
                }
                if (paths == 0)
                    d_.error(e->loc, "a Shape with no ShapePath in it draws nothing");
            }

            // Written outside one, where there is nothing to draw them on.
            if (!e->instance_of && is_shape_part(e->kind) && e->attached_as.empty())
            {
                d_.error(e->loc, e->kind == "ShapePath"
                    ? std::string("a ShapePath is what a Shape paints, as in "
                                  "Shape { ShapePath { } }")
                    : "a " + e->kind + " is one element of a path, as in "
                      "ShapePath { " + e->kind + " { } }");
            }

            e->is_handler = !e->instance_of && is_pointer_handler(e->kind);''')

print('ok')
