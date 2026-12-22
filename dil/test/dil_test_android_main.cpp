// The android_main() of a test APK: what
// dil_android_test_apk() links instead of an app's dil/app/dil_app.cpp. Unlike
// a real app there is no window to show and nothing to wait on: it attaches
// DIL's Android platform hooks (the same dil::android::attach() an app calls,
// so a test that touches JNI -- bt, the Android net backend, the IME bridge,
// FileProvider -- sees a real activity and env), redirects stdout/stderr to
// logcat (dil::test::run()'s own PASS/FAIL/Totals lines go through plain
// stdio, not dil::log, so nothing reaches logcat without this), runs
// dil::test::run(), logs one "DIL_TEST_EXIT <n>" line the driving script
// waits for, and exits the process with the failure count -- there is nothing
// else for this process to do afterwards, and returning to native_app_glue's
// own event loop would just leave it sitting there.
//
// Arguments come from a plain text file, one per line, at
// "<internalDataPath>/dil_test_args.txt" -- written by
// tests/dil-test-device.ps1 before `am start` -- rather than an Intent extra:
// android_native_app_glue hands android_main() no argc/argv of its own, and a
// file is one line of code to read instead of a JNI round trip through
// getIntent(). Absent, the suite runs with no arguments (everything).
//
// dil::android::attach()/detach() are dil_support's (linked in only when
// dil_android_test_apk() was given a DIL screen); DIL_TEST_HAS_RUNTIME says
// so. A suite built with no DIL screen at all -- and so needing no runtime --
// gets neither call, which means dil::android::activity() is unavailable to
// it even if it otherwise touches JNI (bt, the Android net backend, ...): a
// real, disclosed gap, not a hidden one -- see dil_test.cmake's own comment.

#include <android/log.h>
#include <android/native_activity.h>
#include <android_native_app_glue.h>

#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

#include "dil/support/dil_android.h"
#include "dil/test/dil_test.h"

namespace {

constexpr const char* kLogTag = "DilTest";

// Reads one line at a time off the pipe's read end and writes each as its own
// logcat entry -- fgets()/getline(), not one log call per raw read(), so a
// test's one-line-per-test output actually shows up as one line per test.
void pump_to_logcat(int read_fd)
{
    FILE* f = fdopen(read_fd, "r");
    if (!f)
    {
        close(read_fd);
        return;
    }
    char*  line = nullptr;
    size_t cap = 0;
    ssize_t n;
    while ((n = getline(&line, &cap, f)) > 0)
    {
        if (n > 0 && line[n - 1] == '\n')
            line[n - 1] = '\0';
        __android_log_write(ANDROID_LOG_INFO, kLogTag, line);
    }
    free(line);
    fclose(f);
}

// dup2() stdout/stderr onto a pipe each, and drain both from detached threads
// for the life of the process. The standard trick for a native Android
// program with no Java-side log bridge of its own.
void redirect_stdio_to_logcat()
{
    int out_pipe[2];
    int err_pipe[2];
    if (pipe(out_pipe) != 0 || pipe(err_pipe) != 0)
        return;
    dup2(out_pipe[1], STDOUT_FILENO);
    dup2(err_pipe[1], STDERR_FILENO);
    close(out_pipe[1]);
    close(err_pipe[1]);
    std::thread(pump_to_logcat, out_pipe[0]).detach();
    std::thread(pump_to_logcat, err_pipe[0]).detach();
}

std::vector<std::string> read_args_file(const std::string& path)
{
    std::vector<std::string> args;
    std::ifstream            f(path);
    std::string              line;
    while (std::getline(f, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (!line.empty())
            args.push_back(line);
    }
    return args;
}

} // namespace

extern "C" void android_main(android_app* app)
{
#ifdef DIL_TEST_HAS_RUNTIME
    dil::android::attach(app->activity);
#endif
    redirect_stdio_to_logcat();

    std::vector<std::string> file_args;
    if (app->activity->internalDataPath)
        file_args = read_args_file(std::string(app->activity->internalDataPath) + "/dil_test_args.txt");

    std::vector<std::string> owned;
    owned.push_back("dil_test");
    for (std::string& a : file_args)
        owned.push_back(std::move(a));

    std::vector<char*> argv;
    argv.reserve(owned.size());
    for (std::string& a : owned)
        argv.push_back(const_cast<char*>(a.c_str()));

    const int failed = dil::test::run((int)argv.size(), argv.data());

    fflush(stdout);
    fflush(stderr);
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "DIL_TEST_EXIT %d", failed);
    // Lets the logcat pump threads drain the pipes before the process below
    // stops reading from them.
    usleep(300 * 1000);

#ifdef DIL_TEST_HAS_RUNTIME
    dil::android::detach();
#endif
    ANativeActivity_finish(app->activity);
    _exit(failed);
}
