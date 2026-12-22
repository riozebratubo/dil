import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

F = 'dil/render/dil_path.cpp'

edit(F,
'''        // ---- the interior ---------------------------------------------------
        //
        // Cut from the contour pulled half a pixel inwards, so that the fringe
        // drawn round the true outline starts where the opaque part stops.
        poly = rings[(size_t)i].pts;
        for (int j = 0; j < (int)rings.size(); ++j)
            if (rings[(size_t)j].hole && rings[(size_t)j].into == i)
                bridge_hole(poly, rings[(size_t)j].pts);

        // Ear clipping wants one winding; the fringe below wants the outward
        // normal, which is the other. Both are derived from the same order.
        const bool flip = area2(poly.data(), (int)poly.size()) < 0.0f;
        if (flip)
            std::reverse(poly.begin(), poly.end());

        inner.resize(poly.size());
        normals.resize(poly.size());
        const int np = (int)poly.size();
        for (int a = np - 1, b = 0; b < np; a = b++)
        {
            const Vec2 d(poly[(size_t)b].x - poly[(size_t)a].x,
                         poly[(size_t)b].y - poly[(size_t)a].y);
            normals[(size_t)a] = unit(Vec2(-d.y, d.x));
        }
        for (int a = np - 1, b = 0; b < np; a = b++)
        {
            Vec2 m = corner_normal(normals[(size_t)a], normals[(size_t)b]);
            inner[(size_t)b] = Vec2(poly[(size_t)b].x - m.x * aa,
                                    poly[(size_t)b].y - m.y * aa);
            normals[(size_t)b] = m;   // kept for the ring below
        }

        tris.clear();
        ear_clip(inner, tris);

        const DrawIdx base = dl.vtx_index();
        dl.prim_reserve(tris.size() + (size_t)np * 6, (size_t)np * 2);
        for (int k = 0; k < np; ++k)
        {
            dl.prim_vtx(inner[(size_t)k], uv, col);
            dl.prim_vtx(Vec2(poly[(size_t)k].x + normals[(size_t)k].x * aa,
                             poly[(size_t)k].y + normals[(size_t)k].y * aa), uv, colt);
        }
        for (size_t k = 0; k + 2 < tris.size() + 1 && k + 2 < tris.size() + 1; k += 3)
        {
            if (k + 2 >= tris.size())
                break;
            dl.prim_idx(base + (DrawIdx)(tris[k] * 2));
            dl.prim_idx(base + (DrawIdx)(tris[k + 1] * 2));
            dl.prim_idx(base + (DrawIdx)(tris[k + 2] * 2));
        }''',
'''        // ---- the interior ---------------------------------------------------
        //
        // Cut from the contour pulled half a pixel inwards, so that the fringe
        // drawn round the true outline starts where the opaque part stops.
        //
        // One winding throughout: the outer contour the way `area2` reports
        // positive, every hole the other way, which is what makes the merged
        // contour a polygon rather than a figure of eight.
        poly = rings[(size_t)i].pts;
        if (area2(poly.data(), (int)poly.size()) < 0.0f)
            std::reverse(poly.begin(), poly.end());

        for (int j = 0; j < (int)rings.size(); ++j)
        {
            if (!rings[(size_t)j].hole || rings[(size_t)j].into != i)
                continue;
            std::vector<Vec2> h = rings[(size_t)j].pts;
            if (area2(h.data(), (int)h.size()) > 0.0f)
                std::reverse(h.begin(), h.end());
            bridge_hole(poly, h);
        }

        const int np = (int)poly.size();
        if (np < 3)
            continue;

        // The outward normal of each edge, then the corner normal at each
        // point. Two arrays, because the second pass reads the first's answers
        // either side of every point.
        edges.resize((size_t)np);
        normals.resize((size_t)np);
        inner.resize((size_t)np);
        for (int a = np - 1, b = 0; b < np; a = b++)
        {
            const Vec2 d(poly[(size_t)b].x - poly[(size_t)a].x,
                         poly[(size_t)b].y - poly[(size_t)a].y);
            edges[(size_t)a] = unit(left_of(d));
        }
        for (int a = np - 1, b = 0; b < np; a = b++)
        {
            normals[(size_t)b] = corner_normal(edges[(size_t)a], edges[(size_t)b]);
            inner[(size_t)b]   = Vec2(poly[(size_t)b].x - normals[(size_t)b].x * aa,
                                      poly[(size_t)b].y - normals[(size_t)b].y * aa);
        }

        tris.clear();
        ear_clip(inner, tris);

        const DrawIdx base = dl.vtx_index();
        dl.prim_reserve(tris.size() + (size_t)np * 6, (size_t)np * 2);
        for (int k = 0; k < np; ++k)
        {
            dl.prim_vtx(inner[(size_t)k], uv, col);
            dl.prim_vtx(Vec2(poly[(size_t)k].x + normals[(size_t)k].x * aa,
                             poly[(size_t)k].y + normals[(size_t)k].y * aa), uv, colt);
        }
        for (size_t k = 0; k + 2 < tris.size(); k += 3)
        {
            dl.prim_idx(base + (DrawIdx)(tris[k] * 2));
            dl.prim_idx(base + (DrawIdx)(tris[k + 1] * 2));
            dl.prim_idx(base + (DrawIdx)(tris[k + 2] * 2));
        }''')

edit(F,
'''    std::vector<Vec2> poly;
    std::vector<int>  tris;
    std::vector<Vec2> inner;
    std::vector<Vec2> normals;''',
'''    std::vector<Vec2> poly;
    std::vector<int>  tris;
    std::vector<Vec2> inner;
    std::vector<Vec2> edges;
    std::vector<Vec2> normals;''')

print('ok')
