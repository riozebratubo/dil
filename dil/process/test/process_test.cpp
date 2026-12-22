// dil::process. Every callback comes through dil::post(), so
// each test pumps the frame loop's posted queue (wait_until) as an app's frame
// loop would.
#include "dil/process/dil_process.h"
#include "dil/process/dil_process_object.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_loop.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>   // GetTempPathA, for the batch-file test
#endif

namespace pr = dil::process;
using dil::test::wait_until;

namespace {

std::string joined(const std::vector<std::string>& v)
{
    std::string s;
    for (const std::string& a : v)
        s += "<" + a + ">";
    return s;
}

pr::Options child(std::vector<std::string> args)
{
    pr::Options o;
    o.program = DIL_PROCESS_CHILD;
    o.args    = std::move(args);
    return o;
}

struct Run
{
    pr::Process p;
    std::string out, err;
    int         code = -999;
    bool        done = false;

    explicit Run(const pr::Options& o)
        : p(pr::Process::start(o))
    {
        p.on_stdout([this](const std::string& s) { out += s; });
        p.on_stderr([this](const std::string& s) { err += s; });
        p.on_exit([this](int c) {
            code = c;
            done = true;
        });
    }
    bool finish(int ms = 10000) { return wait_until([this] { return done; }, ms); }
};

} // namespace

DIL_TEST(Process, echo_round_trip)
{
    Run r(child({ "echo" }));
    DIL_VERIFY2(r.p.valid(), r.p.error().c_str());
    DIL_VERIFY(r.p.running());
    DIL_VERIFY(r.p.pid() > 0);
    DIL_VERIFY(r.p.write("hello "));
    DIL_VERIFY(r.p.write("world\n"));
    DIL_VERIFY(wait_until([&] { return r.out == "hello world\n"; }));
    r.p.close_stdin();
    DIL_VERIFY(r.finish());
    DIL_COMPARE(r.code, 0);
    DIL_VERIFY(!r.p.running());
    DIL_COMPARE(r.p.exit_code(), 0);
    DIL_VERIFY(!r.p.write("late"));   // input closed
}

DIL_TEST(Process, large_output_arrives_whole_and_before_exit)
{
    Run r(child({ "lines", "200000" }));
    DIL_VERIFY(r.p.valid());
    bool whole_at_exit = false;
    r.p.on_exit([&](int c) {
        r.code = c;
        r.done = true;
        whole_at_exit = r.out.size() > 0 && r.out.rfind("line 199999\n") == r.out.size() - 12;
    });
    DIL_VERIFY(r.finish(30000));
    DIL_COMPARE(r.code, 0);
    DIL_VERIFY2(whole_at_exit, "on_exit ran before the last of the output");
    size_t lines = 0;
    for (char c : r.out)
        lines += c == '\n';
    DIL_COMPARE(lines, (size_t)200000);
    DIL_VERIFY(r.out.compare(0, 7, "line 0\n") == 0);
}

DIL_TEST(Process, exit_codes)
{
    for (int want : { 0, 1, 7, 42 })
    {
        Run r(child({ "exit", std::to_string(want) }));
        DIL_VERIFY(r.finish());
        DIL_COMPARE(r.code, want);
    }
}

DIL_TEST(Process, stdout_and_stderr_apart_and_merged)
{
    {
        Run r(child({ "both" }));
        DIL_VERIFY(r.finish());
        DIL_COMPARE(r.out, std::string("out\nout\nout\n"));
        DIL_COMPARE(r.err, std::string("err\nerr\nerr\n"));
    }
    {
        pr::Options o = child({ "both" });
        o.merge_stderr = true;
        Run r(o);
        DIL_VERIFY(r.finish());
        DIL_COMPARE(r.err, std::string());
        DIL_COMPARE(r.out, std::string("out\nerr\nout\nerr\nout\nerr\n"));
    }
}

DIL_TEST(Process, kill_ends_it_and_still_reports)
{
    Run r(child({ "sleep", "60000" }));
    DIL_VERIFY(r.p.valid());
    DIL_VERIFY(!wait_until([&] { return r.done; }, 200));
    r.p.kill();
    DIL_VERIFY(r.finish());
    DIL_VERIFY(r.code != 3);   // it did not get to the end of its sleep
    DIL_VERIFY(!r.p.running());
}

// Its own child keeps the output pipes open for 8 s after it exits: on_exit
// still comes at once (after what the program itself wrote), 
// finished() does -- it used to wait for the pipes' end, that is the 8 s.
DIL_TEST(Process, exit_is_reported_while_a_grandchild_holds_the_pipes)
{
    const auto t0 = std::chrono::steady_clock::now();
    Run r(child({ "orphan", "8000" }));
    DIL_VERIFY2(r.p.valid(), r.p.error().c_str());
    DIL_VERIFY(r.finish(6000));
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    DIL_COMPARE(r.code, 0);
    DIL_COMPARE(r.out, std::string("parent done\n"));
    DIL_VERIFY2(ms < 4000, "on_exit waited for the grandchild");
}

// The grandchild writes all the while: the pipe is never empty for long, and
// the readers used to wait for it to be (review 2026-11-20b).
DIL_TEST(Process, exit_is_reported_while_a_grandchild_keeps_writing)
{
    const auto t0 = std::chrono::steady_clock::now();
    Run r(child({ "orphan-chatter", "8000" }));
    DIL_VERIFY2(r.p.valid(), r.p.error().c_str());
    DIL_VERIFY(r.finish(6000));
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    DIL_COMPARE(r.code, 0);
    DIL_VERIFY(r.out.find("parent done\n") != std::string::npos);
    DIL_VERIFY2(ms < 4000, "on_exit waited for the grandchild's writing to end");
}

// Once it has exited nothing reads its input: write() says so, and the
// writer thread is gone rather than parked until the handle goes.
DIL_TEST(Process, write_is_refused_once_it_has_exited)
{
    Run r(child({ "exit", "0" }));
    DIL_VERIFY(r.p.valid());
    DIL_VERIFY(r.finish());
    DIL_VERIFY(!r.p.write("too late"));
}

DIL_TEST(Process, a_child_that_never_reads_stdin_does_not_block_writes)
{
    Run r(child({ "sleep", "1500" }));
    DIL_VERIFY(r.p.valid());
    // Far more than any pipe buffers: every write() must still return at once.
    const std::string mb(1 << 20, 'x');
    for (int i = 0; i < 16; ++i)
        DIL_VERIFY(r.p.write(mb));
    DIL_VERIFY(r.finish());
    DIL_COMPARE(r.code, 3);
}

DIL_TEST(Process, dropping_the_last_handle_kills_and_silences)
{
    bool heard = false;
    {
        pr::Process p = pr::Process::start(child({ "sleep", "60000" }));
        DIL_VERIFY(p.valid());
        p.on_exit([&](int) { heard = true; });
        pr::Process copy = p;   // a copy keeps it
        (void)copy;
    }
    // The handles are gone: the program is killed and nothing calls back.
    DIL_VERIFY(!wait_until([&] { return heard; }, 1500));
}

// run(): what it wrote and how it exited, on this thread, no frame loop.
DIL_TEST(Process, run_waits_and_collects)
{
    pr::RunResult r = pr::run(child({ "lines", "3" }), 10000);
    DIL_VERIFY2(r.started, r.error.c_str());
    DIL_VERIFY(!r.timed_out);
    DIL_COMPARE(r.exit_code, 0);
    DIL_COMPARE(r.output, std::string("line 0\nline 1\nline 2\n"));
    pr::Options both = child({ "both" });
    both.merge_stderr = true;
    r = pr::run(both, 10000);
    DIL_COMPARE(r.output.size(), std::string("out\nerr\n").size() * 3);
    DIL_COMPARE(pr::run(child({ "exit", "7" }), 10000).exit_code, 7);
    r = pr::run(child({}), 1000);   // no mode: exits 100
    DIL_COMPARE(r.exit_code, 100);
    pr::Options none;
    none.program = "dil-no-such-program-anywhere";
    r = pr::run(none, 1000);
    DIL_VERIFY(!r.started);
    DIL_VERIFY(!r.error.empty());
}

DIL_TEST(Process, run_kills_on_timeout)
{
    const auto    t0 = std::chrono::steady_clock::now();
    pr::RunResult r  = pr::run(child({ "sleep", "60000" }), 300, true);
    const auto    ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    DIL_VERIFY(r.started);
    DIL_VERIFY(r.timed_out);
    DIL_VERIFY(r.exit_code != -1);   // killed, and heard
    DIL_VERIFY(r.exit_code != 3);    // before the end of its sleep
    DIL_VERIFY2(ms < 3000, "the kill was not waited for promptly");
}

// The adb case: a program that must not be killed half way is walked away from,
// and goes on to finish what it was doing.
DIL_TEST(Process, run_walks_away_on_timeout_when_asked)
{
    const std::string file = "dil-process-walkaway.txt";
    std::remove(file.c_str());
    // Room for the child to start and say "started" before the timeout: 300 ms
    // was not under a loaded machine (the whole suite side by side), and the
    // output was still empty when run() walked away -- a slow start, not a fault.
    pr::Options o      = child({ "late-file", "4000", file });
    o.kill_with_parent = false;
    pr::RunResult r    = pr::run(o, 2000, false);
    DIL_VERIFY(r.timed_out);
    DIL_COMPARE(r.exit_code, -1);
    DIL_COMPARE(r.output, std::string("started\n"));
    DIL_VERIFY2(wait_until([&] {
                    FILE* f = std::fopen(file.c_str(), "rb");
                    if (f)
                        std::fclose(f);
                    return f != nullptr;
                }, 12000),
                "the program walked away from did not go on");
    std::remove(file.c_str());
}

DIL_TEST(Process, detach_lets_it_live_and_silences_it)
{
    const std::string file = "dil-process-detach.txt";
    std::remove(file.c_str());
    bool heard = false;
    {
        pr::Options o      = child({ "late-file", "800", file });
        o.kill_with_parent = false;
        pr::Process p      = pr::Process::start(o);
        DIL_VERIFY(p.valid());
        p.on_stdout([&](const std::string&) { heard = true; });
        p.on_exit([&](int) { heard = true; });
        p.detach();
    }
    DIL_VERIFY2(wait_until([&] {
                    FILE* f = std::fopen(file.c_str(), "rb");
                    if (f)
                        std::fclose(f);
                    return f != nullptr;
                }, 8000),
                "dropping a detached handle killed it");
    DIL_VERIFY(!wait_until([&] { return heard; }, 300));
    std::remove(file.c_str());
}

// wait_for_exit(): on this thread, with no frame loop to deliver on_exit.
DIL_TEST(Process, wait_for_exit_blocks_until_it_ends)
{
    pr::Process p = pr::Process::start(child({ "sleep", "300" }));
    DIL_VERIFY(p.valid());
    DIL_VERIFY(!p.wait_for_exit(50));     // still sleeping
    DIL_VERIFY(p.wait_for_exit(10000));   // and then not
    pr::Process q = pr::Process::start(child({ "sleep", "60000" }));
    DIL_VERIFY(!q.wait_for_exit(100));
    q.kill();
    DIL_VERIFY(q.wait_for_exit(5000));
    DIL_VERIFY(pr::Process().wait_for_exit(0));   // never started
}

DIL_TEST(Process, find_program)
{
    DIL_COMPARE(pr::find_program(DIL_PROCESS_CHILD), std::string(DIL_PROCESS_CHILD));
    DIL_VERIFY(pr::find_program("dil-no-such-program-anywhere").empty());
    DIL_VERIFY(pr::find_program("").empty());
#if defined(_WIN32)
    DIL_VERIFY(!pr::find_program("cmd").empty());   // ".exe" added, found on PATH
#else
    DIL_VERIFY(!pr::find_program("sh").empty());
#endif
}

#if defined(_WIN32)
// A bare name is not looked for in the current directory, where
// CreateProcessW would look second (review 2026-11-20b).
DIL_TEST(Process, a_bare_name_is_not_found_in_the_current_directory)
{
    char tmp[MAX_PATH];
    DIL_VERIFY(GetTempPathA(MAX_PATH, tmp) > 0);
    const std::string dir = std::string(tmp) + "dil-process-cwd-probe";
    CreateDirectoryA(dir.c_str(), nullptr);
    const std::string exe = dir + "\\dil-cwd-only-probe.exe";
    DIL_VERIFY(CopyFileA(DIL_PROCESS_CHILD, exe.c_str(), FALSE) != 0);
    char was[MAX_PATH];
    GetCurrentDirectoryA(MAX_PATH, was);
    SetCurrentDirectoryA(dir.c_str());
    const std::string found = pr::find_program("dil-cwd-only-probe");
    pr::Options       o;
    o.program = "dil-cwd-only-probe";
    o.args    = { "exit", "0" };
    pr::Process p = pr::Process::start(o);
    SetCurrentDirectoryA(was);
    const bool started = p.valid();
    p.kill();
    p = pr::Process();
    DeleteFileA(exe.c_str());
    RemoveDirectoryA(dir.c_str());
    DIL_VERIFY2(found.empty(), found.c_str());
    DIL_VERIFY(!started);
    // A path still runs what it names.
    DIL_VERIFY(!pr::find_program("cmd").empty());
}
#endif

#if !defined(_WIN32)
DIL_TEST(Process, terminate_asks_it_to_end)
{
    Run r(child({ "sleep", "60000" }));
    DIL_VERIFY(r.p.valid());
    DIL_VERIFY(r.p.terminate());
    DIL_VERIFY(r.finish());
    DIL_COMPARE(r.code, 128 + 15);   // SIGTERM
}
#endif

DIL_TEST(Process, environment_and_working_directory)
{
    {
        pr::Options o = child({ "env", "DIL_PROCESS_TEST_VAR" });
        o.env.emplace_back("DIL_PROCESS_TEST_VAR", "forty two");
        Run r(o);
        DIL_VERIFY(r.finish());
        DIL_COMPARE(r.out, std::string("forty two"));
    }
    {
        pr::Options o = child({ "env", "PATH" });
        o.env.emplace_back("PATH", "");   // removed
        Run r(o);
        DIL_VERIFY(r.finish());
        DIL_COMPARE(r.out, std::string("<unset>"));
    }
    {
        pr::Options o = child({ "cwd" });
#if defined(_WIN32)
        o.cwd = "C:\\Windows";
        Run r(o);
        DIL_VERIFY(r.finish());
        DIL_COMPARE(r.out, std::string("C:\\Windows"));
#else
        o.cwd = "/";
        Run r(o);
        DIL_VERIFY(r.finish());
        DIL_COMPARE(r.out, std::string("/"));
#endif
    }
}

DIL_TEST(Process, arguments_arrive_as_given)
{
    const std::vector<std::string> args = { "plain", "two words", "", "quo\"te", "back\\slash\\",
                                            "tab\there", "ends in quote\"" };
    std::vector<std::string> a{ "args" };
    a.insert(a.end(), args.begin(), args.end());
    Run r(child(a));
    DIL_VERIFY(r.finish());
    std::string want;
    for (const std::string& s : args)
        want += "[" + s + "]\n";
    DIL_COMPARE(r.out, want);   // the child writes in binary mode: \n, not \r\n
}

DIL_TEST(Process, a_program_that_will_not_start)
{
    pr::Process p = pr::Process::start([] {
        pr::Options o;
        o.program = "dil-no-such-program-anywhere";
        return o;
    }());
    DIL_VERIFY(!p.valid());
    DIL_VERIFY(!p.error().empty());
    DIL_VERIFY(!p.running());
    DIL_VERIFY(!p.write("x"));
}

#if defined(_WIN32)
// Review 2026-11-04g: a .bat or .cmd is run by cmd.exe, which reads `"`, `%`
// and line breaks by rules no quoting here undoes -- `x" & echo INJECTED & "`
// ran the echo. Such an argument is refused; a plain one still goes through.
DIL_TEST(Process, a_batch_file_refuses_what_cmd_would_run)
{
    char dir[MAX_PATH] = {};
    ::GetTempPathA(MAX_PATH, dir);
    const std::string bat = std::string(dir) + "dil_process_test_echo.cmd";
    {
        FILE* f = fopen(bat.c_str(), "wb");
        DIL_VERIFY(f != nullptr);
        fputs("@echo [%1]\r\n", f);   // %1 keeps the quotes the launcher put round it
        fclose(f);
    }
    for (const char* bad : { "x\" & echo INJECTED & \"", "%PATH%", "two\nlines" })
    {
        pr::Options o;
        o.program = bat;
        o.args    = { bad };
        pr::Process p = pr::Process::start(o);
        DIL_VERIFY2(!p.valid(), std::string("refused: ") + bad);
        DIL_VERIFY(p.error().find("batch file") != std::string::npos);
    }
    {
        pr::Options o;
        o.program = bat;
        o.args    = { "plain & simple" };   // inside quotes, & is text to cmd.exe
        Run r(o);
        DIL_VERIFY(r.finish());
        DIL_VERIFY2(r.out.find("[\"plain & simple\"]") != std::string::npos, r.out);
        DIL_VERIFY(r.out.find("INJECTED") == std::string::npos);
    }
    remove(bat.c_str());
}

// An argument with no space or quote was left bare, and a bare `&`, `|`, `<`,
// `>` or `^` is cmd.exe's own: `x&echo INJECTED` ran the echo. A batch file's
// arguments are all quoted, where those are text.
DIL_TEST(Process, a_batch_file_gets_its_arguments_quoted)
{
    char dir[MAX_PATH] = {};
    ::GetTempPathA(MAX_PATH, dir);
    const std::string bat = std::string(dir) + "dil_process_test_quote.cmd";
    {
        FILE* f = fopen(bat.c_str(), "wb");
        DIL_VERIFY(f != nullptr);
        fputs("@echo [%1]\r\n", f);
        fclose(f);
    }
    for (const char* arg : { "x&echo INJECTED", "x|echo INJECTED", "x>nul", "x^&y", "plain" })
    {
        pr::Options o;
        o.program = bat;
        o.args    = { arg };
        Run r(o);
        DIL_VERIFY(r.finish());
        DIL_VERIFY2(r.out.find(std::string("[\"") + arg + "\"]") != std::string::npos, std::string(arg) + " -> " + r.out);
    }
    remove(bat.c_str());
}
#endif

DIL_TEST(Process, command_line_quoting_round_trips)
{
    const std::vector<std::vector<std::string>> cases = {
        { "a", "b c", "" },
        { "q\"uote", "\\\\server\\share\\", "x\\\"y" },
        { "C:\\Program Files\\x.exe", "--flag=a b" },
    };
    for (const auto& c : cases)
    {
        const std::string line = pr::join_command_line(c);
        DIL_COMPARE(joined(pr::split_command_line(line)), joined(c));
    }
    DIL_COMPARE(joined(pr::split_command_line("  a   \"b c\"  d\"e f\"g ")), std::string("<a><b c><de fg>"));
}

DIL_TEST(Process, the_element_runs_a_program)
{
    dil::ProcessClient pc;
    std::string out;
    int  finished = -999;
    bool started  = false;
    pc.started.connect([&] { started = true; });
    pc.standardOutputReceived.connect([&](std::string s) { out += s; });
    pc.finished.connect([&](int c) { finished = c; });
    pc.setProgram(DIL_PROCESS_CHILD);
    pc.setArguments({ "lines", "3" });
    DIL_VERIFY(pc.start());
    DIL_VERIFY(started);
    DIL_VERIFY(pc.getRunning());
    DIL_VERIFY(wait_until([&] { return finished != -999; }));
    DIL_COMPARE(finished, 0);
    DIL_COMPARE(pc.getExitCode(), 0);
    DIL_COMPARE(out, std::string("line 0\nline 1\nline 2\n"));

    std::string why;
    pc.errorOccurred.connect([&](std::string m) { why = m; });
    DIL_VERIFY(!pc.startWith("dil-no-such-program-anywhere", {}));
    DIL_VERIFY(!why.empty());
    DIL_COMPARE(pc.getErrorString(), why);
}
