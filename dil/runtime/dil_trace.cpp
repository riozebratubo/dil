// DIL - trace markers: see dil_trace.h.

#include "dil/runtime/dil_trace.h"

#if defined(__ANDROID__)
#include <android/trace.h>
#include <cstdint>
#include <dlfcn.h>
#endif

namespace dil {
namespace trace {

#if defined(__ANDROID__)

namespace {

// Looked up once, as the library loads (decode workers trace too, and the
// build has -fno-threadsafe-statics): ATrace_setCounter is API 29.
struct Api
{
    bool (*is_enabled)()                       = nullptr;
    void (*begin)(const char*)                 = nullptr;
    void (*end)()                              = nullptr;
    void (*counter)(const char*, int64_t)      = nullptr;
    Api()
    {
        void* lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
        if (!lib)
            return;
        is_enabled = (bool (*)())dlsym(lib, "ATrace_isEnabled");
        begin      = (void (*)(const char*))dlsym(lib, "ATrace_beginSection");
        end        = (void (*)())dlsym(lib, "ATrace_endSection");
        counter    = (void (*)(const char*, int64_t))dlsym(lib, "ATrace_setCounter");   // API 29
    }
};

const Api g_api;

const Api& api() { return g_api; }

} // namespace

bool enabled() { return api().is_enabled && api().is_enabled(); }

void begin(const char* name)
{
    if (api().begin)
        api().begin(name);
}

void end()
{
    if (api().end)
        api().end();
}

void counter(const char* name, long long value)
{
    if (api().counter && enabled())
        api().counter(name, (int64_t)value);
}

#endif   // elsewhere: the header's inline nothing

} // namespace trace
} // namespace dil
