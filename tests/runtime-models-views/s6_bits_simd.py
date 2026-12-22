"""v9 stage 6, from profiling the scale page: Bits::intersects() -- a dirty
check run for every block and every copy at every flush level -- stopped at
the first word that answered, which keeps the compiler from vectorising it.
It, any() and intersects_both() now fold every word and answer once; the
results are the same."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

h = Patch('dil/runtime/dil.h')
h.rep(r'''    bool any() const
    {
        for (int i = 0; i < NW; ++i)
            if (w[i]) return true;
        return false;
    }

    bool intersects(const uint64_t* m) const
    {
        for (int i = 0; i < NW; ++i)
            if (w[i] & m[i]) return true;
        return false;
    }''', r'''    // These fold every word rather than stopping at the first that answers:
    // a loop without an early exit is one the compiler vectorises, and they
    // are asked of every copy at every flush level (v9 stage 6).
    bool any() const
    {
        uint64_t acc = 0;
        for (int i = 0; i < NW; ++i)
            acc |= w[i];
        return acc != 0;
    }

    bool intersects(const uint64_t* m) const
    {
        uint64_t acc = 0;
        for (int i = 0; i < NW; ++i)
            acc |= w[i] & m[i];
        return acc != 0;
    }''')
h.rep(r'''    bool intersects_both(const uint64_t* a, const uint64_t* b) const
    {
        for (int i = 0; i < NW; ++i)
            if (w[i] & a[i] & b[i]) return true;
        return false;
    }''', r'''    bool intersects_both(const uint64_t* a, const uint64_t* b) const
    {
        uint64_t acc = 0;
        for (int i = 0; i < NW; ++i)
            acc |= w[i] & a[i] & b[i];
        return acc != 0;
    }''')
h.save()
print('ok')
