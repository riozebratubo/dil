#pragma once

// DIL's log: one line to logcat on the phone (under the tag given), to stderr
// on the desktop as "tag: text". What DIL itself says when something goes
// wrong goes through here, and so may an app's own diagnostics:
//
//     dil::log_warning("myapp", "profile %s has no curve", name.c_str());
//
// One hook sees every line first (dil/test installs it, for EXPECT_LOG and
// FailOnWarning). It returns true when it has dealt with the line, and then
// nothing is written; with no hook installed a line costs what the print
// always did plus one pointer load. A release app installs none.
//
// Safe from any thread. The hook is called on the thread that logs.

namespace dil {

enum class LogLevel
{
    Debug,
    Info,
    Warning,
    Error,
};

#if defined(__GNUC__) || defined(__clang__)
#define DIL_LOG_PRINTF(fmt_at, args_at) __attribute__((format(printf, fmt_at, args_at)))
#else
#define DIL_LOG_PRINTF(fmt_at, args_at)
#endif

void log(LogLevel level, const char* tag, const char* fmt, ...) DIL_LOG_PRINTF(3, 4);
void log_debug(const char* tag, const char* fmt, ...) DIL_LOG_PRINTF(2, 3);
void log_info(const char* tag, const char* fmt, ...) DIL_LOG_PRINTF(2, 3);
void log_warning(const char* tag, const char* fmt, ...) DIL_LOG_PRINTF(2, 3);
void log_error(const char* tag, const char* fmt, ...) DIL_LOG_PRINTF(2, 3);

// A line already formatted: no printf, so a '%' in it is just a '%'.
void log_text(LogLevel level, const char* tag, const char* text);

// true: the hook dealt with the line, and it is not written.
using LogHook = bool (*)(LogLevel level, const char* tag, const char* text);

// Installs `hook` (nullptr removes it) and returns the one it replaces.
LogHook set_log_hook(LogHook hook);

} // namespace dil
