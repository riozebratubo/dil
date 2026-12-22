// DIL - perspective: an element turned out of the plane by a
// Rotation about another axis, or by a Matrix4x4, and drawn back as a grid
// through the projection.
//
// Nothing in the runtime reaches this but through the table use_perspective()
// installs, which dilc calls from the constructor of a component that writes
// such a transform: an app with none links none of it.
#include "dil/runtime/dil.h"

#include <math.h>

namespace dil {

Mat3 operator*(const Mat3& o, const Mat3& i)
{
    Mat3 r;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            r.m[row * 3 + col] = o.m[row * 3 + 0] * i.m[0 * 3 + col] + o.m[row * 3 + 1] * i.m[1 * 3 + col] +
                                 o.m[row * 3 + 2] * i.m[2 * 3 + col];
    return r;
}

bool invert(const Mat3& a, Mat3& out)
{
    const float* m = a.m;
    const float  c0 = m[4] * m[8] - m[5] * m[7];
    const float  c1 = m[5] * m[6] - m[3] * m[8];
    const float  c2 = m[3] * m[7] - m[4] * m[6];
    const float  det = m[0] * c0 + m[1] * c1 + m[2] * c2;
    if (det > -1e-12f && det < 1e-12f)
        return false;
    const float k = 1.0f / det;
    out.m[0] = c0 * k;
    out.m[1] = (m[2] * m[7] - m[1] * m[8]) * k;
    out.m[2] = (m[1] * m[5] - m[2] * m[4]) * k;
    out.m[3] = c1 * k;
    out.m[4] = (m[0] * m[8] - m[2] * m[6]) * k;
    out.m[5] = (m[2] * m[3] - m[0] * m[5]) * k;
    out.m[6] = c2 * k;
    out.m[7] = (m[1] * m[6] - m[0] * m[7]) * k;
    out.m[8] = (m[0] * m[4] - m[1] * m[3]) * k;
    return true;
}

namespace {

// One step as a projective map, about the item's corner `at`. A Rotation off
// the z axis is a perspective-projected rotation: the turn, then a
// perspective from 1024 logical pixels away, z dropped. A Matrix4x4 is its
// rows and columns 1, 2 and 4.
Mat3 step_projective(const TransformStep& s, Vec2 at)
{
    switch (s.kind)
    {
    case TransformStep::Kind::Rotation:
    {
        float x = s.axis.x, y = s.axis.y, z = s.axis.z;
        const float len = sqrtf(x * x + y * y + z * z);
        if (len <= 0.0f || (x == 0.0f && y == 0.0f))
        {
            const float a = z < 0.0f ? -s.angle : s.angle;
            return Mat3::of(Mat2D::around(Vec2(at.x + s.ox, at.y + s.oy), Mat2D::rotation(a)));
        }
        x /= len;
        y /= len;
        z /= len;
        const float r  = s.angle * 3.14159265f / 180.0f;
        const float c  = cosf(r), sn = sinf(r), ic = 1.0f - c;
        // The 1024 is logical pixels: dp here, so the same turn looks the
        // same at any density.
        const float fs = font::frame_scale();
        const float d  = 1.0f / (1024.0f * (fs > 0.0f ? fs : 1.0f));
        Mat3 rot;
        rot.m[0] = x * x * ic + c;
        rot.m[1] = x * y * ic - z * sn;
        rot.m[2] = 0.0f;
        rot.m[3] = y * x * ic + z * sn;
        rot.m[4] = y * y * ic + c;
        rot.m[5] = 0.0f;
        rot.m[6] = -(x * z * ic - y * sn) * d;
        rot.m[7] = -(y * z * ic + x * sn) * d;
        rot.m[8] = 1.0f;
        const Vec2 o(at.x + s.ox, at.y + s.oy);
        return Mat3::of(Mat2D::translate(o.x, o.y)) * rot * Mat3::of(Mat2D::translate(-o.x, -o.y));
    }
    case TransformStep::Kind::Scale:
        return Mat3::of(Mat2D::around(Vec2(at.x + s.ox, at.y + s.oy), Mat2D::scaling(s.sx, s.sy)));
    case TransformStep::Kind::Translate:
        return Mat3::of(Mat2D::translate(s.dx, s.dy));
    case TransformStep::Kind::Matrix4x4:
    {
        // In the item's own coordinates.
        const Matrix4x4& q = s.matrix;
        Mat3 m;
        m.m[0] = q.m11; m.m[1] = q.m12; m.m[2] = q.m14;
        m.m[3] = q.m21; m.m[4] = q.m22; m.m[5] = q.m24;
        m.m[6] = q.m41; m.m[7] = q.m42; m.m[8] = q.m44;
        return Mat3::of(Mat2D::translate(at.x, at.y)) * m * Mat3::of(Mat2D::translate(-at.x, -at.y));
    }
    }
    return Mat3{};
}

bool is_projective(const Item& it)
{
    if (!it.transform)
        return false;
    for (const TransformStep* s : it.transform->steps)
    {
        if (!s)
            continue;
        if (s->kind == TransformStep::Kind::Rotation && (s->axis.x != 0.0f || s->axis.y != 0.0f) &&
            s->angle != 0.0f)
            return true;
        if (s->kind == TransformStep::Kind::Matrix4x4 &&
            (s->matrix.m41 != 0.0f || s->matrix.m42 != 0.0f || s->matrix.m44 != 1.0f))
            return true;
    }
    return false;
}

Mat3 local_of(const Item& it)
{
    Mat3 m;
    if (it.transform)
        for (const TransformStep* s : it.transform->steps)
            if (s)
                m = step_projective(*s, it.frame.tl()) * m;   // the first acts first

    return m * Mat3::of(it.prop_transform());
}

// A point through `it`'s projection undone; false when the projection
// flattens it to nothing.
bool unproject(const Item& it, Vec2& p)
{
    Mat3 inv;
    if (!invert(local_of(it), inv))
        return false;
    p = inv.map(p);
    return true;
}

// The layer drawn back: a grid of n x n cells over the box, each corner placed
// by the projection, so the picture is interpolated over small cells and comes
// out foreshortened rather than sheared.
void grid(DrawList& dl, const Mat3& m, ClipRect b, uint32_t tint)
{
    const int     n    = 16;
    const DrawIdx base = dl.vtx_index();
    dl.prim_reserve((size_t)n * n * 6, (size_t)(n + 1) * (n + 1));
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i)
        {
            const float u = (float)i / (float)n, v = (float)j / (float)n;
            const Vec2  p(b.x0 + (b.x1 - b.x0) * u, b.y0 + (b.y1 - b.y0) * v);
            dl.prim_vtx(m.map(p), Vec2(u, v), tint);
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i)
        {
            const DrawIdx a = base + (DrawIdx)(j * (n + 1) + i);
            const DrawIdx c = a + (DrawIdx)(n + 1);
            dl.prim_idx(a);
            dl.prim_idx(a + 1);
            dl.prim_idx(c + 1);
            dl.prim_idx(c + 1);
            dl.prim_idx(c);
            dl.prim_idx(a);
        }
}

} // namespace

void use_perspective()
{
    static const PerspectiveOps ops = { &is_projective, &local_of, &unproject, &grid };
    set_perspective_ops(&ops);
}

} // namespace dil
