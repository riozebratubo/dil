// DIL - drawing a vector icon.
//
// What dilc wrote from an SVG (dil_vicon.h) is replayed into a dil::Path at the
// size the icon is displayed at, and filled and stroked with the machinery a
// Shape uses. The flattened paths are kept in the Image between frames and are
// rebuilt only when the place or the size changes, so a still icon costs the
// two tessellations and nothing else.
#include "dil/runtime/dil_vicon.h"

#include "dil/render/dil_path.h"
#include "dil/runtime/dil.h"

#include <math.h>
#include <string.h>

#include <vector>

namespace dil {

namespace {

// What is kept in Image::vector_cache_.
struct Built
{
    const VectorIcon*  icon = nullptr;
    float              w = 0.0f, h = 0.0f;   // the size built at; at its own top-left, (0, 0)
    bool               mirror = false;
    std::vector<Path>  paths;   // one per VectorPath, in the same order
    // A path whose contours cross (a star drawn as one polygon, overlapping
    // subpaths under evenodd): the outline split_crossings() made of it,
    // filled odd-even. Empty where nothing crosses, which is nearly always.
    std::vector<Path>  splits;
    std::vector<char>  split_used;
};

uint32_t with_alpha(uint32_t col, uint32_t alpha)
{
    return (col & 0x00FFFFFFu) | (alpha << 24);
}

// Built at the icon's own top-left and drawn under a translation to where it
// is: an icon that moves -- a row scrolling, a page sliding in -- keeps its
// paths. Built where it was, they were flattened and split again on every
// frame it moved.
void build(Built& b, const VectorIcon& icon, const Rect& full, bool mirror)
{
    b.icon   = &icon;
    b.w      = full.w;
    b.h      = full.h;
    b.mirror = mirror;
    b.paths.assign(icon.n_paths, Path());
    b.splits.assign(icon.n_paths, Path());
    b.split_used.assign(icon.n_paths, 0);

    const float sx = icon.vb_w > 0.0f ? full.w / icon.vb_w : 1.0f;
    const float sy = icon.vb_h > 0.0f ? full.h / icon.vb_h : 1.0f;

    auto map = [&](const float* p) {
        float x = (p[0] - icon.vb_x) * sx;
        if (mirror)
            x = full.w - x;
        return Vec2(x, (p[1] - icon.vb_y) * sy);
    };

    for (int i = 0; i < icon.n_paths; ++i)
    {
        const VectorPath& vp = icon.paths[i];
        Path&             p  = b.paths[(size_t)i];
        const float*      pt = vp.pts;
        for (int k = 0; k < vp.n_ops; ++k)
        {
            switch (vp.ops[k])
            {
            case kVectorMove:
                p.move_to(map(pt));
                pt += 2;
                break;
            case kVectorLine:
                p.line_to(map(pt));
                pt += 2;
                break;
            case kVectorCubic:
                p.cubic_to(map(pt), map(pt + 2), map(pt + 4));
                pt += 6;
                break;
            case kVectorClose:
                p.close();
                break;
            }
        }
        // fill_path() works the rule out between whole contours, which is
        // wrong once they cross: done as a Shape does it, once per build.
        if ((vp.fill >> 24) && !p.empty())
            b.split_used[(size_t)i] = split_crossings(p, vp.even_odd ? FillRule::OddEven : FillRule::Winding,
                                                      b.splits[(size_t)i]) ? 1 : 0;
    }
}

void paint_icon(const Ctx& c, const VectorIcon& icon, const Rect& full, bool mirror,
                uint32_t tint, std::shared_ptr<void>& cache)
{
    if (full.w <= 0.0f || full.h <= 0.0f)
        return;

    Built* b = static_cast<Built*>(cache.get());
    if (!b || b->icon != &icon || b->mirror != mirror || b->w != full.w || b->h != full.h)
    {
        if (!b)
        {
            cache = std::make_shared<Built>();
            b     = static_cast<Built*>(cache.get());
        }
        build(*b, icon, full, mirror);
    }

    // A stroke's width is a length in the icon's units.
    const float k = icon.vb_w > 0.0f ? full.w / icon.vb_w : 1.0f;

    // Drawn translucent -- an item's opacity, or a tint with alpha -- the icon
    // is faded as one picture, not path by path over the
    // SVG into: drawn opaque into a layer, and the layer drawn back once.
    // Straight onto the screen, every place two strokes cross (a spine meeting
    // a cover's outline, a round cap over a line) was faded twice and showed
    // as a darker dot. An opaque icon is drawn straight, at no extra cost.
    const float tint_a = tint ? (float)(tint >> 24) / 255.0f : 1.0f;
    const bool  group  = c.dl->opacity() * tint_a < 0.999f;
    int         pass   = -1;
    if (group)
    {
        float reach = 1.0f;
        for (int i = 0; i < icon.n_paths; ++i)
            if (icon.paths[i].stroke_width * k * 0.5f + 1.0f > reach)
                reach = icon.paths[i].stroke_width * k * 0.5f + 1.0f;
        // On whole pixels where the coordinates are the display's: faded
        // icons are small and crisp, and half a pixel off they blurred.
        pass = c.dl->begin_layer(fit_paint_layer_box(
            *c.dl, ClipRect{ full.x - reach, full.y - reach, full.x + full.w + reach, full.y + full.h + reach }));
        tint = tint ? (tint | 0xFF000000u) : 0;
    }

    // The paths are at the icon's own top-left (build()).
    c.dl->push_transform(Mat2D::translate(full.x, full.y));
    for (int i = 0; i < icon.n_paths; ++i)
    {
        const VectorPath& vp = icon.paths[i];
        const Path&       p  = b->paths[(size_t)i];
        if (p.empty())
            continue;

        // A tint replaces the colour but keeps how opaque the shape was drawn.
        auto colour = [&](uint32_t own) {
            if (!tint)
                return own;
            const uint32_t a = ((own >> 24) * (tint >> 24) + 127) / 255;
            return with_alpha(tint, a);
        };

        if (vp.fill >> 24)
        {
            if (b->split_used[(size_t)i])
                fill_path(*c.dl, b->splits[(size_t)i], colour(vp.fill), FillRule::OddEven);
            else
                fill_path(*c.dl, p, colour(vp.fill), vp.even_odd ? FillRule::OddEven : FillRule::Winding);
        }

        if ((vp.stroke >> 24) && vp.stroke_width > 0.0f)
        {
            StrokeStyle s;
            s.width       = vp.stroke_width * k;
            s.cap         = (Cap)vp.cap;
            s.join        = (Join)vp.join;
            s.miter_limit = vp.miter_limit;
            stroke_path(*c.dl, p, colour(vp.stroke), s);
        }
    }
    c.dl->pop_transform();

    if (group)
        c.dl->end_layer(pass, EffectParams{}, tint_a);
}

} // namespace

void install_vector_icons(const VectorIcon* const* icons, int count)
{
    detail::add_vector_icons(icons, count, &paint_icon);
}

} // namespace dil
