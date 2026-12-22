// dilc: room to recurse. See dil_stack.h.
//
// A file of its own because of <windows.h>, whose macros (ERROR, IN, OUT,
// min, max, near, far) the rest of the compiler does not want to meet.
#include "dil_stack.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#endif

namespace dilc {

namespace {

#ifdef _WIN32
DWORD WINAPI thunk(LPVOID p)
{
    (*static_cast<const std::function<void()>*>(p))();
    return 0;
}
#else
void* thunk(void* p)
{
    (*static_cast<const std::function<void()>*>(p))();
    return nullptr;
}
#endif

} // namespace

void run_with_stack(size_t bytes, const std::function<void()>& fn)
{
#ifdef _WIN32
    // Reserved, not committed: pages are touched as the stack grows into them.
    HANDLE h = CreateThread(nullptr, bytes, &thunk, const_cast<std::function<void()>*>(&fn),
                            STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!h)
    {
        fn();
        return;
    }
    WaitForSingleObject(h, INFINITE);
    CloseHandle(h);
#else
    pthread_attr_t attr;
    pthread_t      t;
    if (pthread_attr_init(&attr) != 0)
    {
        fn();
        return;
    }
    const bool sized   = pthread_attr_setstacksize(&attr, bytes) == 0;
    const bool started = sized && pthread_create(&t, &attr, &thunk,
                                                 const_cast<std::function<void()>*>(&fn)) == 0;
    pthread_attr_destroy(&attr);
    if (!started)
    {
        fn();
        return;
    }
    pthread_join(t, nullptr);
#endif
}

} // namespace dilc
