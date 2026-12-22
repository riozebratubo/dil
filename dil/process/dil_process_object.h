// `Process { }` -- the declarative face of dil::process.
//
// dil/controls/common/process.dil declares it as a `native object` over this
// class, so a .dil writes
//
//     Process {
//         id: adb
//         program: "adb"
//         onStandardOutputReceived: { listing += data }
//         onFinished: { status = exitCode == 0 ? "ok" : "adb failed" }
//     }
//     Button { onClicked: adb.startWith("adb", ["devices", "-l"]) }
//
// `arguments` is read-only in DIL (a native object's list is the class's to
// set): setArguments() or startWith() give them.
//
// A process: program, arguments, workingDirectory, start(),
// write(), closeWriteChannel(), kill(), and the started / finished /
// errorOccurred signals. The output arrives as text in the signal (as
// would make you read it), in chunks as the pipe gives them. Every signal is
// raised on the frame thread. The program is killed with the component that
// holds it, and when start() is called again while one is running.
//
// Opt-in: dil_app(... PROCESS). Desktop only.
#pragma once

#include "dil/process/dil_process.h"

#include <functional>
#include <string>
#include <vector>

namespace dil {

// A signal in the shape dilc's native objects expect.
template <typename... A>
struct ProcessSignal
{
    std::vector<std::function<void(A...)>> slots;

    int connect(std::function<void(A...)> f)
    {
        slots.push_back(std::move(f));
        return (int)slots.size();
    }
    void operator()(A... a) const
    {
        for (const auto& f : slots)
            f(a...);
    }
};

class ProcessClient
{
public:
    ProcessClient()                                = default;
    ProcessClient(const ProcessClient&)            = delete;
    ProcessClient& operator=(const ProcessClient&) = delete;

    //-- what the .dil writes -------------------------------------------------------

    std::string getProgram() const { return opt_.program; }
    void        setProgram(const std::string& p) { opt_.program = p; }

    std::vector<std::string> getArguments() const { return opt_.args; }
    void                     setArguments(const std::vector<std::string>& a) { opt_.args = a; }

    std::string getWorkingDirectory() const { return opt_.cwd; }
    void        setWorkingDirectory(const std::string& d) { opt_.cwd = d; }

    // Standard error down the standard output's pipe (merged channels).
    bool getMergeStandardError() const { return opt_.merge_stderr; }
    void setMergeStandardError(bool on) { opt_.merge_stderr = on; }

    //-- what it reports -----------------------------------------------------------

    bool        getRunning() const { return proc_.running(); }
    int         getProcessId() const { return proc_.running() ? proc_.pid() : 0; }
    int         getExitCode() const { return exit_code_; }
    std::string getErrorString() const { return error_; }

    //-- what a handler calls -------------------------------------------------------

    // Starts `program` with `arguments`. False (and errorOccurred) when it cannot.
    bool start();
    // ...the same, given both here.
    bool startWith(const std::string& program, const std::vector<std::string>& arguments);
    // `environment`: "NAME" set to value for the next start ("" removes it).
    void setEnv(const std::string& name, const std::string& value);

    bool write(const std::string& text) { return proc_.write(text); }
    void closeWriteChannel() { proc_.close_stdin(); }
    void kill() { proc_.kill(); }

    //-- signals -------------------------------------------------------------------

    ProcessSignal<>            started;
    ProcessSignal<std::string> standardOutputReceived;   // a chunk
    ProcessSignal<std::string> standardErrorReceived;
    ProcessSignal<int>         finished;                 // the exit code
    ProcessSignal<std::string> errorOccurred;            // could not start

private:
    process::Options opt_;
    process::Process proc_;
    int              exit_code_ = -1;
    std::string      error_;
};

} // namespace dil
