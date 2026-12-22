import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

F = 'dil/render/dil_path.cpp'

edit(F,
'''#include <math.h>
#include <stdlib.h>
#include <string.h>''',
'''#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>''')

# A dot drawn as two half-discs, without the comma operator that was holding
# them together.
edit(F,
'''            // A contour of one point is a dot, and only a round cap shows it.
            if (n == 1 && style.cap == Cap::Round)
                emit_round_cap(dl, src[0], Vec2(1.0f, 0.0f), Vec2(0.0f, 1.0f),
                               half_in, half_out, tol, col),
                emit_round_cap(dl, src[0], Vec2(-1.0f, 0.0f), Vec2(0.0f, -1.0f),
                               half_in, half_out, tol, col);
            continue;''',
'''            // A contour of one point is a dot, and only a round cap shows it:
            // two half-discs back to back.
            if (n == 1 && style.cap == Cap::Round)
            {
                emit_round_cap(dl, src[0], Vec2(1.0f, 0.0f), Vec2(0.0f, 1.0f),
                               half_in, half_out, tol, col);
                emit_round_cap(dl, src[0], Vec2(-1.0f, 0.0f), Vec2(0.0f, -1.0f),
                               half_in, half_out, tol, col);
            }
            continue;''')

edit(F,
'''        st.clear();
        const int segs = closed ? n : n - 1;
        for (int i = 0; i < n; ++i)''',
'''        st.clear();
        for (int i = 0; i < n; ++i)''')

edit(F,
'''        }
        (void)segs;

        emit_strip(dl, st, closed, col);''',
'''        }

        emit_strip(dl, st, closed, col);''')

print('ok')
