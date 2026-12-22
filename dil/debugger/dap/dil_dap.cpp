// The DAP client -- see dil_dap.h.
#include "dil/debugger/dap/dil_dap.h"

#include <cctype>
#include <cstdlib>

namespace dap {

//-----------------------------------------------------------------------------
// Transport
//-----------------------------------------------------------------------------

std::unique_ptr<ProcessTransport> ProcessTransport::start(
    const std::string& program, const std::vector<std::string>& args,
    const std::vector<std::pair<std::string, std::string>>& env, std::string* error)
{
    std::unique_ptr<ProcessTransport> t(new ProcessTransport);
    dil::process::Options o;
    o.program = program;
    o.args    = args;
    o.env     = env;
    t->proc_  = dil::process::Process::start(o);
    if (!t->proc_.valid())
    {
        if (error)
            *error = t->proc_.error();
        return nullptr;
    }
    ProcessTransport* self = t.get();
    t->proc_.on_stdout([self](const std::string& s) {
        if (self->on_bytes)
            self->on_bytes(s);
    });
    t->proc_.on_stderr([self](const std::string& s) {
        if (self->on_stderr)
            self->on_stderr(s);
    });
    t->proc_.on_exit([self](int code) {
        if (self->on_closed)
            self->on_closed(code);
    });
    return t;
}

//-----------------------------------------------------------------------------
// Framing
//-----------------------------------------------------------------------------

std::string frame(const Json& message)
{
    const std::string body = message.dump();
    return "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

void Framer::feed(const std::string& chunk)
{
    buf_ += chunk;
    // Each handler is called through a copy, with this Framer's liveness
    // checked after it: a handler that destroyed the Client owning this Framer
    // (the session ended on a message) left the loop reading freed memory, and
    // the std::function it was running destroyed under it (review 2026-11-06b).
    const std::shared_ptr<bool> alive = alive_;
    const auto error = [this, &alive](const std::string& why) {
        if (std::function<void(const std::string&)> cb = on_error)
            cb(why);
        return *alive;
    };
    for (;;)
    {
        const size_t end = buf_.find("\r\n\r\n");
        if (end == std::string::npos)
            return;
        // Headers: only Content-Length matters; others are allowed and skipped.
        long   length = -1;
        size_t at     = 0;
        while (at < end)
        {
            size_t eol = buf_.find("\r\n", at);
            if (eol == std::string::npos || eol > end)
                eol = end;
            const std::string line = buf_.substr(at, eol - at);
            const size_t      colon = line.find(':');
            if (colon != std::string::npos)
            {
                std::string key = line.substr(0, colon);
                for (char& c : key)
                    c = (char)std::tolower((unsigned char)c);
                if (key == "content-length")
                    length = std::strtol(line.c_str() + colon + 1, nullptr, 10);
            }
            at = eol + 2;
        }
        if (length < 0)
        {
            const std::string head = buf_.substr(0, end);
            buf_.erase(0, end + 4);
            if (!error("a message with no Content-Length: " + head))
                return;
            continue;
        }
        if (buf_.size() < end + 4 + (size_t)length)
            return;   // the body has not all arrived
        const std::string body = buf_.substr(end + 4, (size_t)length);
        buf_.erase(0, end + 4 + (size_t)length);
        Json              m;
        dil::json::Error  err;
        if (!dil::json::parse(body, m, &err))
        {
            if (!error("a message that is not JSON (" + err.summary() + "): " + body.substr(0, 200)))
                return;
            continue;
        }
        if (std::function<void(const Json&)> cb = on_message)
        {
            cb(m);
            if (!*alive)
                return;
        }
    }
}

//-----------------------------------------------------------------------------
// Typed results
//-----------------------------------------------------------------------------

Source Source::from(const Json& j)
{
    Source s;
    s.name      = j["name"].to_string();
    s.path      = j["path"].to_string();
    s.reference = (int)j["sourceReference"].to_int();
    if (s.name.empty() && !s.path.empty())
    {
        // lldb-dap 21 sends a breakpoint's source as a path alone.
        const size_t slash = s.path.find_last_of("/\\");
        s.name = slash == std::string::npos ? s.path : s.path.substr(slash + 1);
    }
    return s;
}

Breakpoint Breakpoint::from(const Json& j)
{
    Breakpoint b;
    b.id       = (int)j["id"].to_int();
    b.verified = j["verified"].to_bool();
    b.line     = (int)j["line"].to_int();
    b.column   = (int)j["column"].to_int();
    b.source   = Source::from(j["source"]);
    b.message  = j["message"].to_string();
    return b;
}

StackFrame StackFrame::from(const Json& j)
{
    StackFrame f;
    f.id                = (int)j["id"].to_int();
    f.name              = j["name"].to_string();
    f.source            = Source::from(j["source"]);
    f.line              = (int)j["line"].to_int();
    f.column            = (int)j["column"].to_int();
    f.module_id         = j["moduleId"].is_string() ? j["moduleId"].to_string()
                                                   : std::to_string(j["moduleId"].to_int());
    f.presentation_hint = j["presentationHint"].to_string();
    return f;
}

Scope Scope::from(const Json& j)
{
    Scope s;
    s.name                = j["name"].to_string();
    s.variables_reference = (int)j["variablesReference"].to_int();
    s.expensive           = j["expensive"].to_bool();
    s.presentation_hint   = j["presentationHint"].to_string();
    return s;
}

Variable Variable::from(const Json& j)
{
    Variable v;
    v.name                = j["name"].to_string();
    v.value               = j["value"].to_string();
    v.type                = j["type"].to_string();
    v.evaluate_name       = j["evaluateName"].to_string();
    v.variables_reference = (int)j["variablesReference"].to_int();
    v.named_variables     = (int)j["namedVariables"].to_int();
    v.indexed_variables   = (int)j["indexedVariables"].to_int();
    return v;
}

Thread Thread::from(const Json& j)
{
    Thread t;
    t.id   = (int)j["id"].to_int();
    t.name = j["name"].to_string();
    return t;
}

//-----------------------------------------------------------------------------
// The client
//-----------------------------------------------------------------------------

Client::Client(std::unique_ptr<Transport> transport)
    : transport_(std::move(transport))
{
    framer_.on_message = [this](const Json& m) { received(m); };
    framer_.on_error   = [this](const std::string& why) {
        if (on_log)
            on_log("dap: " + why + "\n");
    };
    if (!transport_)
    {
        dead_ = true;
        return;
    }
    std::weak_ptr<bool> token = alive_token_;
    transport_->on_bytes = [this, token](const std::string& s) {
        if (!token.expired())
            framer_.feed(s);
    };
    transport_->on_stderr = [this, token](const std::string& s) {
        if (!token.expired() && on_log)
            on_log(s);
    };
    transport_->on_closed = [this, token](int code) {
        if (!token.expired())
            died("the debug adapter exited (" + std::to_string(code) + ")");
    };
}

Client::~Client()
{
    alive_token_.reset();
    if (transport_)
    {
        transport_->on_bytes  = nullptr;
        transport_->on_stderr = nullptr;
        transport_->on_closed = nullptr;
    }
}

int Client::request(const std::string& command, Json arguments, Done done)
{
    if (dead_ || !transport_)
    {
        if (done)
        {
            Response r;
            r.command = command;
            r.message = "the debug adapter exited";
            done(r);
        }
        return 0;
    }
    Json m = dil::json::object();
    m["seq"]     = ++seq_;
    m["type"]    = "request";
    m["command"] = command;
    if (!arguments.is_null())
        m["arguments"] = std::move(arguments);
    if (done)
        pending_[seq_] = std::move(done);   // with none, the answer is dropped on arrival
    if (on_trace)
        on_trace(m, true);
    transport_->send(frame(m));
    return seq_;
}

void Client::cancel(int seq)
{
    auto it = pending_.find(seq);
    if (it == pending_.end())
        return;
    Done done = std::move(it->second);
    pending_.erase(it);
    Json a = dil::json::object();
    a["requestId"] = seq;
    request("cancel", std::move(a), nullptr);
    if (done)
    {
        Response r;
        r.message     = "cancelled";
        r.request_seq = seq;
        done(r);
    }
}

void Client::received(const Json& m)
{
    if (on_trace)
        on_trace(m, false);
    const std::string type = m["type"].to_string();
    if (type == "response")
    {
        Response r;
        r.success     = m["success"].to_bool();
        r.command     = m["command"].to_string();
        r.message     = m["message"].to_string();
        r.body        = m["body"];
        r.request_seq = (int)m["request_seq"].to_int();
        if (!r.success && r.message.empty())
            r.message = r.body["error"]["format"].to_string();
        auto it = pending_.find(r.request_seq);
        if (it == pending_.end())
            return;   // cancelled, or never ours
        Done done = std::move(it->second);
        pending_.erase(it);
        if (done)
            done(r);
    }
    else if (type == "event")
    {
        Event e;
        e.event = m["event"].to_string();
        e.body  = m["body"];
        if (e.event == "capabilities" && !capabilities_.is_object())
            capabilities_.make_object();
        if (e.event == "capabilities")
            for (const auto& kv : e.body["capabilities"].members())
                capabilities_[kv.first] = kv.second;
        if (on_event)
            on_event(e);
    }
    else if (type == "request")
        reverse_request(m);
}

void Client::reverse_request(const Json& m)
{
    // runInTerminal and startDebugging: DILdbg runs the program itself, so
    // both are refused, as the protocol allows.
    Json r = dil::json::object();
    r["seq"]         = ++seq_;
    r["type"]        = "response";
    r["request_seq"] = m["seq"];
    r["command"]     = m["command"];
    r["success"]     = false;
    r["message"]     = "not supported by DILdbg";
    if (on_trace)
        on_trace(r, true);
    if (transport_)
        transport_->send(frame(r));
}

void Client::died(const std::string& why)
{
    if (dead_)
        return;
    dead_ = true;
    std::map<int, Done> pending;
    pending.swap(pending_);
    for (auto& p : pending)
        if (p.second)
        {
            Response r;
            r.message     = "the debug adapter exited";
            r.request_seq = p.first;
            p.second(r);
        }
    if (on_dead)
        on_dead(why);
}

//-- the calls -------------------------------------------------------------------

void Client::initialize(Done done)
{
    Json a = dil::json::object();
    a["clientID"]                     = "dildbg";
    a["clientName"]                   = "DILdbg";
    a["adapterID"]                    = "lldb-dap";
    a["locale"]                       = "en-US";
    a["linesStartAt1"]                = true;
    a["columnsStartAt1"]              = true;
    a["pathFormat"]                   = "path";
    a["supportsVariableType"]         = true;
    a["supportsVariablePaging"]       = false;
    a["supportsRunInTerminalRequest"] = false;
    a["supportsProgressReporting"]    = false;
    request("initialize", std::move(a), [this, done](const Response& r) {
        if (r.success)
            capabilities_ = r.body;
        if (done)
            done(r);
    });
}

void Client::set_breakpoints(const std::string& path, const std::vector<SourceBreakpoint>& bps,
                             std::function<void(bool, std::vector<Breakpoint>)> done)
{
    Json a = dil::json::object();
    a["source"]["path"] = path;
    Json& list = a["breakpoints"].make_array();
    for (const SourceBreakpoint& b : bps)
    {
        Json one = dil::json::object();
        one["line"] = b.line;
        if (!b.condition.empty())
            one["condition"] = b.condition;
        if (!b.hit_condition.empty())
            one["hitCondition"] = b.hit_condition;
        if (!b.log_message.empty())
            one["logMessage"] = b.log_message;
        list.push_back(std::move(one));
    }
    request("setBreakpoints", std::move(a), [done](const Response& r) {
        std::vector<Breakpoint> out;
        for (const Json& b : r.body["breakpoints"])
            out.push_back(Breakpoint::from(b));
        if (done)
            done(r.success, std::move(out));
    });
}

void Client::set_function_breakpoints(const std::vector<std::string>& names,
                                      std::function<void(bool, std::vector<Breakpoint>)> done)
{
    Json  a    = dil::json::object();
    Json& list = a["breakpoints"].make_array();
    for (const std::string& n : names)
    {
        Json one = dil::json::object();
        one["name"] = n;
        list.push_back(std::move(one));
    }
    request("setFunctionBreakpoints", std::move(a), [done](const Response& r) {
        std::vector<Breakpoint> out;
        for (const Json& b : r.body["breakpoints"])
            out.push_back(Breakpoint::from(b));
        if (done)
            done(r.success, std::move(out));
    });
}

void Client::threads(std::function<void(bool, std::vector<Thread>)> done)
{
    request("threads", Json(), [done](const Response& r) {
        std::vector<Thread> out;
        for (const Json& t : r.body["threads"])
            out.push_back(Thread::from(t));
        if (done)
            done(r.success, std::move(out));
    });
}

void Client::stack_trace(int thread_id, int start, int levels,
                         std::function<void(bool, std::vector<StackFrame>, int)> done)
{
    Json a = dil::json::object();
    a["threadId"]   = thread_id;
    a["startFrame"] = start;
    a["levels"]     = levels;
    request("stackTrace", std::move(a), [done](const Response& r) {
        std::vector<StackFrame> out;
        for (const Json& f : r.body["stackFrames"])
            out.push_back(StackFrame::from(f));
        const int total = (int)r.body["totalFrames"].to_int((int64_t)out.size());
        if (done)
            done(r.success, std::move(out), total);
    });
}

void Client::scopes(int frame_id, std::function<void(bool, std::vector<Scope>)> done)
{
    Json a = dil::json::object();
    a["frameId"] = frame_id;
    request("scopes", std::move(a), [done](const Response& r) {
        std::vector<Scope> out;
        for (const Json& s : r.body["scopes"])
            out.push_back(Scope::from(s));
        if (done)
            done(r.success, std::move(out));
    });
}

void Client::variables(int reference, std::function<void(bool, std::vector<Variable>)> done)
{
    Json a = dil::json::object();
    a["variablesReference"] = reference;
    request("variables", std::move(a), [done](const Response& r) {
        std::vector<Variable> out;
        for (const Json& v : r.body["variables"])
            out.push_back(Variable::from(v));
        if (done)
            done(r.success, std::move(out));
    });
}

void Client::evaluate(const std::string& expression, int frame_id, const std::string& context,
                      std::function<void(bool, std::string, std::string, int)> done)
{
    Json a = dil::json::object();
    a["expression"] = expression;
    if (frame_id > 0)
        a["frameId"] = frame_id;
    a["context"] = context;
    request("evaluate", std::move(a), [done](const Response& r) {
        if (!done)
            return;
        if (!r.success)
            done(false, r.message, std::string(), 0);
        else
            done(true, r.body["result"].to_string(), r.body["type"].to_string(),
                 (int)r.body["variablesReference"].to_int());
    });
}

namespace {

Json thread_arg(int thread_id)
{
    Json a = dil::json::object();
    a["threadId"] = thread_id;
    return a;
}

} // namespace

void Client::continue_(int thread_id, Done done) { request("continue", thread_arg(thread_id), std::move(done)); }
void Client::next(int thread_id, Done done) { request("next", thread_arg(thread_id), std::move(done)); }
void Client::step_in(int thread_id, Done done) { request("stepIn", thread_arg(thread_id), std::move(done)); }
void Client::step_out(int thread_id, Done done) { request("stepOut", thread_arg(thread_id), std::move(done)); }
void Client::pause(int thread_id, Done done) { request("pause", thread_arg(thread_id), std::move(done)); }

void Client::disconnect(bool terminate_debuggee, Done done)
{
    Json a = dil::json::object();
    a["terminateDebuggee"] = terminate_debuggee;
    request("disconnect", std::move(a), std::move(done));
}

} // namespace dap
