// DIL - text as a path (PathText). See add_text_outline() in
// dil_path.h.
//
// The glyphs' own outlines, read from the font through stb_truetype -- the
// rasteriser the atlas already uses -- so nothing new is linked to get them,
// and only a screen that writes a PathText links this.
#include "dil/render/dil_path.h"

#include "dil/render/dil_font.h"
#include "dil/render/dil_font_detail.h"

#include <string.h>

#include <vector>

namespace dil {

void add_text_outline(Path& out, const char* family, float px, int weight, bool italic,
                      const char* text, Vec2 top_left, bool on_baseline)
{
    if (!text || !*text)
        return;
    px = font::size_px(px);
    const font::Selected sel = font::select(family ? family : "", weight, italic);
    if (!sel.face)
        return;

    // Built at the origin first: where the box's top is is only known once
    // every glyph is in.
    Path local;
    local.set_tolerance(out.tolerance());
    std::vector<font::detail::OutlinePt> pts;

    const char* s   = text;
    const char* end = text + strlen(text);
    float       pen = 0.0f;
    int         prev_gid = -1;
    font::Face* prev_face = nullptr;
    // A slant made up for a face with no italic of its own, as the atlas does.
    const float slant = sel.fake_italic ? 0.2f : 0.0f;

    while (s < end)
    {
        char32_t cp = 0;
        s += font::detail::utf8_next(s, end, &cp);
        font::Face* f   = font::detail::face_for_cp(sel.face, cp);
        const int   gid = font::detail::glyph_of(f, cp);
        const float k   = font::detail::unit_scale(f, px);
        if (f == prev_face && prev_gid >= 0)
            pen += font::detail::kern_px(f, prev_gid, gid, px);

        font::detail::glyph_outline(f, gid, pts);
        // Font units have y up; the screen's go down. Baseline at 0.
        auto at = [&](float x, float y) {
            const float yy = -y * k;
            return Vec2(pen + x * k - yy * slant, yy);
        };
        for (const font::detail::OutlinePt& p : pts)
        {
            switch (p.op)
            {
            case 0:
                if (local.has_current())
                    local.close();
                local.move_to(at(p.x, p.y));
                break;
            case 1:
                local.line_to(at(p.x, p.y));
                break;
            case 2:
                local.quad_to(at(p.cx, p.cy), at(p.x, p.y));
                break;
            default:
                local.cubic_to(at(p.cx, p.cy), at(p.cx1, p.cy1), at(p.x, p.y));
                break;
            }
        }
        if (local.has_current())
            local.close();

        pen += font::detail::glyph_advance_px(f, gid, px);
        prev_gid  = gid;
        prev_face = f;
    }

    if (local.empty())
        return;
    // Built with the baseline at 0.
    Vec2 lo, hi;
    local.bounds(lo, hi);
    const Vec2 d(top_left.x, on_baseline ? top_left.y : top_left.y - lo.y);
    for (int ci = 0; ci < local.contour_count(); ++ci)
    {
        const Vec2* q = local.contour(ci);
        const int   n = local.contour_size(ci);
        if (n < 2)
            continue;
        out.move_to(Vec2(q[0].x + d.x, q[0].y + d.y));
        for (int i = 1; i < n; ++i)
            out.line_to(Vec2(q[i].x + d.x, q[i].y + d.y));
        if (local.contour_closed(ci))
            out.close();
    }
}

} // namespace dil
