import io

OLD_START = "    const Vec2     uv   = draw_shared().white_uv;\n"
NEW = '''    const Vec2     uv   = draw_shared().white_uv;
    const uint32_t colt = col_clear(col);
    const float    aa   = dl.fringe_px() * 0.5f;

    // The two offset copies of one contour: `in` half a pixel towards the
    // filled side, `out` half a pixel away from it. The opaque part is cut from
    // the first, the fringe is the strip between them, and the true outline
    // runs down the middle.
    struct Offset
    {
        std::vector<Vec2> in, out;
    };

    std::vector<Offset> offs((size_t)rings.size());
    std::vector<Vec2>   edges, normals;

    // Wound so that `left_of` gives the normal pointing away from the filled
    // region: the outer contour the way area2 reports positive, every hole the
    // other way. That is also what makes a bridged contour a polygon rather
    // than a figure of eight.
    for (int i = 0; i < (int)rings.size(); ++i)
    {
        std::vector<Vec2>& q = rings[(size_t)i].pts;
        const float        a = area2(q.data(), (int)q.size());
        if ((a < 0.0f) != rings[(size_t)i].hole)
            std::reverse(q.begin(), q.end());

        const int n = (int)q.size();
        edges.resize((size_t)n);
        normals.resize((size_t)n);
        for (int a0 = n - 1, b = 0; b < n; a0 = b++)
            edges[(size_t)a0] = unit(left_of(Vec2(q[(size_t)b].x - q[(size_t)a0].x,
                                                  q[(size_t)b].y - q[(size_t)a0].y)));

        Offset& o = offs[(size_t)i];
        o.in.resize((size_t)n);
        o.out.resize((size_t)n);
        for (int a0 = n - 1, b = 0; b < n; a0 = b++)
        {
            normals[(size_t)b] = corner_normal(edges[(size_t)a0], edges[(size_t)b]);
            const Vec2& m = normals[(size_t)b];
            o.in[(size_t)b]  = Vec2(q[(size_t)b].x - m.x * aa, q[(size_t)b].y - m.y * aa);
            o.out[(size_t)b] = Vec2(q[(size_t)b].x + m.x * aa, q[(size_t)b].y + m.y * aa);
        }
    }

    std::vector<Vec2> poly;
    std::vector<int>  tris;

    dl.prim_begin();

    // ---- the interiors -----------------------------------------------------
    //
    // Cut from the offset contours rather than from the true ones, so that a
    // hole bridged into the ring around it does not have its two coincident
    // bridge edges pulled apart into a slit a pixel wide.
    for (int i = 0; i < (int)rings.size(); ++i)
    {
        if (rings[(size_t)i].hole)
            continue;

        poly = offs[(size_t)i].in;
        for (int j = 0; j < (int)rings.size(); ++j)
            if (rings[(size_t)j].hole && rings[(size_t)j].into == i)
                bridge_hole(poly, offs[(size_t)j].in);

        const int np = (int)poly.size();
        if (np < 3)
            continue;

        tris.clear();
        ear_clip(poly, tris);

        const DrawIdx base = dl.vtx_index();
        dl.prim_reserve(tris.size(), (size_t)np);
        for (int k = 0; k < np; ++k)
            dl.prim_vtx(poly[(size_t)k], uv, col);
        for (size_t k = 0; k + 2 < tris.size(); k += 3)
        {
            dl.prim_idx(base + (DrawIdx)tris[k]);
            dl.prim_idx(base + (DrawIdx)tris[k + 1]);
            dl.prim_idx(base + (DrawIdx)tris[k + 2]);
        }
    }

    // ---- the fringes -------------------------------------------------------
    //
    // One strip per contour, holes included: a hole has an outline to soften
    // exactly as the outside does.
    for (int i = 0; i < (int)rings.size(); ++i)
    {
        const Offset& o = offs[(size_t)i];
        const int     n = (int)o.in.size();
        if (n < 3)
            continue;

        const DrawIdx base = dl.vtx_index();
        dl.prim_reserve((size_t)n * 6, (size_t)n * 2);
        for (int k = 0; k < n; ++k)
        {
            dl.prim_vtx(o.in[(size_t)k], uv, col);
            dl.prim_vtx(o.out[(size_t)k], uv, colt);
        }
        for (int a0 = n - 1, b = 0; b < n; a0 = b++)
        {
            const DrawIdx ia = base + (DrawIdx)(a0 * 2), oa = ia + 1;
            const DrawIdx ib = base + (DrawIdx)(b * 2),  ob = ib + 1;
            dl.prim_idx(ib); dl.prim_idx(ia); dl.prim_idx(oa);
            dl.prim_idx(oa); dl.prim_idx(ob); dl.prim_idx(ib);
        }
    }

    dl.prim_end();
}
'''

p = 'dil/render/dil_path.cpp'
s = io.open(p, encoding='utf-8', newline='').read()
i = s.index(OLD_START)
# fill_path is the last function before the SVG section's banner.
j = s.index('//-----------------------------------------------------------------------------\n// The SVG path subset', i)
s = s[:i] + NEW + '\n' + s[j:]
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
