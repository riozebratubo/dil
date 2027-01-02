#pragma once

// A line in the log: logcat (tag "appskeleton") on the phone, stderr on the
// desktop. An app's stderr goes
// nowhere on Android, so this is what makes its diagnostics readable there.

#include <cstdarg>
#include <cstdio>

#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace skeleton {

inline void log(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
#ifdef __ANDROID__
    __android_log_vprint(ANDROID_LOG_INFO, "appskeleton", fmt, ap);
#else
    fputs("appskeleton: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
#endif
    va_end(ap);
}

} // namespace skeleton
