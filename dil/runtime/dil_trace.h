// DIL - trace markers for a system trace: named slices on the calling thread
// that Perfetto and systrace show beside the scheduler, the CPU frequencies
// and the graphics stack. Android: ATrace (android/trace.h, API 23), shown when
// the app is traced (`perfetto ... -a <package>`, or atrace's app tag); a
// check of whether tracing is on costs a read of one flag, so the markers stay
// in release builds. Elsewhere they do nothing.
//
//     DIL_TRACE("decode");                  // a slice to the end of the scope
//     dil::trace::begin("frame"); ... dil::trace::end();
//
// The frame's build and its steps (dil.h's kPhase*) are traced as slices of
// those names under "build" whenever tracing is on; Android's host adds "dil
// frame", "gpu submit" and "swap", and DIL "damage", "frame tasks", "upload
// picture" and "decode picture"; each paint-cache recording is "record WxH"
// (dil.cpp), nested as they nest.
#pragma once

namespace dil {
namespace trace {

#if defined(__ANDROID__)
// Whether a trace is recording this app now.
bool enabled();
void begin(const char* name);   // a slice opened on this thread
void end();                     // the innermost slice this thread opened
// A value over time ("uploads", "decodes in flight").
void counter(const char* name, long long value);
#else
// Nothing to trace into: inline, so a build without dil_trace.cpp links.
inline bool enabled() { return false; }
inline void begin(const char*) {}
inline void end() {}
inline void counter(const char*, long long) {}
#endif

struct Scope
{
    bool on;
    explicit Scope(const char* name) : on(enabled())
    {
        if (on)
            begin(name);
    }
    ~Scope()
    {
        if (on)
            end();
    }
    Scope(const Scope&)            = delete;
    Scope& operator=(const Scope&) = delete;
};

} // namespace trace
} // namespace dil

#define DIL_TRACE_CAT2(a, b) a##b
#define DIL_TRACE_CAT(a, b)  DIL_TRACE_CAT2(a, b)
#define DIL_TRACE(name)      ::dil::trace::Scope DIL_TRACE_CAT(dil_trace_scope_, __LINE__)(name)
