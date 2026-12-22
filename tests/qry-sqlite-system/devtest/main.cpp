// A device app: runs the variant's suite (see CMakeLists.txt)
// on a thread of its own as soon as it starts, with its databases in the app's
// files dir, and writes what dil::test prints to logcat (tag DilTest),
// ending with "DIL_TEST_EXIT <failures>" -- what devtest-run.ps1 waits for.
// The screen only says so.
#include "dil/app/dil_app.h"
#include "dil/platform/dil_platform.h"
#include "dil/test/dil_test.h"

#include "devtest.dil.h"

#include <android/log.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <thread>

namespace {

const char* const kTag = "DilTest";

// One logcat line per line printed, as dil_test_android_main.cpp does it.
void pump(int fd)
{
    FILE* f = fdopen(fd, "r");
    if (!f)
        return;
    char*   line = nullptr;
    size_t  cap = 0;
    ssize_t n;
    while ((n = getline(&line, &cap, f)) > 0)
    {
        if (line[n - 1] == '\n')
            line[n - 1] = '\0';
        __android_log_write(ANDROID_LOG_INFO, kTag, line);
    }
    free(line);
    fclose(f);
}

void stdio_to_logcat()
{
    int out[2];
    if (pipe(out) != 0)
        return;
    dup2(out[1], STDOUT_FILENO);
    dup2(out[1], STDERR_FILENO);
    close(out[1]);
    std::thread(pump, out[0]).detach();
}

} // namespace

int dil_main(dil::Application& app)
{
    setenv("SQLSYS_DIR", dil::platform::files_dir().c_str(), 1);
    stdio_to_logcat();
    std::thread([] {
        char  name[] = "sqlsys-devtest";
        char* argv[] = { name };
        const int failed = dil::test::run(1, argv);
        fflush(stdout);
        fflush(stderr);
        usleep(200 * 1000);
        __android_log_print(ANDROID_LOG_INFO, kTag, "DIL_TEST_EXIT %d", failed);
    }).detach();
    return app.run<ui::Devtest>();
}
