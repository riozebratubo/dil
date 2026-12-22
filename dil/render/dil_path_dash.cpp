// DIL - dashed strokes. See dash_path() in dil_path.h.
//
// Done before stroking rather than inside the stroker: a dash is an open run of
// the same polyline, and stroking runs is what the stroker already does, caps
// and joins included. Linked only by a screen that dashes a stroke.
#include "dil/render/dil_path.h"

#include <math.h>

#include <vector>

namespace dil {

namespace {

// A run of nothing is drawn as a dot: a contour a hair long, pointing the way
// the path was going, which a round or a square cap turns into one.
constexpr float kDot = 0.001f;

// How many periods of the pattern a path may span before it is drawn solid:
// A limit on repetitions.
constexpr float kRepetitionLimit = 10000.0f;

void append_run(Path& out, const std::vector<Vec2>& run)
{
    if (run.empty())
        return;
    out.move_to(run[0]);
    for (size_t i = 1; i < run.size(); ++i)
        out.line_to(run[i]);
}

} // namespace

void dash_path(const Path& in, const float* pattern, int count, float offset, Path& out)
{
    out.clear();
    out.set_tolerance(in.tolerance());
    if (!pattern || count <= 0)
        return;

    // An odd-length pattern repeats twice over, as SVG has it, so
    // that what was a dash the first time round is a gap the second.
    float pat[64];
    int   n     = 0;
    float total = 0.0f;
    for (int rep = 0; rep < ((count & 1) ? 2 : 1); ++rep)
        for (int i = 0; i < count && n < 64; ++i)
        {
            const float v = pattern[i] > 0.0f ? pattern[i] : 0.0f;
            pat[n++] = v;
            total += v;
        }
    if ((n & 1) != 0)
        total -= pat[--n];   // a pattern cut short at 64 still alternates
    if (!(total > 0.0f) || n < 2)
        return;   // nothing but zeros: no dash is ever on long enough to show

    // A pattern far too fine for the path is drawn solid
    // (the reference's rule: the path's extent over the pattern's length
    // past 10000 repetitions): a Canvas with a lineWidth
    // of 1e-6 and setLineDash([1, 1]), or a Shape's dashPattern of [1e-4,
    // 1e-4], cut a line into billions of runs and the frame never came back.
    {
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
        bool  any = false;
        for (int ci = 0; ci < in.contour_count(); ++ci)
        {
            const Vec2* pts = in.contour(ci);
            for (int k = 0; k < in.contour_size(ci); ++k)
            {
                const Vec2 q = pts[k];
                x0  = any ? fminf(x0, q.x) : q.x;
                y0  = any ? fminf(y0, q.y) : q.y;
                x1  = any ? fmaxf(x1, q.x) : q.x;
                y1  = any ? fmaxf(y1, q.y) : q.y;
                any = true;
            }
        }
        const float extent = fmaxf(x1 - x0, y1 - y0);
        if (!(extent / total <= kRepetitionLimit))
        {
            out = in;
            return;
        }
    }

    // Kept across contours so nothing is allocated per run after the first.
    std::vector<std::vector<Vec2>> runs;
    size_t used = 0;
    auto new_run = [&](Vec2 p) {
        if (used == runs.size())
            runs.emplace_back();
        runs[used].clear();
        runs[used].push_back(p);
        ++used;
    };

    for (int ci = 0; ci < in.contour_count(); ++ci)
    {
        const Vec2* pts    = in.contour(ci);
        const int   np     = in.contour_size(ci);
        const bool  closed = in.contour_closed(ci);
        if (np < 2)
            continue;

        // Each contour starts the pattern again, at the offset.
        int   pi   = 0;
        float left = pat[0];
        float skip = fmodf(offset, total);
        if (skip < 0.0f)
            skip += total;
        while (skip > 0.0f)
        {
            if (skip < left)
            {
                left -= skip;
                break;
            }
            skip -= left;
            pi   = (pi + 1) % n;
            left = pat[pi];
        }

        used = 0;
        bool       drawing    = (pi & 1) == 0;
        const bool start_on   = drawing;
        Vec2       last_dir(1.0f, 0.0f);
        if (drawing)
            new_run(pts[0]);

        const int segs = closed ? np : np - 1;
        for (int s = 0; s < segs; ++s)
        {
            const Vec2  a = pts[s];
            const Vec2  b = pts[(s + 1) % np];
            const Vec2  d(b.x - a.x, b.y - a.y);
            const float L = sqrtf(d.x * d.x + d.y * d.y);
            if (!(L > kSamePoint))
                continue;   // the closing segment of a contour that ends on its start
            const Vec2 u(d.x / L, d.y / L);
            last_dir = u;

            float t = 0.0f;   // how far along this segment
            for (;;)
            {
                // An entry that ends exactly at the segment's end is carried
                // into the next one, so a boundary on a corner makes no run of
                // nothing; at the contour's end it is simply dropped.
                if (left >= L - t)
                {
                    left -= L - t;
                    if (drawing)
                        runs[used - 1].push_back(b);
                    break;
                }
                // The current entry ends inside this segment.
                t += left;
                const Vec2 at(a.x + u.x * t, a.y + u.y * t);
                if (drawing)
                {
                    std::vector<Vec2>& r = runs[used - 1];
                    const Vec2 p0 = r.back();
                    if (r.size() == 1 && fabsf(p0.x - at.x) < 1e-6f && fabsf(p0.y - at.y) < 1e-6f)
                        r.push_back(Vec2(at.x + u.x * kDot, at.y + u.y * kDot));
                    else
                        r.push_back(at);
                }
                else
                {
                    new_run(at);
                }
                drawing = !drawing;
                pi      = (pi + 1) % n;
                left    = pat[pi];
            }
        }

        // A gap that ends exactly where an open contour does, before a dash of
        // no length: that dot is on the path, at its very end.
        if (!closed && !drawing && left <= 0.0f && pat[(pi + 1) % n] <= 0.0f)
        {
            new_run(pts[np - 1]);
            runs[used - 1].push_back(Vec2(pts[np - 1].x + last_dir.x * kDot,
                                          pts[np - 1].y + last_dir.y * kDot));
        }

        // A dash still open where the contour ends is cut there; one that is a
        // single point (the contour ended exactly as it began) is a dot.
        if (drawing && used > 0 && runs[used - 1].size() == 1)
        {
            const Vec2 p = runs[used - 1][0];
            runs[used - 1].push_back(Vec2(p.x + last_dir.x * kDot, p.y + last_dir.y * kDot));
        }

        // A closed contour drawn the whole way round is the contour, closed.
        if (closed && start_on && drawing && used == 1 && left > 0.0f &&
            runs[0].size() >= (size_t)np)
        {
            append_run(out, runs[0]);
            out.close();
            continue;
        }

        // A closed contour that ends inside a dash and began inside one: the
        // two are one dash through the point it was closed at, so it gets a
        // join there rather than two caps.
        size_t from = 0;
        if (closed && start_on && drawing && used >= 2)
        {
            std::vector<Vec2>& tail = runs[used - 1];
            const std::vector<Vec2>& head = runs[0];
            for (size_t k = 1; k < head.size(); ++k)
                tail.push_back(head[k]);
            from = 1;
        }
        for (size_t k = from; k < used; ++k)
            append_run(out, runs[k]);
    }
}

} // namespace dil
