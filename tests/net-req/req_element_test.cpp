// Drives tests\net-req\req_element.dil frame by frame: the Request element,
// its properties, its handlers, its two methods, and what a binding that
// watches one comes to.
//
//   .\tests\net-req\req-element-test.ps1
//
// No window and no GL, and no network either -- what answers is
// tests\net-core\net_fake_backend.h. The real DIL runtime is linked, so
// dil::run_frame_tasks() here is the one dil_net.cpp registered its completion
// hook with: an answer lands at the top of a frame exactly as it does in an
// app, and the handler runs inside build(), where every DIL handler runs.
//
// The elements are reached through the item tree rather than by name: a
// generated component keeps them private, and the order they are added in is
// the order they are written in.
#include "req_element.dil.h"
#include "theme.dil.h"

#include "net_fake_backend.h"

#include <stdio.h>

#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

void same_i(long long got, long long want, const std::string& what)
{
    check(got == want,
          what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

void section(const char* name)
{
    printf("-- %s\n", name);
}

//-----------------------------------------------------------------------------
// Frames
//-----------------------------------------------------------------------------

const float kDt   = 0.016f;
double      g_now = 0.0;

void frame(ui::ReqElement& s)
{
    // What dil::Application does at the top of every frame it draws: hand over
    // whatever finished off the frame thread, then build.
    dil::run_frame_tasks();

    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 1400.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

void frames(ui::ReqElement& s, int n)
{
    for (int i = 0; i < n; ++i)
        frame(s);
}

//-----------------------------------------------------------------------------
// The elements, in the order they are written
//-----------------------------------------------------------------------------

enum Which
{
    kOk = 0,
    kPerson,
    kMissing,
    kNowhere,
    kSlow,
    kSeen,
    kTextBusy,
    kTextBar,
    kTextWhy,
    kTextUrl,
};

dil::Item* child(ui::ReqElement& s, int i)
{
    const std::vector<dil::Item*>* k = s.root().child_list();
    return k && i >= 0 && (size_t)i < k->size() ? (*k)[(size_t)i] : nullptr;
}

dil::RequestNode& node(ui::ReqElement& s, Which w)
{
    static dil::RequestNode none;
    dil::Item*             it = child(s, (int)w);
    return it ? *static_cast<dil::RequestNode*>(it) : none;
}

std::string text(ui::ReqElement& s, Which w)
{
    dil::Item* it = child(s, (int)w);
    return it ? static_cast<dil::Text*>(it)->text : std::string();
}

bool anything_busy(ui::ReqElement& s)
{
    for (int i = kOk; i <= kSeen; ++i)
        if (node(s, (Which)i).busy)
            return true;
    return false;
}

// Frames with a little real time between them, for an answer that has to come
// back off a worker thread first.
void settle(ui::ReqElement& s, int ms = 500)
{
    for (int i = 0; i < ms / 5; ++i)
    {
        frame(s);
        if (!anything_busy(s))
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    frames(s, 3);   // the frame the handler runs in, and the one that shows it
}

//-----------------------------------------------------------------------------
// What the fake backend saw
//-----------------------------------------------------------------------------

std::string seen_url()
{
    fake::Seen&                 s = fake::seen();
    std::lock_guard<std::mutex> lock(s.m);
    return s.url;
}

std::string seen_header(const char* name)
{
    fake::Seen&                 s = fake::seen();
    std::lock_guard<std::mutex> lock(s.m);
    return s.headers.value(name);
}

} // namespace

int main()
{
    ui::ReqElement s;
    frames(s, 3);

    //-- before anything has been asked for ------------------------------------

    section("at rest");
    same(s.line(), "idle", "nothing asked for yet");
    check(!node(s, kOk).busy, "not busy before send()");
    same(text(s, kTextBusy), "resting", "a binding on `busy` reads false");
    same_i(node(s, kOk).status, 0, "no status yet");

    //-- what a Request is, to the rest of DIL ---------------------------------

    section("shape");
    check(node(s, kOk).no_layout, "a Request takes no part in layout");
    check(node(s, kOk).frame.w == 0.0f && node(s, kOk).frame.h == 0.0f,
          "...and has no size of its own");

    //-- plain text back, with a field bound to a property ---------------------

    section("text, and a bound field");
    fake::reset();
    s.set_target("dil");
    frames(s, 2);
    s.fn_fire(dil::Ctx{});
    frames(s, 1);
    check(node(s, kOk).busy, "busy the moment send() ran");
    same(text(s, kTextBusy), "asking", "and the binding that watches it followed");

    settle(s);
    same(s.line(), "hello", "the body came back as text");
    same_i(s.code(), 200, "`status`, read bare inside the handler");
    same_i(s.finishes(), 1, "onFinished ran once");
    same_i(s.failures(), 0, "onFailed did not run");
    check(!node(s, kOk).busy, "busy cleared when it landed");
    same(text(s, kTextBusy), "resting", "...and the binding followed it back down");
    check(seen_url().find("who=dil") != std::string::npos,
          "the bound property went on the wire (" + seen_url() + ")");
    check(!text(s, kTextUrl).empty(), "a binding read the url it ended up at");

    //-- a mapped answer, read a member at a time ------------------------------

    section("result.<member>");
    s.fn_firePerson(dil::Ctx{});
    settle(s);
    same(s.who(), "Ada", "result.name");
    same_i(s.age(), 42, "result.age");
    check(s.score() > 1.49f && s.score() < 1.51f, "result.score");
    check(s.active(), "result.active");
    same(s.city(), "Lisbon", "result.city, read through the class's own getter");

    //-- an answer that is not a 2xx -------------------------------------------

    section("a failure with a status");
    s.fn_fireMissing(dil::Ctx{});
    settle(s);
    same(s.failed(), "HttpStatus", "a 404 is a failure, named by the enum");
    same_i(s.code(), 404, "...and the status is the one that came back");
    same(s.line(), "hello", "onFinished did not run");

    //-- nowhere at all, compared against the enum -----------------------------

    section("the enum in a binding");
    const int was = s.failures();
    s.fn_fireNowhere(dil::Ctx{});
    settle(s);
    same_i(s.failures(), was + 1, "onFailed ran for a request that went nowhere");
    check(node(s, kNowhere).failure != 0, "a failure was recorded");
    check(text(s, kTextWhy) == "offline" || text(s, kTextWhy) == "other",
          "the binding comparing failure to ReqFailure ran");

    //-- a required field, and a mangled name ----------------------------------

    section("a required field");
    fake::reset();
    s.fn_fireSeen(dil::Ctx{});
    settle(s);
    same(s.line(), "seen", "the required field was set, so it went");
    same(seen_header("X-Who"), "dil", "the mangled name reached the wire as declared");
    check(seen_url().find("n=7") != std::string::npos,
          "and the int field with it (" + seen_url() + ")");

    //-- cancel(): the request stops and neither handler runs ------------------

    section("cancel()");
    const int fin = s.finishes(), fail = s.failures();
    s.fn_fireSlow(dil::Ctx{});
    frames(s, 2);
    check(node(s, kSlow).busy, "the slow one is in flight");
    s.fn_stopSlow(dil::Ctx{});
    frames(s, 2);
    check(!node(s, kSlow).busy, "cancel() clears busy at once");
    settle(s, 800);
    same_i(s.finishes(), fin, "a cancelled request does not finish");
    same_i(s.failures(), fail, "...and does not fail either");

    //-- a second send() supersedes the first ----------------------------------

    section("send() twice");
    s.set_wait("120");
    frames(s, 2);
    s.fn_fireSlow(dil::Ctx{});
    frames(s, 2);
    s.fn_fireSlow(dil::Ctx{});
    settle(s, 1200);
    same_i(s.finishes(), fin + 1, "two sends, one answer");
    same_i(s.failures(), fail, "and the one that was superseded said nothing");
    same(s.line(), "slow done", "the second one is what landed");

    //-- one per copy of a repeated block --------------------------------------

    section("inside a repeated block");
    s.set_fireRepeats(true);
    for (int i = 0; i < 200 && s.repLine().empty(); ++i)
    {
        frame(s);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    same(s.repLine(), "rep hello", "the copy's own Request sent and landed");

    printf("%s: %d checks, %d failures\n", failures ? "FAILED" : "ok", checks, failures);
    return failures ? 1 : 0;
}
