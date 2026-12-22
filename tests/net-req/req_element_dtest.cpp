// req_element.dil driven through
// dil::test::Screen<T> and dil::test::wait_until() (real time, for an answer
// that comes back off a worker thread) instead of req_element_test.cpp's
// hand-rolled frame()/settle(). Same screen, same fake backend
// (tests\net-core\net_fake_backend.h), same checks.
//
//   .\tests\net-req\req-element-dtest.ps1
#include "req_element.dil.h"
#include "theme.dil.h"

#include "net_fake_backend.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <mutex>
#include <string>
#include <vector>

using dil::test::Screen;

namespace {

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

dil::Item* child(Screen<ui::ReqElement>& s, int i)
{
    const std::vector<dil::Item*>* k = s.root().child_list();
    return k && i >= 0 && (size_t)i < k->size() ? (*k)[(size_t)i] : nullptr;
}

dil::RequestNode& node(Screen<ui::ReqElement>& s, Which w)
{
    static dil::RequestNode none;
    dil::Item*             it = child(s, (int)w);
    return it ? *static_cast<dil::RequestNode*>(it) : none;
}

std::string text(Screen<ui::ReqElement>& s, Which w)
{
    dil::Item* it = child(s, (int)w);
    return it ? static_cast<dil::Text*>(it)->text : std::string();
}

bool anything_busy(Screen<ui::ReqElement>& s)
{
    for (int i = kOk; i <= kSeen; ++i)
        if (node(s, (Which)i).busy)
            return true;
    return false;
}

// Real time between frames, for an answer that has to come back off a worker
// thread first -- dil::test::wait_until() pumps dil::run_frame_tasks() itself
// each turn; this also drives the screen so its bindings pick up what landed.
void settle(Screen<ui::ReqElement>& s, int ms = 500)
{
    dil::test::wait_until(
        [&] {
            s.frame();
            return !anything_busy(s);
        },
        ms);
    s.frames(3);   // the frame the handler runs in, and the one that shows it
}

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

DIL_TEST(ReqElement, whole_flow)
{
    Screen<ui::ReqElement> s;
    s.frames(2);

    //-- before anything has been asked for ------------------------------------

    EXPECT2(s->line() == "idle", "nothing asked for yet");
    EXPECT2(!node(s, kOk).busy, "not busy before send()");
    EXPECT2(text(s, kTextBusy) == "resting", "a binding on `busy` reads false");
    EXPECT2(node(s, kOk).status == 0, "no status yet");

    //-- what a Request is, to the rest of DIL ---------------------------------

    EXPECT2(node(s, kOk).no_layout, "a Request takes no part in layout");
    EXPECT2(node(s, kOk).frame.w == 0.0f && node(s, kOk).frame.h == 0.0f,
            "...and has no size of its own");

    //-- plain text back, with a field bound to a property ---------------------

    fake::reset();
    s->set_target("dil");
    s.frames(2);
    s->fn_fire(dil::Ctx{});
    s.frames(1);
    EXPECT2(node(s, kOk).busy, "busy the moment send() ran");
    EXPECT2(text(s, kTextBusy) == "asking", "and the binding that watches it followed");

    settle(s);
    EXPECT2(s->line() == "hello", "the body came back as text");
    EXPECT2(s->code() == 200, "`status`, read bare inside the handler");
    EXPECT2(s->finishes() == 1, "onFinished ran once");
    EXPECT2(s->failures() == 0, "onFailed did not run");
    EXPECT2(!node(s, kOk).busy, "busy cleared when it landed");
    EXPECT2(text(s, kTextBusy) == "resting", "...and the binding followed it back down");
    EXPECT2(seen_url().find("who=dil") != std::string::npos,
            "the bound property went on the wire (" + seen_url() + ")");
    EXPECT2(!text(s, kTextUrl).empty(), "a binding read the url it ended up at");

    //-- a mapped answer, read a member at a time ------------------------------

    s->fn_firePerson(dil::Ctx{});
    settle(s);
    EXPECT2(s->who() == "Ada", "result.name");
    EXPECT2(s->age() == 42, "result.age");
    EXPECT2(s->score() > 1.49f && s->score() < 1.51f, "result.score");
    EXPECT2(s->active(), "result.active");
    EXPECT2(s->city() == "Lisbon", "result.city, read through the class's own getter");

    //-- an answer that is not a 2xx -------------------------------------------

    s->fn_fireMissing(dil::Ctx{});
    settle(s);
    EXPECT2(s->failed() == "HttpStatus", "a 404 is a failure, named by the enum");
    EXPECT2(s->code() == 404, "...and the status is the one that came back");
    EXPECT2(s->line() == "hello", "onFinished did not run");

    //-- nowhere at all, compared against the enum -----------------------------

    const int was = s->failures();
    s->fn_fireNowhere(dil::Ctx{});
    settle(s);
    EXPECT2(s->failures() == was + 1, "onFailed ran for a request that went nowhere");
    EXPECT2(node(s, kNowhere).failure != 0, "a failure was recorded");
    EXPECT2(text(s, kTextWhy) == "offline" || text(s, kTextWhy) == "other",
            "the binding comparing failure to ReqFailure ran");

    //-- a required field, and a mangled name ----------------------------------

    fake::reset();
    s->fn_fireSeen(dil::Ctx{});
    settle(s);
    EXPECT2(s->line() == "seen", "the required field was set, so it went");
    EXPECT2(seen_header("X-Who") == "dil", "the mangled name reached the wire as declared");
    EXPECT2(seen_url().find("n=7") != std::string::npos,
            "and the int field with it (" + seen_url() + ")");

    //-- cancel(): the request stops and neither handler runs ------------------

    const int fin = s->finishes(), fail = s->failures();
    s->fn_fireSlow(dil::Ctx{});
    s.frames(2);
    EXPECT2(node(s, kSlow).busy, "the slow one is in flight");
    s->fn_stopSlow(dil::Ctx{});
    s.frames(2);
    EXPECT2(!node(s, kSlow).busy, "cancel() clears busy at once");
    settle(s, 800);
    EXPECT2(s->finishes() == fin, "a cancelled request does not finish");
    EXPECT2(s->failures() == fail, "...and does not fail either");

    //-- a second send() supersedes the first ----------------------------------

    s->set_wait("120");
    s.frames(2);
    s->fn_fireSlow(dil::Ctx{});
    s.frames(2);
    s->fn_fireSlow(dil::Ctx{});
    settle(s, 1200);
    EXPECT2(s->finishes() == fin + 1, "two sends, one answer");
    EXPECT2(s->failures() == fail, "and the one that was superseded said nothing");
    EXPECT2(s->line() == "slow done", "the second one is what landed");

    //-- one per copy of a repeated block --------------------------------------

    s->set_fireRepeats(true);
    dil::test::wait_until(
        [&] {
            s.frame();
            return !s->repLine().empty();
        },
        1500);
    EXPECT2(s->repLine() == "rep hello", "the copy's own Request sent and landed");

    //-- result.count and result.length (added 2026-10-14) ----------------------

    // settle() watches the first six only; these two are watched by what they write.
    s->fn_fireCount(dil::Ctx{});
    dil::test::wait_until([&] { s.frame(); return s->count() != 0; }, 1500);
    EXPECT2(s->count() == 2, "result.count: the rows an array result mapped");
    s->fn_fireBytes(dil::Ctx{});
    dil::test::wait_until([&] { s.frame(); return s->length() != 0; }, 1500);
    EXPECT2(s->length() == 5, "result.length: the bytes that came back");

    //-- a bound field is what it is when send() runs ----------------------------

    fake::reset();
    s->fn_fireFresh(dil::Ctx{});
    settle(s);
    EXPECT2(seen_url().find("who=fresh") != std::string::npos,
            "a property written just before send() went on the wire (" + seen_url() + ")");
}

// A Request inside a `visible: false` item: its onFinished runs all the same
// (review 2026-11-02f; it never ran, the tree ticking only what is shown).
DIL_TEST(ReqElement, a_hidden_request_still_finishes)
{
    Screen<ui::ReqElement> s;
    s.frames(2);
    fake::reset();
    s->fn_fireHidden(dil::Ctx{});
    dil::test::wait_until(
        [&] {
            s.frame();
            return s->hiddenDone() > 0;
        },
        1500);
    s.frames(3);
    EXPECT_COMPARE((int)s->hiddenDone(), 1);
}
