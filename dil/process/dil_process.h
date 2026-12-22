// dil::process -- start a program, talk to it over its standard streams, and
// hear when it ends.
//
// Desktop only (Windows; Linux and macOS share a POSIX backend), and opt-in:
// an app says dil_app(... PROCESS) to have it built, as it says BLUETOOTH. On
// Android it is not compiled at all. DILdbg runs lldb-dap and adb through it.
//
//     dil::process::Options o;
//     o.program = "adb";
//     o.args    = { "devices", "-l" };
//     dil::process::Process p = dil::process::Process::start(o);
//     p.on_stdout([](const std::string& chunk) { log += chunk; });
//     p.on_exit([](int code) { status = code == 0 ? "done" : "failed"; });
//
// Every callback runs on the frame thread, through dil::post(): the output in
// the order the program wrote it (per stream), and on_exit last, after all of
// both streams has been delivered. Output comes in chunks as the pipe hands
// them over -- a line may be split across two -- so a reader that wants lines
// or messages frames them itself.
//
// start() returns at once. A program that cannot be started is reported as a
// handle that is not valid(), with error() saying why; nothing is called back.
//
// write() queues bytes for the program's standard input and returns at once: a
// thread of the process's own feeds the pipe, so a program that never reads its
// input cannot stall the frame thread. close_stdin() closes the pipe once what
// is queued has gone.
//
// A Process is a handle that copies cheaply. When the last copy goes, the
// program is killed and no callback of it runs again -- a screen that keeps
// one in its state ends it by leaving. With Options::kill_with_parent (the
// default) the program also dies if this one does, crash included (Windows: a
// job object; Linux: PR_SET_PDEATHSIG; macOS: not available).
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace dil {
namespace process {

struct Options
{
    // The program: a path, or a name looked up on PATH (Windows adds ".exe").
    std::string              program;
    std::vector<std::string> args;   // not including the program itself

    // Where it starts; empty is this process's own current directory.
    std::string cwd;

    // Changes to the environment it inherits: a pair sets a variable, a pair
    // with an empty value removes it. Everything else is inherited.
    std::vector<std::pair<std::string, std::string>> env;

    // Its standard error goes down the same pipe as its output, interleaved as
    // it wrote them, and arrives through on_stdout.
    bool merge_stderr = false;

    // Dies with this process (see above). On Linux this is
    // PR_SET_PDEATHSIG, which fires when the *thread* that started it ends,
    // not the process: start a program that is to outlive a short-lived
    // thread (a worker's) from the frame thread, or set this false.
    bool kill_with_parent = true;
};

// Starts a program, waits for it, and hands back what it wrote: what a tool
// that asks a command-line program a question wants (`adb devices`). Blocks the
// calling thread -- any thread, the frame thread included: nothing here goes
// through the frame loop.
//
// After `timeout_ms` the wait ends with timed_out. kill_on_timeout then kills
// the program; false walks away and leaves it running (detach()), for a
// program that must not be killed half way -- adb starting its daemon, which
// aborts when the client it forked from is killed under it. Give such a
// program kill_with_parent = false too, or it dies with this process anyway.
struct RunResult
{
    bool        started   = false;   // false: `error` says why
    std::string error;
    std::string output;              // both streams, as the pieces arrived (merge_stderr: as written)
    int         exit_code = -1;      // -1 when it had not exited
    bool        timed_out = false;
};

RunResult run(const Options& options, int timeout_ms, bool kill_on_timeout = true);

class Process
{
public:
    Process() = default;   // not valid

    static Process start(const Options& options);

    // Started, and not yet given up by every copy.
    bool valid() const { return state_ != nullptr && pid() > 0; }

    // Why start() failed, or "" when it did not.
    const std::string& error() const;

    // The operating system's process id; 0 when not started.
    int pid() const;

    // True from start until on_exit has been called back.
    bool running() const;

    // What it exited with, once it has (-1 before; a killed program reports
    // what the platform says: 1 on Windows, 128 + the signal elsewhere).
    int exit_code() const;

    // Queued for its standard input. False once the input is closed, or after
    // the program has gone.
    bool write(const std::string& bytes);
    void close_stdin();

    // Ends it now. on_exit still follows, with whatever the platform reports.
    void kill();

    // Asks it to end: SIGTERM on Linux and macOS, so it can save and close.
    // Windows has no such request for a program without a window: false
    // there, and the caller kills it after whatever grace it gives (a protocol
    // of its own, a message on stdin, is the polite way on every system).
    bool terminate();

    // Blocks until the program has exited, `timeout_ms` at most: true when it
    // has (or was never started). Any thread. on_exit still comes, posted, as
    // ever -- this is for a caller that has to know now: a shutdown that gives
    // a child a grace period before it kills it.
    bool wait_for_exit(int timeout_ms);

    // Gives the program up: no callback runs again, and it is not killed when
    // the last handle goes -- it goes on, on its own. What it still writes is
    // read and dropped, so it never blocks on a full pipe. A program started
    // with kill_with_parent still dies with this process.
    void detach();

    // The callbacks; each replaces the last of its kind. Frame thread only.
    void on_stdout(std::function<void(const std::string& chunk)> fn);
    void on_stderr(std::function<void(const std::string& chunk)> fn);
    void on_exit(std::function<void(int exit_code)> fn);

    struct State;   // dil_process.cpp

    friend RunResult run(const Options& options, int timeout_ms, bool kill_on_timeout);

private:
    struct Owner;
    std::shared_ptr<Owner> owner_;
    State*                 state_ = nullptr;   // owner_'s, while it lives
};

// Splits a command line the way Windows' CommandLineToArgvW does, and joins
// argv back so that the program reads exactly those arguments. join_command_line
// is what start() uses on Windows; both are here for tests and for a field a
// person types a command into.
std::vector<std::string> split_command_line(const std::string& line);
std::string              join_command_line(const std::vector<std::string>& argv);

// The program a name means: a path with a separator in it as it is (if it is
// there), else the first match on PATH (Windows adds ".exe" when the name has
// no extension). "" when there is none.
std::string find_program(const std::string& name);


} // namespace process
} // namespace dil
