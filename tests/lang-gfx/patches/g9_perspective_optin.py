"""G8's perspective moves out of Item::render into
runtime/dil_perspective.cpp, reached through a table dilc installs
(dil::use_perspective()) only for a component that writes a Rotation axis or a
Matrix4x4. The grid end_layer draws comes from that table too (LayerBack.grid),
and Mat3's product and inverse live there."""
import pathlib
import re
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[3]

patch('dil/render/dil_draw.h', [
("""    // the graphics work: drawn back through a projective map, in the coordinates
    // the box is in, as a grid of cells -- in place of end_layer's `own`.
    const Mat3* proj = nullptr;""",
 """    // the graphics work: drawn back through a projective map, in the coordinates
    // the box is in, as a grid of cells `grid` writes -- in place of
    // end_layer's `own`. Both set by dil_perspective.cpp's table, so nothing
    // that draws no perspective links it.
    const Mat3* proj = nullptr;
    void (*grid)(DrawList& dl, const Mat3& m, ClipRect box, uint32_t tint) = nullptr;"""),
])

# end_layer: the grid through the pointer.
p = ROOT / 'dil' / 'render' / 'dil_draw.cpp'
s = p.read_bytes().decode('utf-8')
nl = '\r\n' if '\r\n' in s else '\n'
a = s.find('    if (back && back->proj && !back->hide)')
b = s.find('    else if (!back || !back->hide)', a)
assert a > 0 and b > a
s = s[:a] + ('    if (back && back->proj && back->grid && !back->hide)' + nl +
             '        back->grid(*this, *back->proj, b, tint);' + nl) + s[b:]
# Mat3's product and inverse move to dil_perspective.cpp.
a = s.find('Mat3 operator*(const Mat3& o, const Mat3& i)')
b = s.find('int DrawList::add_shader(const char* fragment_source)', a)
assert a > 0 and b > a
s = s[:a] + s[b:]
p.write_bytes(s.encode('utf-8'))

patch('dil/runtime/dil.h', [
("""    // the graphics work: whether that transform turns the item out of the plane --
    // a Rotation about any axis but z, a Matrix4x4 with perspective -- and
    // then the whole of it, projective. Such an item is drawn through a layer.
    bool projective() const;
    Mat3 local_projective() const;""",
 """    // the graphics work: whether that transform turns the item out of the plane --
    // a Rotation about any axis but z, a Matrix4x4 with perspective -- and
    // then the whole of it, projective. Such an item is drawn through a layer.
    // Always false in an app that writes no such transform (use_perspective()).
    bool projective() const;
    Mat3 local_projective() const;

    // scale and rotation alone, about transformOrigin: what local_transform()
    // applies after the list.
    Mat2D prop_transform() const;"""),
("""// How `it`'s layer is drawn back into what holds it: layer.smooth and""",
 """// Perspective, dil_perspective.cpp: what an item turned out of
// the plane is asked through. use_perspective() installs it; dilc calls that
// from a component that writes a Rotation axis or a Matrix4x4.
struct PerspectiveOps
{
    bool (*is)(const Item& it);
    Mat3 (*local)(const Item& it);
    bool (*unproject)(const Item& it, Vec2& p);
    void (*grid)(DrawList& dl, const Mat3& m, ClipRect box, uint32_t tint);
};
void                  set_perspective_ops(const PerspectiveOps* ops);
const PerspectiveOps* perspective_ops();
void                  use_perspective();

// How `it`'s layer is drawn back into what holds it: layer.smooth and"""),
])

# dil.cpp: the step maths go, the Item methods go through the table.
p = ROOT / 'dil' / 'runtime' / 'dil.cpp'
s = p.read_bytes().decode('utf-8')
nl = '\r\n' if '\r\n' in s else '\n'
a = s.find('// One step as a projective map, about the item\'s corner `at`.')
a = s.rfind('namespace {', 0, a)
b = s.find('Mat2D Item::world_transform() const', a)
assert a > 0 and b > a
NEW = """namespace {

const PerspectiveOps* g_perspective = nullptr;

} // namespace

void set_perspective_ops(const PerspectiveOps* ops) { g_perspective = ops; }
const PerspectiveOps* perspective_ops() { return g_perspective; }

bool Item::projective() const
{
    return g_perspective && transform && g_perspective->is(*this);
}

Mat3 Item::local_projective() const
{
    return g_perspective ? g_perspective->local(*this) : Mat3::of(local_transform());
}

Mat2D Item::prop_transform() const
{
    Mat2D m;
    if (scale != 1.0f || rotation != 0.0f)
    {
        const Vec2 o = origin_of(frame, transform_origin);
        if (scale != 1.0f)
            m = m * Mat2D::around(o, Mat2D::scaling(scale, scale));
        if (rotation != 0.0f)
            m = m * Mat2D::around(o, Mat2D::rotation(rotation));
    }
    return m;
}

""".replace('\n', nl)
s = s[:a] + NEW + s[b:]

def rep(old, new):
    global s
    old = old.replace('\n', nl)
    new = new.replace('\n', nl)
    assert s.count(old) == 1, old
    s = s.replace(old, new)

rep("""    // In perspective: undone a level at a time, from the top.
    const Item* chain[64];
    int         n = 0;
    for (const Item* it = this; it && n < 64; it = it->parent)
        chain[n++] = it;
    for (int i = n - 1; i >= 0; --i)
    {
        const Item* it = chain[i];
        if (!it->transformed())
            continue;
        Mat3 inv;
        if (invert(it->local_projective(), inv))
            p = inv.map(p);
    }
    return p;""",
    """    // In perspective: undone a level at a time, from the top.
    const Item* chain[64];
    int         n = 0;
    for (const Item* it = this; it && n < 64; it = it->parent)
        chain[n++] = it;
    for (int i = n - 1; i >= 0; --i)
    {
        const Item* it = chain[i];
        if (!it->transformed())
            continue;
        if (it->projective())
            g_perspective->unproject(*it, p);
        else
        {
            Mat2D inv;
            if (invert(it->local_transform(), inv))
                p = inv.map(p);
        }
    }
    return p;""")
rep("""        if (projective())
        {
            Mat3 inv;
            if (!invert(local_projective(), inv))
                return;
            p = inv.map(p);
        }""",
    """        if (projective())
        {
            if (!g_perspective->unproject(*this, p))
                return;
        }""")
rep("""        if (proj)
        {
            const Mat3 m = local_projective();
            back.proj    = &m;
            c.dl->end_layer(pass, fx, opacity, nullptr, &back);
        }""",
    """        if (proj)
        {
            const Mat3 m = local_projective();
            back.proj    = &m;
            back.grid    = g_perspective->grid;
            c.dl->end_layer(pass, fx, opacity, nullptr, &back);
        }""")
p.write_bytes(s.encode('utf-8'))

patch('dil/runtime/dil_effects.cpp', [
("""            const Mat3 m = it.local_projective();
            b.proj       = &m;""",
 """            const Mat3 m = it.local_projective();
            b.proj       = &m;
            b.grid       = perspective_ops()->grid;"""),
])

patch('dil/runtime/dil_perspective.cpp', [
("""Mat3 local_of(const Item& it)
{
    Mat3 m;
    if (it.transform)
        for (const TransformStep* s : it.transform->steps)
            if (s)
                m = m * step_projective(*s, it.frame.tl());
    if (it.scale != 1.0f || it.rotation != 0.0f)
    {
        const Vec2 o = origin_of(it.frame, it.transform_origin);
        if (it.scale != 1.0f)
            m = m * Mat3::of(Mat2D::around(o, Mat2D::scaling(it.scale, it.scale)));
        if (it.rotation != 0.0f)
            m = m * Mat3::of(Mat2D::around(o, Mat2D::rotation(it.rotation)));
    }
    return m;
}""",
 """Mat3 local_of(const Item& it)
{
    Mat3 m;
    if (it.transform)
        for (const TransformStep* s : it.transform->steps)
            if (s)
                m = m * step_projective(*s, it.frame.tl());
    return m * Mat3::of(it.prop_transform());
}"""),
])

# dilc: the call, where a transform turns out of the plane.
patch('dil/compiler/dil_emit.cpp', [
("""              << ";\\n"
              << "    " << e.parent->var << "transform_.steps.push_back(&" << e.var << ");\\n";
        }""",
 """              << ";\\n"
              << "    " << e.parent->var << "transform_.steps.push_back(&" << e.var << ");\\n";
            // Turned out of the plane: links the perspective.
            bool turns = e.kind == "Matrix4x4";
            for (const Assignment& a : e.props)
                turns = turns || a.name == "axis" || a.name == "axis.x" || a.name == "axis.y";
            if (turns)
                o << "    dil::use_perspective();\\n";
        }"""),
])
print('ok')
