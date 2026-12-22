// Dense comparison of the rewritten dil_easing.cpp with the one before (git HEAD).
#include "dil/runtime/dil_easing.h"
#include <math.h>
#include <stdio.h>
namespace dil_old { float ease(const dil::EasingCurve& c, float t); }
int main()
{
    const float opts[3][3] = { { 1.0f, 0.3f, 1.70158f }, { 1.6f, 0.45f, 3.0f }, { 0.5f, 0.2f, 0.5f } };
    double worst = 0; int wt = -1;
    for (int e = 0; e <= (int)dil::Easing::CosineCurve; ++e)
        for (auto& o : opts)
        {
            dil::EasingCurve c((dil::Easing)e, o[0], o[1], o[2]);
            for (int i = -10; i <= 20010; ++i)
            {
                const float t = i / 20000.0f;
                const double d = fabs(dil::ease(c, t) - dil_old::ease(c, t));
                if (d > worst) { worst = d; wt = e; }
            }
        }
    printf("worst difference %.3g (curve %d)\n", worst, wt);
    return worst < 1e-5 ? 0 : 1;
}
