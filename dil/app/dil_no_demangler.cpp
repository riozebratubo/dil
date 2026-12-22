// The demangler, left out of release builds.
//
// libc++abi's default terminate handler (cxa_default_handlers.cpp.o) names the
// type of an uncaught exception with __cxa_demangle -- about 60 KB of demangler
// in every APK. DIL compiles with -fno-exceptions, but the handler is linked
// anyway: libc++'s prebuilt string.cpp.o, chrono.cpp.o, future.cpp.o and
// stdexcept.cpp.o were built with exceptions and reach std::terminate, and
// --gc-sections cannot drop what the handler table keeps alive (dil/README.md
// "What this costs on the device"; `lld --why-extract` lists the chain).
//
// Defining the one symbol here means the archive's cxa_demangle.cpp.o is never
// extracted. Nothing in DIL calls it; the only cost is that a release build
// dying of an uncaught exception from inside libc++ prints the type's mangled
// name ("terminating due to uncaught exception of type NSt6__ndk1...") instead
// of the demangled one. Debug builds do not compile this file and keep it, and
// so does a release build whose dil_app() says DEMANGLER (dil_app_extras.cmake).
// tools/size-report.ps1 keeps the demangler as a line of its own.

#include <stddef.h>

extern "C" char* __cxa_demangle(const char*, char*, size_t*, int* status)
{
    if (status)
        *status = -2;   // "not a valid mangled name": the caller prints it as it is
    return nullptr;
}
