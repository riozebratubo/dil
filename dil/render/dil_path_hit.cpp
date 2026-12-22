// DIL - is a point on a path. See path_fill_contains() in
// dil_path.h.
//
// What `containsMode: Shape.FillContains` asks of a tap: is it on what the
// Shape painted, rather than merely inside its box. Linked only by a screen
// that sets containsMode.
#include "dil/render/dil_path.h"

#include <math.h>

namespace dil {

bool path_fill_contains(const Path& p, Vec2 q, FillRule rule)
{
    int w = 0, crossings = 0;
    for (int ci = 0; ci < p.contour_count(); ++ci)
    {
        const Vec2* pts = p.contour(ci);
        const int   n   = p.contour_size(ci);
        if (n < 3)
            continue;
        for (int i = n - 1, j = 0; j < n; i = j++)
        {
            const Vec2  a = pts[i], b = pts[j];
            const float c = (b.x - a.x) * (q.y - a.y) - (q.x - a.x) * (b.y - a.y);
            if (a.y <= q.y)
            {
                if (b.y > q.y && c > 0.0f)
                {
                    ++w;
                    ++crossings;
                }
            }
            else if (b.y <= q.y && c < 0.0f)
            {
                --w;
                ++crossings;
            }
        }
    }
    return rule == FillRule::Winding ? w != 0 : (crossings & 1) != 0;
}

} // namespace dil
