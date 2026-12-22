"""v9 stage 6, from profiling the scale page: every flush level asks every copy
whether any of its 25 words is dirty, and nearly all copies are clean. Bits now
carries a hint -- set by every write, cleared when a clear leaves nothing -- and
a clean set answers without reading its words. Generated code only writes the
bits through these methods."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

h = Patch('dil/runtime/dil.h')
h.rep(r'''struct Bits
{
    uint64_t w[NW] = {};

    void set_all()                  { for (int i = 0; i < NW; ++i) w[i] = ~0ull; }
    void clear()                    { for (int i = 0; i < NW; ++i) w[i] = 0ull; }
    void or_mask(const uint64_t* m) { for (int i = 0; i < NW; ++i) w[i] |= m[i]; }

    bool test(int i) const { return (w[i >> 6] >> (i & 63)) & 1ull; }
    void set(int i)        { w[i >> 6] |= 1ull << (i & 63); }
''', r'''struct Bits
{
    uint64_t w[NW] = {};

    // False only when no word has a bit set: every write sets it, and a clear
    // that leaves nothing takes it back. A clean set answers the questions
    // below without reading its words (v9 stage 6).
    bool maybe = false;

    void set_all()                  { for (int i = 0; i < NW; ++i) w[i] = ~0ull; maybe = true; }
    void clear()                    { for (int i = 0; i < NW; ++i) w[i] = 0ull; maybe = false; }
    void or_mask(const uint64_t* m) { for (int i = 0; i < NW; ++i) w[i] |= m[i]; maybe = true; }

    bool test(int i) const { return (w[i >> 6] >> (i & 63)) & 1ull; }
    void set(int i)        { w[i >> 6] |= 1ull << (i & 63); maybe = true; }
''')
h.rep(r'''    bool any() const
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
    }''', r'''    bool any() const
    {
        if (!maybe)
            return false;
        uint64_t acc = 0;
        for (int i = 0; i < NW; ++i)
            acc |= w[i];
        return acc != 0;
    }

    bool intersects(const uint64_t* m) const
    {
        if (!maybe)
            return false;
        uint64_t acc = 0;
        for (int i = 0; i < NW; ++i)
            acc |= w[i] & m[i];
        return acc != 0;
    }''')
h.rep(r'''    void clear_mask(const uint64_t* m) { for (int i = 0; i < NW; ++i) w[i] &= ~m[i]; }

    bool intersects_both(const uint64_t* a, const uint64_t* b) const
    {
        uint64_t acc = 0;''', r'''    void clear_mask(const uint64_t* m)
    {
        uint64_t acc = 0;
        for (int i = 0; i < NW; ++i)
        {
            w[i] &= ~m[i];
            acc |= w[i];
        }
        maybe = acc != 0;
    }

    bool intersects_both(const uint64_t* a, const uint64_t* b) const
    {
        if (!maybe)
            return false;
        uint64_t acc = 0;''')
h.save()
print('ok')
