// Probe: what dil::Path makes of the arc a BusySpinner asks for -- three
// quarters of a small ring. Built by hand:
//
//   cl /nologo /std:c++17 /EHsc /I. tests\controls-core\probe\arc_probe.cpp
//      dil\render\dil_path.cpp /Fe:build\arc_probe.exe
#include "dil/render/dil_path.h"

#include <stdio.h>

int main()
{
    dil::Path p;
    p.move_to(dil::Vec2(18.0f, 2.0f));
    p.arc_to(dil::Vec2(2.0f, 18.0f), 16.0f, 16.0f, 0.0f, true, true);

    printf("contours %d\n", p.contour_count());
    for (int i = 0; i < p.contour_count(); ++i)
    {
        const dil::Vec2* pts = p.contour(i);
        const int        n   = p.contour_size(i);
        printf("contour %d: %d points\n", i, n);
        for (int k = 0; k < n; ++k)
            printf("  %7.2f %7.2f\n", (double)pts[k].x, (double)pts[k].y);
    }
    return 0;
}
