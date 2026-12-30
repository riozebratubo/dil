// DIL with one thread: what a build for a microcontroller with no operating
// system is compiled with before anything else (-include, and DIL_NO_THREADS;
// dil_embedded.cmake does both for BOARD pico).
//
// The runtime uses std::mutex and std::thread where a phone has cores to
// spare: a picture decoded off the frame thread, dil::async, a SerialWorker.
// A C++ library built for a target with no threads has neither -- libstdc++
// for arm-none-eabi declares no std::mutex at all, and a std::thread that
// cannot be started -- so the runtime would not compile. Rather than a second
// spelling of every lock in the runtime, this gives such a library the names:
//
//   std::mutex, std::recursive_mutex   nothing to exclude: locking is free
//   std::condition_variable            nobody to wait for: a wait returns at
//                                      once, saying what its condition says
//   std::thread                        runs what it is given there and then,
//                                      and is over when its constructor returns
//
// So work "handed to another thread" is done by the call that hands it over:
// a picture is decoded when it is asked for, dil::async's work runs before
// async() returns. The results still arrive the way they always do -- posted
// to the frame -- so the code waiting for them does not change. What cannot
// be done this way is a loop that waits to be woken: SerialWorker's ends
// itself (dil_worker.cpp), and its tick is not run.
//
// Only where the library really has no threads (libstdc++ without gthreads):
// anywhere else this header declares nothing.
#pragma once

#if defined(__cplusplus)
// (The library says which it is, and whether it has threads, once any of its
// headers has been read.)
#include <cstddef>
#endif

#if defined(__cplusplus) && defined(__GLIBCXX__) && !defined(_GLIBCXX_HAS_GTHREADS)

// Everything of the library that names std::thread, before the name is taken.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace std {

class mutex
{
public:
    constexpr mutex() noexcept = default;
    mutex(const mutex&)            = delete;
    mutex& operator=(const mutex&) = delete;
    void lock() noexcept {}
    bool try_lock() noexcept { return true; }
    void unlock() noexcept {}
};

class recursive_mutex
{
public:
    recursive_mutex() noexcept = default;
    recursive_mutex(const recursive_mutex&)            = delete;
    recursive_mutex& operator=(const recursive_mutex&) = delete;
    void lock() noexcept {}
    bool try_lock() noexcept { return true; }
    void unlock() noexcept {}
};

enum class cv_status { no_timeout, timeout };

class condition_variable
{
public:
    condition_variable() noexcept = default;
    condition_variable(const condition_variable&)            = delete;
    condition_variable& operator=(const condition_variable&) = delete;
    void notify_one() noexcept {}
    void notify_all() noexcept {}
    template <class L>
    void wait(L&) noexcept {}
    template <class L, class P>
    void wait(L&, P pred) { (void)pred(); }
    template <class L, class R, class Pd>
    cv_status wait_for(L&, const chrono::duration<R, Pd>&) noexcept { return cv_status::timeout; }
    template <class L, class R, class Pd, class P>
    bool wait_for(L&, const chrono::duration<R, Pd>&, P pred) { return pred(); }
    template <class L, class C, class D>
    cv_status wait_until(L&, const chrono::time_point<C, D>&) noexcept { return cv_status::timeout; }
    template <class L, class C, class D, class P>
    bool wait_until(L&, const chrono::time_point<C, D>&, P pred) { return pred(); }
};

// What `std::thread` names from here on (the #define below).
class dil_inline_thread
{
public:
    using id = ::std::thread::id;

    dil_inline_thread() noexcept = default;
    template <class F, class... A,
              class = typename enable_if<!is_same<typename decay<F>::type, dil_inline_thread>::value>::type>
    explicit dil_inline_thread(F&& f, A&&... a)
    {
        ::std::invoke(::std::forward<F>(f), ::std::forward<A>(a)...);
    }
    dil_inline_thread(dil_inline_thread&&) noexcept            = default;
    dil_inline_thread& operator=(dil_inline_thread&&) noexcept = default;
    dil_inline_thread(const dil_inline_thread&)                = delete;

    bool joinable() const noexcept { return false; }
    void join() {}
    void detach() {}
    id   get_id() const noexcept { return id(); }
    static unsigned hardware_concurrency() noexcept { return 1; }
};

} // namespace std

#define thread dil_inline_thread

#endif
