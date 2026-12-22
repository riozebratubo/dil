// dil::work's built-in "dil.download" task, run in-process through
// dil::work::run() against net_fake_backend.h's /resume/... server: what a
// download keeps of an attempt that did not finish, and what it resumes from.
// Review 2026-11-01c.
//
//   .\tests\net-core\download-task-dtest.ps1
//
// No DIL, no dilc, no window: the host hooks dil::work and dil::net reach for
// are stubbed below, and dil::after (only the download hook's poll uses it) is
// a stub that never fires.

#include "dil/work/dil_work.h"

#include "dil/net/dil_net.h"
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_screen.h"

#include "dil/test/dil_test.h"

#include "net_fake_backend.h"

#include <stdio.h>

#include <string>

namespace dil {

static void (*g_hook[8])() = {};
static int g_hooks         = 0;

void wake_host() {}
void add_frame_task_hook(void (*run)())
{
    if (g_hooks < 8)
        g_hook[g_hooks++] = run;
}
void run_frame_tasks()
{
    for (int i = 0; i < g_hooks; ++i)
        g_hook[i]();
}
bool host_wakes() { return true; }
bool host_pumping() { return false; }
void set_wake_hook(void (*)()) {}

bool        TimerHandle::active() const { return false; }
void        TimerHandle::cancel() {}
TimerHandle after(int, std::function<void()>) { return TimerHandle(); }
TimerHandle every(int, std::function<void()>) { return TimerHandle(); }

namespace app {
State state() { return State::Active; }
}

namespace platform {
// build\download-task-dtest, beside the exe: where the task keeps its state
// files and where the downloads land.
std::string files_dir()
{
    std::string here = __FILE__;
    for (size_t cut; (cut = here.find_last_of("/\\")) != std::string::npos;)
    {
        here = here.substr(0, cut);
        if (FILE* f = fopen((here + "/tests/net-core/download_task_dtest.cpp").c_str(), "rb"))
        {
            fclose(f);
            return here + "/build/download-task-dtest";
        }
    }
    return "build/download-task-dtest";
}
} // namespace platform

} // namespace dil

namespace {

const char* const kWhole = "0123456789ABCDEFGHIJ";

std::string read_file(const std::string& path)
{
    std::string out;
    if (FILE* f = fopen(path.c_str(), "rb"))
    {
        char   buf[256];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0)
            out.append(buf, n);
        fclose(f);
    }
    return out;
}

// Runs the task for `url` until it finishes, at most `tries` times; true when
// it ended Success. `path` is where the file goes.
bool download(const std::string& url, const std::string& path, int id, int tries, int* runs)
{
    remove(path.c_str());
    remove((path + ".part").c_str());
    remove((path + ".part.new").c_str());
    remove((path + ".part.meta").c_str());
    const std::string data = "id=" + std::to_string(id) + "\nurl=" + url + "\npath=" + path + "\n";
    for (int i = 0; i < tries; ++i)
    {
        ++*runs;
        if (dil::work::run("dil.download", data, nullptr) == dil::work::Result::Success)
            return true;
    }
    return false;
}

} // namespace

// The first answer was a 503 with a page. Kept as the .part, the page was
// resumed with a Range and became the file's first bytes, reported Done.
DIL_TEST(Download, an_error_page_is_not_the_file)
{
    fake::reset();
    const std::string path = dil::platform::files_dir() + "/fail-first.bin";
    int               runs = 0;
    EXPECT2(download("https://fake.test/resume/fail-first", path, 101, 3, &runs), "it finishes");
    COMPARE(runs, 2);
    COMPARE(read_file(path), std::string(kWhole));
    remove(path.c_str());
}

// An attempt that broke off keeps what it got, a 206's bytes included: each run
// goes on from where the last stopped (a run that dropped its 206 bytes began
// at the same offset every time, and a big file on a flaky link never ended).
DIL_TEST(Download, a_broken_resume_keeps_its_bytes)
{
    fake::reset();
    const std::string path = dil::platform::files_dir() + "/breaks.bin";
    int               runs = 0;
    EXPECT2(download("https://fake.test/resume/breaks", path, 102, 4, &runs), "it finishes");
    COMPARE(runs, 3);   // 8 bytes, then 6 more, then the last 6
    COMPARE(read_file(path), std::string(kWhole));
    {
        std::lock_guard<std::mutex> lock(fake::seen().m);
        COMPARE(fake::seen().headers.value("Range"), std::string("bytes=14-"));
    }
    remove(path.c_str());
}

// Review 2026-11-03d: a resume the server answered with the whole file (it
// changed: the If-Range no longer matched) that broke off kept nothing of the
// new answer, and the old .part's validator stayed -- so every run asked with
// the stale If-Range, got the whole file again from 0, and on a flaky link it
// never finished. What came of the 200 is the new file's beginning: kept, with
// the new ETag.
DIL_TEST(Download, a_changed_file_resumes_from_what_its_new_answer_gave)
{
    fake::reset();
    const std::string path = dil::platform::files_dir() + "/changed.bin";
    remove(path.c_str());
    remove((path + ".part.new").c_str());
    // What an earlier run of the old file left: five bytes, and its ETag.
    if (FILE* f = fopen((path + ".part").c_str(), "wb"))
    {
        fputs("zzzzz", f);
        fclose(f);
    }
    if (FILE* f = fopen((path + ".part.meta").c_str(), "wb"))
    {
        fputs("\"old\"", f);
        fclose(f);
    }
    const std::string data = "id=103\nurl=https://fake.test/resume/changed\npath=" + path + "\n";
    int               runs = 0;
    bool              done = false;
    for (; runs < 4 && !done; ++runs)
        done = dil::work::run("dil.download", data, nullptr) == dil::work::Result::Success;
    EXPECT2(done, "it finishes");
    COMPARE(runs, 2);   // the 200's 8 bytes, then the 206 of the rest
    COMPARE(read_file(path), std::string(kWhole));
    {
        std::lock_guard<std::mutex> lock(fake::seen().m);
        COMPARE(fake::seen().headers.value("Range"), std::string("bytes=8-"));
        COMPARE(fake::seen().headers.value("If-Range"), std::string("\"v2\""));
    }
    remove(path.c_str());
}

// A resume answered 416 was taken for "you have it all". It also means the
// .part is longer than the file now is (it changed, and no strong validator
// was kept to send as If-Range): the stale .part then became the file. The
// 416's Content-Range (bytes */N) says which: N the .part's size, it is done;
// anything else, it starts over.
DIL_TEST(Download, a_416_finishes_only_a_part_as_long_as_the_file)
{
    const std::string path = dil::platform::files_dir() + "/shrunk.bin";
    const std::string data = "id=104\nurl=https://fake.test/resume/shrunk\npath=" + path + "\n";
    auto leave_part = [&](const char* bytes) {
        remove(path.c_str());
        remove((path + ".part.new").c_str());
        remove((path + ".part.meta").c_str());
        if (FILE* f = fopen((path + ".part").c_str(), "wb"))
        {
            fputs(bytes, f);
            fclose(f);
        }
    };

    // All of it, from an earlier run: 416 */20, and that is the file.
    fake::reset();
    leave_part(kWhole);
    EXPECT(dil::work::run("dil.download", data, nullptr) == dil::work::Result::Success);
    COMPARE(read_file(path), std::string(kWhole));

    // More than the file has now: not the file. It starts over, and the next
    // run fetches it whole.
    fake::reset();
    leave_part("zzzzzzzzzzzzzzzzzzzzzzzzz");   // 25 bytes of an older, longer file
    int  runs = 0;
    bool done = false;
    for (; runs < 3 && !done; ++runs)
        done = dil::work::run("dil.download", data, nullptr) == dil::work::Result::Success;
    EXPECT2(done, "it finishes");
    COMPARE(read_file(path), std::string(kWhole));
    COMPARE(runs, 2);
    remove(path.c_str());
}
