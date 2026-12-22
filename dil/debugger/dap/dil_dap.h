// A Debug Adapter Protocol client, for DILdbg.
//
// DAP is JSON messages with a Content-Length header, both ways over a stream:
// requests with a `seq` that their response names as `request_seq`, and events
// the adapter sends when it likes (stopped, output, breakpoint, thread,
// exited, terminated). The adapter here is lldb-dap, run as a child through
// dil::process, but the client talks to a Transport, so the tests replay a
// recorded transcript through a fake one.
//
//     dap::Client c(dap::ProcessTransport::start(lldb_dap, {}, {}));
//     c.on_event = [](const dap::Event& e) { ... };
//     c.initialize([&](const dap::Response& r) { ... });
//     c.launch(args, ...);
//
// Everything is called back on the frame thread (dil::process posts there;
// the fake transport calls back from where the test feeds it). A request the
// adapter never answers is answered by the client when the adapter goes:
// success false, message "the debug adapter exited". cancel() answers at once
// (message "cancelled") and asks the adapter to stop working on it; whatever
// the adapter says afterwards about that request is dropped.
#pragma once

#include "dil/json/dil_json.h"
#include "dil/process/dil_process.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace dap {

using Json = dil::json::Value;

//-----------------------------------------------------------------------------
// Transport
//-----------------------------------------------------------------------------

class Transport
{
public:
    virtual ~Transport() = default;
    virtual void send(const std::string& bytes) = 0;
    virtual bool alive() const = 0;

    std::function<void(const std::string& chunk)> on_bytes;    // the adapter's stdout
    std::function<void(const std::string& chunk)> on_stderr;   // its log, if any
    std::function<void(int exit_code)>            on_closed;
};

// lldb-dap (or any adapter speaking over stdio) as a child process.
class ProcessTransport : public Transport
{
public:
    static std::unique_ptr<ProcessTransport> start(const std::string& program, const std::vector<std::string>& args,
                                                   const std::vector<std::pair<std::string, std::string>>& env,
                                                   std::string* error = nullptr);
    void send(const std::string& bytes) override { proc_.write(bytes); }
    bool alive() const override { return proc_.running(); }
    void kill() { proc_.kill(); }

private:
    dil::process::Process proc_;
};

// Content-Length framing: bytes in, whole messages out. Survives any split.
class Framer
{
public:
    Framer() = default;
    Framer(const Framer&)            = delete;
    Framer& operator=(const Framer&) = delete;
    ~Framer() { *alive_ = false; }

    // A handler may destroy this Framer (the Client that owns it): feed() then
    // stops, touching nothing of it.
    void feed(const std::string& chunk);
    std::function<void(const Json& message)>       on_message;
    std::function<void(const std::string& reason)> on_error;   // a bad header or body

private:
    std::string           buf_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

std::string frame(const Json& message);

//-----------------------------------------------------------------------------
// Messages and typed results
//-----------------------------------------------------------------------------

struct Response
{
    bool        success = false;
    std::string command;
    std::string message;   // why it failed
    Json        body;
    int         request_seq = 0;
};

struct Event
{
    std::string event;
    Json        body;
};

struct Source
{
    std::string name;
    std::string path;
    int         reference = 0;
    static Source from(const Json& j);
};

struct Breakpoint
{
    int         id       = 0;
    bool        verified = false;
    int         line     = 0;
    int         column   = 0;
    Source      source;
    std::string message;
    static Breakpoint from(const Json& j);
};

struct StackFrame
{
    int         id = 0;
    std::string name;
    Source      source;
    int         line   = 0;
    int         column = 0;
    std::string module_id;
    std::string presentation_hint;   // "normal", "label", "subtle"
    static StackFrame from(const Json& j);
};

struct Scope
{
    std::string name;
    int         variables_reference = 0;
    bool        expensive           = false;
    std::string presentation_hint;   // "locals", "registers", ...
    static Scope from(const Json& j);
};

struct Variable
{
    std::string name;
    std::string value;
    std::string type;
    std::string evaluate_name;
    int         variables_reference = 0;   // > 0: it has children
    int         named_variables     = 0;
    int         indexed_variables   = 0;
    static Variable from(const Json& j);
};

struct Thread
{
    int         id = 0;
    std::string name;
    static Thread from(const Json& j);
};

// What a source breakpoint asks for (setBreakpoints).
struct SourceBreakpoint
{
    int         line = 0;
    std::string condition;
    std::string hit_condition;
    std::string log_message;
};

//-----------------------------------------------------------------------------
// The client
//-----------------------------------------------------------------------------

class Client
{
public:
    explicit Client(std::unique_ptr<Transport> transport);
    ~Client();
    Client(const Client&)            = delete;
    Client& operator=(const Client&) = delete;

    using Done = std::function<void(const Response&)>;

    // Any request: the seq it was sent with (0 when the adapter is gone; done
    // has then already been called).
    int  request(const std::string& command, Json arguments, Done done);
    void cancel(int seq);

    bool alive() const { return transport_ && transport_->alive() && !dead_; }
    int  pending() const { return (int)pending_.size(); }
    const Json& capabilities() const { return capabilities_; }

    std::function<void(const Event&)>            on_event;
    std::function<void(const std::string& why)>  on_dead;    // the adapter went; pending requests failed first
    std::function<void(const std::string& text)> on_log;     // the adapter's stderr, framing errors
    // Every message both ways, for a transcript (out: true is ours).
    std::function<void(const Json& message, bool out)> on_trace;

    //-- the calls DILdbg makes (D5) --------------------------------------------------

    void initialize(Done done);   // keeps capabilities()
    void launch(Json arguments, Done done) { request("launch", std::move(arguments), std::move(done)); }
    void attach(Json arguments, Done done) { request("attach", std::move(arguments), std::move(done)); }
    void set_breakpoints(const std::string& path, const std::vector<SourceBreakpoint>& bps,
                         std::function<void(bool ok, std::vector<Breakpoint>)> done);
    void set_function_breakpoints(const std::vector<std::string>& names,
                                  std::function<void(bool ok, std::vector<Breakpoint>)> done);
    void configuration_done(Done done) { request("configurationDone", Json(), std::move(done)); }
    void threads(std::function<void(bool ok, std::vector<Thread>)> done);
    void stack_trace(int thread_id, int start, int levels,
                     std::function<void(bool ok, std::vector<StackFrame>, int total)> done);
    void scopes(int frame_id, std::function<void(bool ok, std::vector<Scope>)> done);
    void variables(int reference, std::function<void(bool ok, std::vector<Variable>)> done);
    // context: "watch", "repl", "hover"; frame_id 0 for none.
    void evaluate(const std::string& expression, int frame_id, const std::string& context,
                  std::function<void(bool ok, std::string result, std::string type, int reference)> done);
    void continue_(int thread_id, Done done = nullptr);
    void next(int thread_id, Done done = nullptr);
    void step_in(int thread_id, Done done = nullptr);
    void step_out(int thread_id, Done done = nullptr);
    void pause(int thread_id, Done done = nullptr);
    void disconnect(bool terminate_debuggee, Done done = nullptr);

private:
    void received(const Json& m);
    void died(const std::string& why);
    void reverse_request(const Json& m);

    std::unique_ptr<Transport> transport_;
    Framer                     framer_;
    int                        seq_ = 0;
    std::map<int, Done>        pending_;
    Json                       capabilities_;
    bool                       dead_ = false;
    std::shared_ptr<bool>      alive_token_ = std::make_shared<bool>(true);
};

} // namespace dap
