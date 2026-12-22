"""v9 stage 6: what a copy holds on the heap is the median of the last 63
measurements rather than their mean. Measuring the whole heap around a copy
being made also catches whatever else grew then -- a glyph atlas, a vector
elsewhere doubling -- and one such outlier moved the mean by tens of KB. The
samples are kept in preview builds only."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

p = Patch('dil/runtime/dil_pool.h')
p.rep(r'''#include <stddef.h>

#include <new>''', r'''#include <stddef.h>

#include <algorithm>
#include <new>''')
p.rep(r'''    // What making a copy asked of the heap beyond the copy itself, as the
    // preview measures it around a view's copies: `bytes` is how far the heap
    // grew, and `new_memory` whether the copy's own object was part of that.
    // -1 until something is measured. Nothing measures on a device.
    void note_heap(long long bytes, bool new_memory)
    {
        if (new_memory)
            bytes -= (long long)sizeof(T);
        heap_sum_ += bytes > 0 ? bytes : 0;
        ++heap_n_;
    }
    long heap_per_copy() const { return heap_n_ ? (long)(heap_sum_ / heap_n_) : -1; }
''', r'''    // What making a copy asked of the heap beyond the copy itself, as the
    // preview measures it around a view's copies: `bytes` is how far the heap
    // grew, and `new_memory` whether the copy's own object was part of that.
    // The median of the last measurements, since the heap can grow for other
    // reasons while a copy is made; -1 until something is measured. Nothing
    // measures on a device.
#ifdef DIL_PREVIEW
    void note_heap(long long bytes, bool new_memory)
    {
        if (new_memory)
            bytes -= (long long)sizeof(T);
        heap_[heap_at_++ % kHeapSamples] = bytes > 0 ? (long)bytes : 0;
    }
    long heap_per_copy() const
    {
        const size_t n = heap_at_ < kHeapSamples ? heap_at_ : kHeapSamples;
        if (n == 0)
            return -1;
        long v[kHeapSamples];
        std::copy(heap_, heap_ + n, v);
        std::nth_element(v, v + n / 2, v + n);
        return v[n / 2];
    }
#else
    void note_heap(long long, bool) {}
    long heap_per_copy() const { return -1; }
#endif
''')
p.rep(r'''    size_t             allocated_ = 0;
    long long          heap_sum_  = 0;
    long long          heap_n_    = 0;
};''', r'''    size_t             allocated_ = 0;
#ifdef DIL_PREVIEW
    static constexpr size_t kHeapSamples = 63;
    long               heap_[kHeapSamples] = {};
    size_t             heap_at_ = 0;
#endif
};''')
p.save()
print('ok')
