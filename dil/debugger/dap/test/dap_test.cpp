// DILdbg's DAP client.
#include "dil/debugger/dap/dil_dap.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_loop.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using dil::test::wait_until;
using dap::Json;

namespace {

Json parsed(const std::string& text)
{
    Json v;
    dil::json::parse(text, v);
    return v;
}

// A fake adapter that answers from a recorded transcript (D0's dap_probe.py
// JSONL: {"dir": "->"|"<-", "msg": ...}). Each request we send is answered by
// the next recorded response to the same command, renumbered to our seq, and
// followed by the events recorded after it, up to the next recorded request.
class ReplayTransport : public dap::Transport
{
public:
    explicit ReplayTransport(const std::string& path)
    {
        std::ifstream f(path);
        std::string   line;
        while (std::getline(f, line))
            if (!line.empty())
                lines_.push_back(parsed(line));
    }
    bool ok() const { return !lines_.empty(); }

    void send(const std::string& bytes) override
    {
        dap::Framer fr;
        fr.on_message = [this](const Json& m) { sent.push_back(m); answer(m); };
        fr.feed(bytes);
    }
    bool alive() const override { return alive_; }

    void die()
    {
        alive_ = false;
        if (on_closed)
            on_closed(9);
    }

    std::vector<Json> sent;
    bool              hold = false;   // answer nothing (for cancel and death)

private:
    void answer(const Json& req)
    {
        if (hold || req["command"].to_string() == "cancel")
            return;
        const std::string cmd = req["command"].to_string();
        for (size_t i = cursor_; i < lines_.size(); ++i)
        {
            const Json& m = lines_[i]["msg"];
            if (lines_[i]["dir"].to_string() != "<-" || m["type"].to_string() != "response" ||
                m["command"].to_string() != cmd)
                continue;
            Json r = m;
            r["request_seq"] = req["seq"];
            emit(r);
            // The events the adapter sent between this response and our next request.
            size_t j = i + 1;
            for (; j < lines_.size() && lines_[j]["dir"].to_string() == "<-"; ++j)
                if (lines_[j]["msg"]["type"].to_string() == "event")
                    emit(lines_[j]["msg"]);
            // ...and those it sent before this response that we have not given yet
            // (lldb-dap sends `initialized` after the launch response).
            cursor_ = i + 1;
            return;
        }
    }
    void emit(const Json& m)
    {
        // In two halves, split mid-header, to exercise the framing.
        const std::string f = dap::frame(m);
        if (on_bytes)
        {
            on_bytes(f.substr(0, 7));
            on_bytes(f.substr(7));
        }
    }

    std::vector<Json> lines_;
    size_t            cursor_ = 0;
    bool              alive_  = true;
};

std::string transcript() { return std::string(DIL_REPO) + "/dil/debugger/dap/test/transcripts/calculator-clang.jsonl"; }

bool exists(const std::string& p)
{
    std::ifstream f(p);
    return f.good();
}

} // namespace

DIL_TEST(Dap, framing_survives_every_split)
{
    Json a = dil::json::object();
    a["seq"]  = 1;
    a["type"] = "event";
    a["body"]["text"] = "héllo \r\n\r\n world";
    Json b = dil::json::object();
    b["seq"]  = 2;
    b["type"] = "response";
    const std::string both = dap::frame(a) + dap::frame(b);
    for (size_t cut = 0; cut <= both.size(); ++cut)
    {
        dap::Framer       fr;
        std::vector<Json> got;
        fr.on_message = [&](const Json& m) { got.push_back(m); };
        fr.feed(both.substr(0, cut));
        fr.feed(both.substr(cut));
        DIL_COMPARE(got.size(), (size_t)2);
        DIL_COMPARE(got[0]["body"]["text"].to_string(), std::string("héllo \r\n\r\n world"));
        DIL_COMPARE(got[1]["seq"].to_int(), (int64_t)2);
    }
    // Byte by byte, and with an extra header.
    dap::Framer fr;
    int         n = 0;
    fr.on_message = [&](const Json&) { ++n; };
    const std::string x = "Content-Type: application/vscode-jsonrpc\r\n" + dap::frame(b);
    for (char c : x)
        fr.feed(std::string(1, c));
    DIL_COMPARE(n, 1);
}

DIL_TEST(Dap, framing_reports_garbage_and_goes_on)
{
    dap::Framer fr;
    std::vector<std::string> errors;
    int                      n = 0;
    fr.on_message = [&](const Json&) { ++n; };
    fr.on_error   = [&](const std::string& e) { errors.push_back(e); };
    Json b = dil::json::object();
    b["seq"] = 3;
    fr.feed("Bogus: 1\r\n\r\nContent-Length: 5\r\n\r\n{nope" + dap::frame(b));
    DIL_COMPARE(errors.size(), (size_t)2);
    DIL_COMPARE(n, 1);
}

// Review 2026-11-06b: a handler that ends the session (destroying the Client,
// and the Framer in it) on one of two messages in a chunk -- the loop then went
// on reading the freed buffer.
DIL_TEST(Dap, framing_stops_when_a_handler_destroys_it)
{
    Json a = dil::json::object();
    a["seq"] = 1;
    Json b = dil::json::object();
    b["seq"] = 2;
    const std::string both = dap::frame(a) + dap::frame(b);
    int   n  = 0;
    auto* fr = new dap::Framer;
    fr->on_message = [&](const Json&) {
        ++n;
        delete fr;   // the owner goes, mid-feed
        fr = nullptr;
    };
    fr->feed(both);
    DIL_COMPARE(n, 1);
    DIL_VERIFY(fr == nullptr);

    // The same through on_error: a bad message, then a good one.
    n = 0;
    std::vector<std::string> errors;
    fr = new dap::Framer;
    fr->on_message = [&](const Json&) { ++n; };
    fr->on_error   = [&](const std::string& e) {
        errors.push_back(e);
        delete fr;
        fr = nullptr;
    };
    fr->feed("Bogus: 1\r\n\r\n" + dap::frame(b));
    DIL_COMPARE(errors.size(), (size_t)1);
    DIL_COMPARE(n, 0);
}

DIL_TEST(Dap, replayed_session_reads_like_the_real_one)
{
    auto* t = new ReplayTransport(transcript());
    if (!t->ok())
    {
        delete t;
        DIL_SKIP("no transcript");
    }
    dap::Client c{ std::unique_ptr<dap::Transport>(t) };
    std::vector<std::string> events;
    c.on_event = [&](const dap::Event& e) { events.push_back(e.event); };

    bool init = false;
    c.initialize([&](const dap::Response& r) { init = r.success; });
    DIL_VERIFY(init);   // the fake answers at once
    DIL_VERIFY(c.capabilities()["supportsConfigurationDoneRequest"].to_bool());

    Json la = dil::json::object();
    la["program"] = "calculator.exe";
    bool launched = false;
    c.launch(la, [&](const dap::Response& r) { launched = r.success; });
    DIL_VERIFY(launched);

    std::vector<dap::Breakpoint> bps;
    c.set_breakpoints("D:/x/calc_key.dil", { { 233 } }, [&](bool, std::vector<dap::Breakpoint> b) { bps = b; });
    DIL_COMPARE(bps.size(), (size_t)1);
    DIL_VERIFY(bps[0].verified);
    DIL_COMPARE(bps[0].line, 233);
    DIL_COMPARE(bps[0].source.name, std::string("calc_key.dil"));

    c.configuration_done([](const dap::Response&) {});
    bool stopped = false;
    for (const std::string& e : events)
        stopped = stopped || e == "stopped";
    DIL_VERIFY2(stopped, "the recorded stopped event came through");

    std::vector<dap::StackFrame> frames;
    c.stack_trace(1, 0, 8, [&](bool, std::vector<dap::StackFrame> f, int) { frames = f; });
    DIL_VERIFY(!frames.empty());
    DIL_COMPARE(frames[0].line, 233);
    DIL_VERIFY(frames[0].source.path.find("calc_key.dil") != std::string::npos);
    DIL_VERIFY(frames[0].name.find("CalcKey::flush") != std::string::npos);

    std::vector<dap::Scope> scopes;
    c.scopes(frames[0].id, [&](bool, std::vector<dap::Scope> s) { scopes = s; });
    DIL_VERIFY(!scopes.empty());
    DIL_COMPARE(scopes[0].name, std::string("Locals"));

    std::vector<dap::Variable> vars;
    c.variables(scopes[0].variables_reference, [&](bool, std::vector<dap::Variable> v) { vars = v; });
    bool has_this = false;
    for (const dap::Variable& v : vars)
        has_this = has_this || (v.name == "this" && v.variables_reference > 0);
    DIL_VERIFY(has_this);

    std::string result;
    c.evaluate("this->label_", frames[0].id, "watch", [&](bool, std::string r, std::string, int) { result = r; });
    DIL_COMPARE(result, std::string("\"AC\""));

    // Every request we sent was answered, with our own seq.
    DIL_COMPARE(c.pending(), 0);
    int seq = 0;
    for (const Json& m : t->sent)
        DIL_COMPARE(m["seq"].to_int(), (int64_t)++seq);
}

DIL_TEST(Dap, cancel_answers_at_once_and_drops_the_late_reply)
{
    auto* t = new ReplayTransport(transcript());
    if (!t->ok())
    {
        delete t;
        DIL_SKIP("no transcript");
    }
    dap::Client c{ std::unique_ptr<dap::Transport>(t) };
    t->hold = true;
    std::string why;
    int         calls = 0;
    const int   seq   = c.request("threads", Json(), [&](const dap::Response& r) {
        ++calls;
        why = r.message;
    });
    DIL_COMPARE(c.pending(), 1);
    c.cancel(seq);
    DIL_COMPARE(calls, 1);
    DIL_COMPARE(why, std::string("cancelled"));
    DIL_COMPARE(c.pending(), 0);
    DIL_COMPARE(t->sent.back()["command"].to_string(), std::string("cancel"));
    DIL_COMPARE(t->sent.back()["arguments"]["requestId"].to_int(), (int64_t)seq);
}

DIL_TEST(Dap, adapter_death_fails_what_is_pending)
{
    auto* t = new ReplayTransport(transcript());
    if (!t->ok())
    {
        delete t;
        DIL_SKIP("no transcript");
    }
    dap::Client c{ std::unique_ptr<dap::Transport>(t) };
    t->hold = true;
    std::vector<std::string> msgs;
    std::string              dead;
    c.on_dead = [&](const std::string& w) { dead = w; };
    c.request("threads", Json(), [&](const dap::Response& r) { msgs.push_back(r.message); });
    c.request("stackTrace", Json(), [&](const dap::Response& r) { msgs.push_back(r.message); });
    t->die();
    DIL_COMPARE(msgs.size(), (size_t)2);
    DIL_COMPARE(msgs[0], std::string("the debug adapter exited"));
    DIL_VERIFY(!dead.empty());
    DIL_VERIFY(!c.alive());
    bool after = false;
    DIL_COMPARE(c.request("threads", Json(), [&](const dap::Response& r) { after = !r.success; }), 0);
    DIL_VERIFY(after);
}

DIL_TEST(Dap, reverse_requests_are_refused)
{
    auto* t = new ReplayTransport(transcript());
    if (!t->ok())
    {
        delete t;
        DIL_SKIP("no transcript");
    }
    dap::Client c{ std::unique_ptr<dap::Transport>(t) };
    Json rq = dil::json::object();
    rq["seq"]     = 77;
    rq["type"]    = "request";
    rq["command"] = "runInTerminal";
    t->on_bytes(dap::frame(rq));
    DIL_VERIFY(!t->sent.empty());
    DIL_COMPARE(t->sent.back()["type"].to_string(), std::string("response"));
    DIL_COMPARE(t->sent.back()["request_seq"].to_int(), (int64_t)77);
    DIL_VERIFY(!t->sent.back()["success"].to_bool());
}

// The real lldb-dap against a debug build (D5's exit): skipped when either is missing.
DIL_TEST(Dap, real_lldb_dap_launch_break_step_terminate)
{
    const std::string repo = DIL_REPO;
    std::string dap_exe = repo + "/dil/third_party/lldb/bin/lldb-dap.exe";
    if (const char* e = std::getenv("DIL_LLDB_DAP"))
        dap_exe = e;
    const std::string exe = repo + "/out/calculator-win64-debug/calculator.exe";
    const std::string dil = repo + "/samples/calculator/calc_key.dil";
    if (!exists(dap_exe) || !exists(exe))
        DIL_SKIP("needs dil/third_party/lldb (tools/dil-debugger/fetch_llvm.sh) and "
                 "out/calculator-win64-debug (build.ps1 samples\calculator -Platform windows -Debug)");

    std::string err;
    auto        t = dap::ProcessTransport::start(dap_exe, {}, {}, &err);
    DIL_VERIFY2(t != nullptr, err.c_str());
    dap::Client c(std::move(t));
    int  stopped_thread = 0;
    bool exited         = false;
    c.on_event = [&](const dap::Event& e) {
        if (e.event == "stopped")
            stopped_thread = (int)e.body["threadId"].to_int();
        if (e.event == "exited" || e.event == "terminated")
            exited = true;
    };

    bool init = false;
    c.initialize([&](const dap::Response& r) { init = r.success; });
    DIL_VERIFY(wait_until([&] { return init; }, 20000));

    Json la = dil::json::object();
    la["program"] = exe;
    la["cwd"]     = repo + "/out/calculator-win64-debug";
    bool launched = false;
    c.launch(la, [&](const dap::Response& r) { launched = r.success; });
    DIL_VERIFY(wait_until([&] { return launched; }, 30000));

    std::vector<dap::Breakpoint> bps;
    bool                         bp_done = false;
    c.set_breakpoints(dil, { { 233 } }, [&](bool, std::vector<dap::Breakpoint> b) {
        bps     = b;
        bp_done = true;
    });
    DIL_VERIFY(wait_until([&] { return bp_done; }, 60000));
    DIL_VERIFY(!bps.empty() && bps[0].verified);
    c.configuration_done(nullptr);
    DIL_VERIFY(wait_until([&] { return stopped_thread != 0; }, 60000));

    std::vector<dap::StackFrame> frames;
    c.stack_trace(stopped_thread, 0, 5, [&](bool, std::vector<dap::StackFrame> f, int) { frames = f; });
    DIL_VERIFY(wait_until([&] { return !frames.empty(); }, 20000));
    DIL_COMPARE(frames[0].line, 233);
    DIL_VERIFY(frames[0].source.path.find("calc_key.dil") != std::string::npos);

    std::string label;
    c.evaluate("this->label_", frames[0].id, "watch", [&](bool, std::string r, std::string, int) { label = r; });
    DIL_VERIFY(wait_until([&] { return !label.empty(); }, 20000));
    DIL_COMPARE(label, std::string("\"AC\""));

    std::vector<dap::Thread> threads;
    c.threads([&](bool, std::vector<dap::Thread> ts) { threads = ts; });
    DIL_VERIFY(wait_until([&] { return !threads.empty(); }, 20000));

    const int tid  = stopped_thread;
    stopped_thread = 0;
    int stepped_on = 0;
    c.next(tid);
    DIL_VERIFY(wait_until([&] { return stopped_thread != 0; }, 30000));
    c.stack_trace(stopped_thread, 0, 1, [&](bool, std::vector<dap::StackFrame> f, int) {
        stepped_on = f.empty() ? -1 : f[0].line;
    });
    DIL_VERIFY(wait_until([&] { return stepped_on != 0; }, 20000));
    DIL_COMPARE(stepped_on, 234);

    bool gone = false;
    c.disconnect(true, [&](const dap::Response&) { gone = true; });
    DIL_VERIFY(wait_until([&] { return gone; }, 30000));
}
