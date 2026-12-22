// DIL: where the copies of a repeated block live.
//
// A copy is allocated -- nothing else in a screen is -- because how many there
// are is only known while running, and each has to keep its address while the
// run of them grows and shrinks. A copy that goes away is destroyed at once, so
// nothing it held outlives it, but its memory is kept and the next copy is
// built in it. So a block whose model keeps changing allocates only when it
// reaches a size it has not had before, and everything is given back with the
// component.
#pragma once

#include <stddef.h>

#include <algorithm>
#include <new>
#include <utility>
#include <vector>

namespace dil {

template <class T>
class Pool
{
public:
    Pool() = default;
    Pool(const Pool&) = delete;
    Pool& operator=(const Pool&) = delete;

    ~Pool()
    {
        for (void* p : free_)
            give_back(p);
    }

    template <class... A>
    T* make(A&&... a)
    {
        void* at = nullptr;
        if (!free_.empty())
        {
            at = free_.back();
            free_.pop_back();
        }
        else
        {
            at = take();
            ++allocated_;
        }
        ++made_;
        return new (at) T(std::forward<A>(a)...);
    }

    void drop(T* t)
    {
        if (!t)
            return;
        t->~T();
        ++dropped_;
        free_.push_back(t);
    }

    // Gives back the memory of all but `keep` spares.
    void trim(size_t keep)
    {
        while (free_.size() > keep)
        {
            give_back(free_.back());
            free_.pop_back();
        }
    }

    // Memory kept for copies that do not exist right now; how many copies were
    // ever made and dropped; and how many times it asked the heap for one.
    size_t spare() const { return free_.size(); }
    size_t made() const { return made_; }
    size_t dropped() const { return dropped_; }
    size_t allocated() const { return allocated_; }

    // What making a copy asked of the heap beyond the copy itself, as the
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

private:
    // A copy's memory, aligned as T asks: plain new only promises
    // __STDCPP_DEFAULT_NEW_ALIGNMENT__, which a type with an alignas() above
    // it does not get.
    static void* take()
    {
        if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
            return ::operator new(sizeof(T), std::align_val_t(alignof(T)));
        else
            return ::operator new(sizeof(T));
    }
    static void give_back(void* p)
    {
        if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
            ::operator delete(p, std::align_val_t(alignof(T)));
        else
            ::operator delete(p);
    }

    std::vector<void*> free_;
    size_t             made_      = 0;
    size_t             dropped_   = 0;
    size_t             allocated_ = 0;
#ifdef DIL_PREVIEW
    static constexpr size_t kHeapSamples = 63;
    long               heap_[kHeapSamples] = {};
    size_t             heap_at_ = 0;
#endif
};

// A block's copies, in order, and the pool they are made from.
template <class T>
class Copies
{
public:
    Copies() = default;
    Copies(const Copies&) = delete;
    Copies& operator=(const Copies&) = delete;
    ~Copies() { clear(); }

    size_t size() const { return v_.size(); }
    bool   empty() const { return v_.empty(); }
    T*     operator[](size_t i) const { return v_[i]; }

    typename std::vector<T*>::const_iterator begin() const { return v_.begin(); }
    typename std::vector<T*>::const_iterator end() const { return v_.end(); }

    template <class... A>
    T* push_back(A&&... a)
    {
        T* t = pool_.make(std::forward<A>(a)...);
        v_.push_back(t);
        return t;
    }

    void pop_back()
    {
        T* t = v_.back();
        v_.pop_back();
        pool_.drop(t);
    }

    void clear()
    {
        while (!v_.empty())
            pop_back();
    }

    // For dil::apply_op, which inserts, removes and moves in place.
    std::vector<T*>& items() { return v_; }
    Pool<T>&         pool() { return pool_; }
    const Pool<T>&   pool() const { return pool_; }

private:
    Pool<T>         pool_;   // declared first, so it outlives the copies
    std::vector<T*> v_;
};

} // namespace dil
