// req_unit_test.cpp ported onto dil/test. Same
// descriptor, build(), send(), send_blocking(), registry, mapped-json, body,
// file-result, progress and odds-and-ends checks against
// tests/net-req/req_test.req, now DIL_TESTs with dil/test's own runner instead
// of a hand-rolled tally. req_unit_test.cpp/req-unit-test.ps1 stay as they
// are.
//
// No DIL, no window and no network. dil_net.cpp and dil_net_req.cpp are
// stubbed exactly as the original stubbed them, rather than linking dil.cpp;
// what speaks HTTP is tests/net-core/net_fake_backend.h.
//
//   .\tests\net-req\req-unit-dtest.ps1

#include "req_test.req.h"

#include "dil/net/dil_net_req_json.h"
#include "dil/net/dil_net_req.h"
#include "dil/net/dil_net_req_model.h"
#include "dil/net/dil_net_req_screen.h"   // progress, onto a screen's properties
#include "dil/runtime/dil_screen.h"
#include "dil/runtime/dil_settings.h"

#include "dil/test/dil_test.h"

#include "net_fake_backend.h"

#include <stdlib.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#endif

#include <chrono>
#include <thread>

// Deliberately NOT `using namespace dil::net`: that would bring dil::net::req
// into scope beside the generated namespace, which is also called req, and
// every `req::GetOk` below would be ambiguous. An app hits the same thing; the
// answer is the two short aliases here.
namespace net = dil::net;
namespace rq  = dil::net::req;

using net::Error;
using net::Handle;
using net::Method;
using net::Request;
using net::Response;

//-----------------------------------------------------------------------------
// The runtime calls dil_net.cpp and dil_net_req.cpp make
//-----------------------------------------------------------------------------

namespace dil {

static int g_hooks = 0;
static void (*g_hook[8])() = {};

void wake_host() {}

void add_frame_task_hook(void (*run)())
{
    for (int i = 0; i < g_hooks; ++i)
        if (g_hook[i] == run)
            return;
    if (g_hooks < 8)
        g_hook[g_hooks++] = run;
}

// What dil::Application does at the top of every frame it draws.
void run_frame_tasks()
{
    for (int i = 0; i < g_hooks; ++i)
        if (g_hook[i])
            g_hook[i]();
}

namespace app {
State state() { return State::Active; }
}

} // namespace dil

//-----------------------------------------------------------------------------
// The harness
//-----------------------------------------------------------------------------

namespace {

void check(bool ok, const char* what) { EXPECT2(ok, what); }

void check_eq(const std::string& got, const char* want, const char* what)
{
    EXPECT2(got == want, std::string(what) + ": wanted \"" + want + "\", got \"" + got + "\"");
}

void check_eq(long long got, long long want, const char* what)
{
    EXPECT2(got == want, std::string(what) + ": wanted " + std::to_string(want) + ", got " +
                             std::to_string(got));
}

// Frames, until the request's handler has run. Every completion here reaches
// the app through a frame task, whether it went on the wire or failed before
// it did, so waiting is the same either way.
bool pump_until(bool& done, int ms = 4000)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (!done && std::chrono::steady_clock::now() < until)
    {
        dil::run_frame_tasks();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return done;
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

std::string seen_body()
{
    fake::Seen&                 s = fake::seen();
    std::lock_guard<std::mutex> lock(s.m);
    return s.body;
}

int seen_requests()
{
    fake::Seen&                 s = fake::seen();
    std::lock_guard<std::mutex> lock(s.m);
    return s.requests;
}

} // namespace

//-----------------------------------------------------------------------------
// What the compiler wrote
//-----------------------------------------------------------------------------

DIL_TEST(ReqUnit, descriptors)
{
    const rq::RequestDesc& d = req::GetOk::descriptor();
    check_eq(d.id, "ok", "the id is the registry key");
    check_eq(d.name, "GetOk", "the name is the block's");
    check_eq(d.base, "http://fake.invalid/", "base came through `use`");
    check_eq(d.url, "ok", "url is the block's own");
    check(d.sendable(), "a block with a url is sendable");
    check_eq(d.connect_timeout_ms, 1500, "the connect timeout came through `use`");
    check_eq(d.read_timeout_ms, 2500, "the read timeout came through `use`");
    check(!d.use_cookies, "`cookies off` came through `use`");
    check(d.tls_cleartext, "`tls cleartext on` came through `use`");
    check(d.result == rq::ResultKind::Text, "`result string`");

    // An own declaration beats a reused one, wherever it sits in the block.
    const rq::Bag bag(&d);
    const int     apply = bag.index_of("Apply-X");
    check(apply >= 0, "Apply-X is a field of GetOk");
    check_eq(d.fields[apply].def, "mine", "GetOk's own Apply-X beats Common's");

    // ...and the fields are sorted, which is what makes index_of() a binary
    // search rather than a walk.
    bool sorted = true;
    for (uint16_t i = 1; i < d.field_count; ++i)
        if (strcmp(d.fields[i - 1].name, d.fields[i].name) >= 0)
            sorted = false;
    check(sorted, "the field table is sorted by name");

    check(!req::Common::descriptor().sendable(), "Common declares no url");

    // Question 5: a block that gives a reused required field a default
    // satisfies it.
    const rq::RequestDesc& rel = req::Relaxed::descriptor();
    const rq::Bag          rb(&rel);
    const int              nd = rb.index_of("NoDefault");
    check(nd >= 0, "NoDefault reached Relaxed");
    check(!rel.fields[nd].required, "a `use`d required field with a default is not required");
    check_eq(rel.fields[nd].def, "filled in", "and the default is the reusing block's");

    check(req::Required::descriptor().fields[
              rq::Bag(&req::Required::descriptor()).index_of("NoDefault")].required,
          "...while in Required itself it still is");

    // `use headers` takes the headers and nothing else; `use params` the
    // other way round.
    check(rq::Bag(&req::HeadersOnly::descriptor()).index_of("NoDefault") >= 0,
          "`use headers` brought the header");
    check(rq::Bag(&req::HeadersOnly::descriptor()).index_of("Also") < 0,
          "`use headers` left the param behind");
    check(rq::Bag(&req::ParamsOnly::descriptor()).index_of("Also") >= 0,
          "`use params` brought the param");
    check(rq::Bag(&req::ParamsOnly::descriptor()).index_of("NoDefault") < 0,
          "`use params` left the header behind");

    // Names mangled to identifiers, and `as` naming one outright: these are
    // compile-time facts, so calling them at all is the test.
    req::GetOk g;
    g.set_Apply_X("x").set_key("k").set_Mode(7);
    check(true, "set_Apply_X(), set_key() and set_Mode() compile and chain");
}

//-----------------------------------------------------------------------------
// build(): a descriptor and its values, as a dil::net::Request
//-----------------------------------------------------------------------------

DIL_TEST(ReqUnit, build)
{
    {
        req::GetOk r;
        const Request built = r.build();
        check_eq(built.url, "http://fake.invalid/ok", "base and url are joined");
        check_eq(built.headers.value("Accept"), "application/json", "a default is sent");
        check_eq(built.headers.value("Apply-X"), "mine", "the own default, not the reused one");
        check_eq(built.headers.value("Mode"), "4", "an int default goes out as text");
        check(built.method == Method::Get, "GET is the default verb");
        check_eq(built.connect_timeout_ms, 1500, "the timeout reached the Request");
        check(!built.use_cookies, "`cookies off` reached the Request");
    }

    {
        req::GetOk r;
        r.set_Mode(42).set_Accept("text/plain");
        const Request built = r.build();
        check_eq(built.headers.value("Mode"), "42", "a set value beats the default");
        check_eq(built.headers.value("Accept"), "text/plain", "...for a string too");
    }

    {
        // Query building: every type, a list that repeats, and `: null` left
        // out because it was never set.
        req::Query q;
        q.set_q("a b");
        const Request built = q.build();
        check(built.url.find("q=a%20b") != std::string::npos, "a query value is escaped");
        check(built.url.find("page=1") != std::string::npos, "an int default");
        check(built.url.find("ratio=0.5") != std::string::npos, "a real default");
        check(built.url.find("verbose=false") != std::string::npos, "a bool default is false");
        check(built.url.find("tag=red") != std::string::npos, "a list default, first value");
        check(built.url.find("tag=green") != std::string::npos, "...and the second");
        check(built.url.find("opt=") == std::string::npos, "`: null` is left out when unset");

        q.set_verbose(true).set_ratio(0.25).set_page(3);
        q.set_tag({ "one", "two", "three" });
        q.set_opt("here");
        const Request again = q.build();
        check(again.url.find("verbose=true") != std::string::npos, "a bool set to true");
        check(again.url.find("page=3") != std::string::npos, "an int that was set");
        check(again.url.find("ratio=0.25") != std::string::npos, "a real that was set");
        check(again.url.find("tag=one") != std::string::npos, "a list that was set");
        check(again.url.find("tag=three") != std::string::npos, "...to the end");
        check(again.url.find("tag=red") == std::string::npos, "the default list is gone");
        check(again.url.find("opt=here") != std::string::npos, "`: null` set is sent");
    }

    {
        // A required field, and {Name} in a url -- percent-encoded, so a value
        // cannot add a path segment of its own.
        req::Person p;
        rq::Failure why = rq::Failure::None;
        std::string message;
        p.build(&why, &message);
        check(why == rq::Failure::MissingField, "a required field that was never set");
        check(message.find("Number") != std::string::npos, "...and the message names it");

        p.set_Number("12/24");
        const Request built = p.build(&why, &message);
        check(why == rq::Failure::None, "once it is set, it builds");
        check_eq(built.url, "http://fake.invalid/people/12%2F24/person",
                 "{Number} is escaped and {id} is the builtin");
    }

    {
        // `param raw`: the app's own address, as it built it.
        req::RawBase r;
        r.set_Root("http://fake.invalid:8080/calibre%20lib");
        const Request built = r.build();
        check_eq(built.url, "http://fake.invalid:8080/calibre%20lib/ajax/a%20b%2Fc",
                 "a raw param goes in as given, an ordinary one beside it is escaped");

        // dilc review 2026-10-19 RN-8: a raw value cannot end the request line
        // early -- a CR, LF or space in the url is a BadUrl, nothing is sent.
        rq::Failure why = rq::Failure::None;
        std::string message;
        r.set_Root("http://fake.invalid\r\nX-Injected: yes");
        r.build(&why, &message);
        check(why == rq::Failure::BadUrl, "a raw value with a CR LF is refused");
        r.set_Root("http://fake.invalid/a b");
        why = rq::Failure::None;
        r.build(&why, &message);
        check(why == rq::Failure::BadUrl, "...and one with a space");
    }

    {
        // dilc review 2026-10-19: a real goes on the wire in its shortest
        // spelling that reads back the same -- 0.1, not 0.10000000000000001.
        req::Query q;
        q.set_q("x").set_ratio(0.1);
        const Request built = q.build();
        check(built.url.find("ratio=0.1") != std::string::npos &&
                  built.url.find("ratio=0.10") == std::string::npos,
              "0.1 is sent as 0.1");
        q.set_ratio(0.1 + 0.2);
        const Request sum = q.build();
        check(sum.url.find("ratio=0.30000000000000004") != std::string::npos,
              "0.1 + 0.2 still round-trips (17 digits)");
    }

    {
        // dilc review 2026-10-19 RN-5 (user decision): `type "..."` after
        // json / form / multipart is the Content-Type the body goes out with.
        req::PostJsonTyped j;
        check_eq(j.build().headers.value("Content-Type"), "application/vnd.api+json",
                 "`body json type` is sent");
        req::PostFormTyped f;
        const Request form = f.build();
        check_eq(form.headers.value("Content-Type"), "application/x-www-form-urlencoded; charset=utf-8",
                 "`body form type` is sent");
        check(form.body.find("q=a") != std::string::npos, "...and the form is still written");
        req::PostMultiTyped m;
        const std::string mct = m.build().headers.value("Content-Type");
        check(mct.compare(0, 28, "multipart/related; boundary=") == 0 && mct.size() > 28,
              "`body multipart type` keeps the boundary the parts were written with");
    }

    {
        // Post params become an application/x-www-form-urlencoded body.
        req::PostThing p;
        p.set_name("Ada");
        const Request built = p.build();
        check(built.method == Method::Post, "`verb post`");
        check_eq(built.headers.value("Content-Type"), "application/x-www-form-urlencoded",
                 "post params are a form");
        check(built.body.find("name=Ada") != std::string::npos, "the name went into the body");
        check(built.body.find("age=7") != std::string::npos, "and the int default with it");
        check(built.url.find('?') == std::string::npos, "a post param is not in the query");
    }

    {
        // Auth, interpolated from an interpolation-only param.
        req::Authed a;
        a.set_Token("sekrit");
        const Request built = a.build();
        check_eq(built.headers.value("Authorization"), "Bearer sekrit",
                 "{Token} reached the bearer");
        check_eq(built.headers.value("User-Agent"), "dil-req-test/1.0", "`agent`");
        check(built.url.find("Token") == std::string::npos,
              "an interpolation-only param is nowhere on the wire");
    }

    {
        // D4: Digest is set as plain fields, interpolated, and no Authorization
        // header is put on the request ahead of the server's question.
        req::DigestAuthed a;
        a.set_Token("secret");
        const Request built = a.build();
        check(built.auth_scheme == dil::net::AuthScheme::Digest, "`auth digest`");
        check_eq(built.auth_user, "calibre", "the Digest user");
        check_eq(built.auth_password, "secret", "{Token} reached the Digest password");
        check_eq(built.headers.value("Authorization"), "", "Digest sends nothing until asked");
        check_eq(built.first_byte_timeout_ms, 600000, "`timeout first-byte`");
        check_eq(built.stall_timeout_ms, 60000, "`timeout stall`");
        check_eq(built.read_timeout_ms, 2500, "the read timeout is what `use` gave it");

        req::AnyAuthed y;
        const Request  any = y.build();
        check(any.auth_scheme == dil::net::AuthScheme::Any, "`auth any`");
        check_eq(any.first_byte_timeout_ms, 0, "an unset first-byte is 0");
        check_eq(any.stall_timeout_ms, 4000, "a stall alone");
    }

    {
        req::NoRedirect n;
        const Request   built = n.build();
        check(!built.follow_redirects, "`redirects off`");
        req::Redirected r;
        check_eq(r.build().max_redirects, 5, "`redirects 5`");
        req::Flaky f;
        check_eq(f.build().retry.attempts, 3, "`retry 3`");
    }
}

//-----------------------------------------------------------------------------
// Sending
//-----------------------------------------------------------------------------

DIL_TEST(ReqUnit, send)
{
    {
        fake::reset();
        bool              done = false;
        req::GetOk::Result got;
        req::GetOk         r;
        r.set_key("abc");
        r.send([&](const req::GetOk::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the handler ran on a frame");
        check(got.success, "200 is a success");
        check_eq(got.status, 200, "the status");
        check_eq(got.text, "hello", "`result string` is the body");
        check_eq(got.body, "hello", "and the raw body is kept beside it");
        check_eq(got.url, "http://fake.invalid/ok", "where it ended up");
        check_eq(got.received, 5, "how much came back");
        check(got.total_ms >= 0, "how long it took");
        check_eq(got.attempts, 1, "one attempt");
        check(got.failure == rq::Failure::None, "nothing went wrong");
        check_eq(seen_header("Apply-X"), "mine", "the server saw the own default");
        check_eq(seen_header("X-Api-Key"), "abc", "...and what `as key` set");
        check_eq(seen_header("Accept"), "application/json", "...and the reused one");
    }

    {
        // result bytearray.
        fake::reset();
        bool                  done = false;
        req::GetBytes::Result got;
        req::GetBytes         r;
        r.send([&](const req::GetBytes::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the bytes came back");
        check_eq((long long)got.bytes.size(), 2048, "`result bytearray` is the body's bytes");
        check(got.bytes.size() == got.body.size(), "the raw body is the same length");
    }

    {
        // discard body: the payload, and not a second copy of it.
        fake::reset();
        bool               done = false;
        req::Quiet::Result got;
        req::Quiet         r;
        r.send([&](const req::Quiet::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the discarding request came back");
        check_eq((long long)got.text.size(), 4096, "the payload is whole");
        check(got.body.empty(), "`discard body` means the raw body is not kept");
        check_eq(got.received, 4096, "...and `received` still says how much arrived");
    }

    {
        // A query, on the wire this time.
        fake::reset();
        bool done = false;
        req::Query q;
        q.set_q("hi").set_verbose(true);
        q.send([&](const req::Query::Result&) { done = true; });
        check(pump_until(done), "the query request came back");
        const std::string url = seen_url();
        check(url.find("q=hi") != std::string::npos, "the server saw the query");
        check(url.find("tag=red&") != std::string::npos ||
                  url.find("tag=red") != std::string::npos,
              "...and the repeated list");
    }

    {
        // A form body, echoed back.
        fake::reset();
        bool                   done = false;
        req::PostThing::Result got;
        req::PostThing         p;
        p.set_name("Ada").set_age(36);
        p.send([&](const req::PostThing::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the post came back");
        check(got.text.find("name=Ada") != std::string::npos, "/echo sent the form back");
        check(got.text.find("age=36") != std::string::npos, "...with the value that was set");
        check_eq(seen_body(), got.text.c_str(), "and it is what the server saw");
        check(got.sent > 0, "`sent` counted the body");
    }

    {
        // A missing required field never goes on the wire, and its handler
        // still runs on a frame.
        fake::reset();
        bool                done = false;
        req::Person::Result got;
        req::Person         p;
        const Handle        h = p.send([&](const req::Person::Result& res) {
            got  = res;
            done = true;
        });
        check(!h.valid(), "nothing went out, so the Handle names nothing");
        check_eq(seen_requests(), 0, "the server was never asked");
        check(!done, "and the handler did not run inline");
        check(pump_until(done), "it ran on the next frame instead");
        check(got.failure == rq::Failure::MissingField, "Failure::MissingField");
        check(!got.success, "which is not a success");
        check(got.summary().find("Number") != std::string::npos, "summary() names the field");
    }

    {
        // A 404 is an answer, not an error.
        fake::reset();
        bool                  done = false;
        req::NotFound::Result got;
        req::NotFound         r;
        r.send([&](const req::NotFound::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the 404 came back");
        check(!got.success, "a 404 is not a success");
        check_eq(got.status, 404, "but the status is there");
        check(got.failure == rq::Failure::HttpStatus, "Failure::HttpStatus");
        check(got.summary().find("404") != std::string::npos, "summary() says which");
    }

    {
        // Retries, from the `retry` line.
        fake::reset();
        bool               done = false;
        req::Flaky::Result got;
        req::Flaky         r;
        r.send([&](const req::Flaky::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done, 8000), "the flaky request came back");
        check(got.success, "it worked in the end");
        check_eq(got.text, "eventually", "with the body the third attempt sent");
        check_eq(got.attempts, 3, "after three attempts");
    }

    {
        // Redirects, and turning them off.
        fake::reset();
        bool                    done = false;
        req::Redirected::Result got;
        req::Redirected         r;
        r.send([&](const req::Redirected::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the redirected request came back");
        check(got.success, "it followed them");
        check_eq(got.url, "http://fake.invalid/ok", "and ended up at /ok");

        fake::reset();
        done = false;
        req::NoRedirect::Result stayed;
        req::NoRedirect         n;
        n.send([&](const req::NoRedirect::Result& res) {
            stayed = res;
            done   = true;
        });
        check(pump_until(done), "the non-redirecting request came back");
        check_eq(stayed.status, 302, "`redirects off` keeps the 302");
        check(stayed.failure == rq::Failure::HttpStatus, "...which is not a 2xx");
    }

    {
        // A url of its own, with no base to join it to.
        fake::reset();
        bool                  done = false;
        req::Absolute::Result got;
        req::Absolute         a;
        a.send([&](const req::Absolute::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the absolute request came back");
        check(got.success, "an absolute url needs no base");
        check_eq(seen_header("X-Two-Words"), "yes", "and its header, twice mangled, arrived");
    }
}

//-----------------------------------------------------------------------------
// send_blocking()
//-----------------------------------------------------------------------------

DIL_TEST(ReqUnit, blocking)
{
    fake::reset();
    req::GetOk         r;
    req::GetOk::Result got = r.send_blocking();
    check(got.success, "blocking: it worked");
    check_eq(got.text, "hello", "blocking: the body");
    check_eq(seen_requests(), 1, "blocking: the server was asked once");

    req::Person         p;
    req::Person::Result bad = p.send_blocking();
    check(bad.failure == rq::Failure::MissingField, "blocking: a missing field fails at once");
    check_eq(seen_requests(), 1, "blocking: and never goes out");
}

//-----------------------------------------------------------------------------
// The registry: the same requests, by their ids
//-----------------------------------------------------------------------------

DIL_TEST(ReqUnit, registry)
{
    check(rq::find_request("ok") == &req::GetOk::descriptor(), "an id finds its descriptor");
    check(rq::find_request("nosuchid") == nullptr, "an id nothing declared finds nothing");

    {
        fake::reset();
        bool       done = false;
        rq::Result got;
        rq::make_request("ok", { { "X-Api-Key", "from-the-map" } }, {},
                         [&](const rq::Result& res) {
                             got  = res;
                             done = true;
                         });
        check(pump_until(done), "make_request came back");
        check(got.success, "make_request: it worked");
        check_eq(got.body, "hello", "make_request: the raw body is the payload");
        check_eq(seen_header("X-Api-Key"), "from-the-map", "make_request: a declared header");
        check_eq(seen_header("Apply-X"), "mine", "make_request: and the declared default");
    }

    {
        // A header nothing declared is sent as it stands; a param nothing
        // declared is not, because only the declaration knows where it goes.
        fake::reset();
        bool       done = false;
        rq::Result got;
        rq::make_request("ok", { { "X-Made-Up", "yes" } }, {}, [&](const rq::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the undeclared header went out");
        check(got.success, "an unknown header is not an error");
        check_eq(seen_header("X-Made-Up"), "yes", "and it reached the server as it stands");
    }

    {
        fake::reset();
        bool       done = false;
        rq::Result got;
        rq::make_request("query", {}, { { "nosuchparam", "1" } }, [&](const rq::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the unknown param came back");
        check(got.failure == rq::Failure::UnknownField, "Failure::UnknownField");
        check_eq(seen_requests(), 0, "and it never went out");
        check(got.message.find("nosuchparam") != std::string::npos, "the message names it");
    }

    {
        fake::reset();
        bool       done = false;
        rq::Result got;
        rq::make_request("query", {}, { { "q", "x" }, { "page", "not a number" } },
                         [&](const rq::Result& res) {
                             got  = res;
                             done = true;
                         });
        check(pump_until(done), "the bad value came back");
        check(got.failure == rq::Failure::BadField, "Failure::BadField");
        check_eq(seen_requests(), 0, "and it never went out");
    }

    {
        // review 2026-11-02e: an int from the map API is digits and nothing
        // else, and one too big for 64 bits is refused rather than clamped
        // to 9223372036854775807; a real takes no leading space either.
        for (const char* bad : { "99999999999999999999", "-99999999999999999999", " 5", "5 ", "+", "" })
        {
            fake::reset();
            bool       done = false;
            rq::Result got;
            rq::make_request("query", {}, { { "q", "x" }, { "page", bad } }, [&](const rq::Result& res) {
                got  = res;
                done = true;
            });
            check(pump_until(done), "a bad int came back");
            EXPECT2(got.failure == rq::Failure::BadField, std::string("page \"") + bad + "\" is a bad field");
            check_eq(seen_requests(), 0, "and it never went out");
        }
        {
            fake::reset();
            bool       done = false;
            rq::Result got;
            rq::make_request("query", {}, { { "q", "x" }, { "ratio", " 0.5" } }, [&](const rq::Result& res) {
                got  = res;
                done = true;
            });
            check(pump_until(done), "a real with a leading space came back");
            check(got.failure == rq::Failure::BadField, "ratio \" 0.5\" is a bad field");
        }
        {
            fake::reset();
            bool       done = false;
            rq::Result got;
            rq::make_request("query", {}, { { "q", "x" }, { "page", "-9223372036854775808" } },
                             [&](const rq::Result& res) {
                                 got  = res;
                                 done = true;
                             });
            check(pump_until(done), "the smallest int64 came back");
            check(got.success, "...and was taken");
            check(seen_url().find("page=-9223372036854775808") != std::string::npos,
                  "...exactly as written");
        }
    }

    {
        // A param set as a header, which is a different field entirely.
        fake::reset();
        bool       done = false;
        rq::Result got;
        rq::make_request("query", { { "q", "x" } }, { { "q", "y" } }, [&](const rq::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the mismatched kind came back");
        check(got.failure == rq::Failure::UnknownField, "a param set as a header is refused");
    }

    {
        fake::reset();
        bool       done = false;
        rq::Result got;
        rq::make_request("nosuchid", {}, {}, [&](const rq::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "an unknown id came back");
        check(got.failure == rq::Failure::NotSendable, "Failure::NotSendable");
    }

    {
        // Common declares no url, so its id is registered and unsendable.
        fake::reset();
        bool       done = false;
        rq::Result got;
        rq::make_request("common", {}, {}, [&](const rq::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the block with no url came back");
        check(got.failure == rq::Failure::NotSendable, "a block with no url cannot be sent");
        check_eq(seen_requests(), 0, "and nothing went out");
    }

    {
        // prepare_request: filled in, kept, sent later.
        fake::reset();
        rq::Prepared p = rq::prepare_request("person");
        check(p.valid(), "prepare_request found the id");
        p.set_param("Number", "9 9");
        check(p.failure() == rq::Failure::None, "and took the value");

        bool       done = false;
        rq::Result got;
        rq::make_request(p, [&](const rq::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the prepared request came back");
        check(seen_url().find("people/9%209/person") != std::string::npos,
              "the interpolation and the escaping are the same either way");

        rq::Prepared none = rq::prepare_request("nosuchid");
        check(!none.valid(), "prepare_request on an unknown id is not valid");
    }

    {
        // Blocking, by id.
        fake::reset();
        const rq::Result got = rq::make_request_blocking("ok", {}, {});
        check(got.success, "make_request_blocking worked");
        check_eq(got.body, "hello", "and brought the body");
    }
}

//-----------------------------------------------------------------------------
// The json results
//-----------------------------------------------------------------------------
//
// The mapping dilc wrote, against the documents tests/net-core/net_fake_backend.h
// serves from /json/<name> -- each of which is wrong in exactly one way, or in
// no way at all.

namespace {

// Sends one and waits for its handler, which is what every test below does.
template <class Req>
typename Req::Result fetch(Req& r)
{
    typename Req::Result out;
    bool                 done = false;
    r.send([&](const typename Req::Result& res) {
        out  = res;
        done = true;
    });
    check(pump_until(done), "a request never came back");
    return out;
}

} // namespace

DIL_TEST(ReqUnit, json_untyped)
{
    req::Raw      raw;
    const auto    res = fetch(raw);

    check(res.success, "the document arrived");
    check_eq(res.json["hello"].to_string(), "world", "a member of the document");
    check_eq(res.json["n"].to_int(), 7, "...and a number, as a number");
    check_eq(res.json["deep"]["list"][0].to_int(), 1, "nesting survives");
    check_eq(res.json["nothing"]["at"]["all"].to_string("-"), "-",
             "and reading what is not there cannot fail");
    check(!res.body.empty(), "the raw body is kept beside the mapping");
}

DIL_TEST(ReqUnit, json_object)
{
    req::GetPerson  r;
    const auto      res = fetch(r);
    const app::Person& p = res.value;

    check(res.success, "the answer mapped");
    check_eq(p.age_, 42, "int, through set_age()");
    check_eq(p.sets, 1, "...which is the setter, not the field beside it");
    check_eq(p.name, "Ada", "string, into a plain field");
    check(p.score > 1.49 && p.score < 1.51, "real");
    check(p.active, "bool");
    check_eq(p.nickname, "unset", "a `: null` member the answer does not have is left alone");
    check_eq(p.rank, 9, "...and one with a default takes it");

    // A nested object, into a class that has nothing but setters.
    check_eq(p.home.city(), "Lisbon", "a nested object, through a setter");
    check_eq(p.home.zip(), "1000-001", "...and its second member");

    check_eq((long long)p.tags.size(), 2, "a list of objects");
    check_eq(p.tags[0].name, "red", "an element's member, at a relative path");
    check_eq(p.tags[1].weight, 2, "...and the second element's");

    check_eq((long long)p.words.size(), 2, "list<string>");
    check_eq(p.words[1], "two", "...in order");

    check(res.status == 200, "the facts are the ones every result carries");
    check(res.total_ms >= 0, "...including the timings");
}

DIL_TEST(ReqUnit, json_lenient)
{
    // Everything quoted, a bool as 1, a number where a string was declared,
    // and a null where a default was.
    req::Loose  loose;
    const auto  res = fetch(loose);

    check(res.success, "a server that quotes its numbers still maps");
    check_eq(res.value.age_, 42, "\"42\" as an int");
    check_eq(res.value.name, "7", "7 as a string");
    check(res.value.score > 1.49 && res.value.score < 1.51, "\"1.5\" as a real");
    check(res.value.active, "1 as a bool");
    check_eq(res.value.rank, 9, "a null takes the default, like an absent member");
    check_eq(res.value.home.zip(), "none", "...and so does an absent one");
    check_eq((long long)res.value.tags.size(), 0, "an empty list is a list");

    // ...and what it will not: a null where nothing was declared.
    req::LooseNull nul;
    const auto     nres = fetch(nul);
    check(!nres.success, "a null for a required member is a missing member");
    check(nres.failure == rq::Failure::MissingMember, "...by that name");

    req::NoMember miss;
    const auto    mres = fetch(miss);
    check(!mres.success, "a required member that is not there fails");
    check(mres.failure == rq::Failure::MissingMember, "MissingMember");
    check(mres.message.find("age") != std::string::npos, "...and the message names it");
    check(mres.status == 200, "the answer still says what the server said");

    req::BadMember bad;
    const auto     bres = fetch(bad);
    check(!bres.success, "an object where an int was declared fails");
    check(bres.failure == rq::Failure::BadMember, "BadMember");
    check(bres.message.find("app::Person.age") != std::string::npos,
          "...and the message names the member");
    check(bres.message.find("object") != std::string::npos, "...and what was there instead");

    req::BadJson notjson;
    const auto   jres = fetch(notjson);
    check(!jres.success, "a body that is not json fails");
    check(jres.failure == rq::Failure::BadJson, "BadJson");
    check(jres.message.find("1:") != std::string::npos, "...and says where the parse stopped");

    req::NotObject notobj;
    const auto     ores = fetch(notobj);
    check(!ores.success, "a document that is a list where an object was declared fails");
    check(ores.failure == rq::Failure::BadMember, "BadMember, naming the result");

    // `discard body` with a mapping: the payload only, not a second copy.
    req::QuietPerson quiet;
    const auto       qres = fetch(quiet);
    check(qres.success, "`discard body` still maps");
    check_eq(qres.value.name, "Ada", "...into the same object");
    check(qres.body.empty(), "...and the raw body is not kept");
}

DIL_TEST(ReqUnit, json_owned)
{
    req::GetHello r;
    const auto    res = fetch(r);

    check(res.success, "a `type \"Hello\"` result maps");
    check_eq(res.value.hello, "world", "a member of the struct dilc wrote");
    check_eq(res.value.n, 7, "...and another");
    check_eq((long long)res.value.deep.list.size(), 3, "a struct inside the struct");
    check_eq(res.value.deep.list[2], "3", "...whose numbers read as strings");
}

// review 2026-11-08: int defaults at the ends of int64 keep every digit, and
// INT64_MIN is a member default the generated struct compiles with.
// A quoted number is the whole of its text, in range: strtoll took a leading
// blank and pinned what is too big to the end of the range as a good value.
DIL_TEST(ReqUnit, quoted_number_is_whole_and_in_range)
{
    namespace jmap = ::dil::net::req::map;
    int64_t out = 0;
    {
        jmap::Ctx ctx;
        check(jmap::as_int(::dil::json::Value("42"), "x", out, ctx) && out == 42, "\"42\" is 42");
    }
    {
        jmap::Ctx ctx;
        check(!jmap::as_int(::dil::json::Value("99999999999999999999"), "x", out, ctx), "past int64 is refused");
    }
    {
        jmap::Ctx ctx;
        check(!jmap::as_int(::dil::json::Value(" 7"), "x", out, ctx), "a leading blank is refused");
    }
    {
        double    r = 0;
        jmap::Ctx ctx;
        check(!jmap::as_real(::dil::json::Value(" 1.5"), "x", r, ctx), "a leading blank before a real too");
    }
}

DIL_TEST(ReqUnit, int_edges)
{
    const rq::RequestDesc& d = req::IntEdges::descriptor();
    const rq::Bag          bag(&d);
    const int              hi = bag.index_of("hi"), lo = bag.index_of("lo"), odd = bag.index_of("odd");
    check(hi >= 0 && lo >= 0 && odd >= 0, "the three int fields are there");
    if (hi < 0 || lo < 0 || odd < 0)
        return;
    check_eq(d.fields[hi].def, "9223372036854775807", "INT64_MAX is a default");
    check_eq(d.fields[lo].def, "-9223372036854775808", "INT64_MIN is a default");
    check_eq(d.fields[odd].def, "9007199254740993", "2^53 + 1 keeps its last digit");
    const req::IntEdges::Result r;
    check(r.value.hi == INT64_MAX, "a member's INT64_MAX default");
    check(r.value.lo == INT64_MIN, "a member's INT64_MIN default");
}

DIL_TEST(ReqUnit, json_array)
{
    req::ListPeople list;
    const auto      res = fetch(list);

    check(res.success, "the rows arrived");
    check_eq((long long)res.rows.size(), 2, "two of them");
    check_eq(res.rows[0].id, "a", "the first row's key");
    check_eq(res.rows[1].name, "Bob", "the second row's name");
    check_eq(res.rows[1].age, 40, "...and its number");

    req::NoArray none;
    const auto   nres = fetch(none);
    check(!nres.success, "an array that is not where the path says fails");
    check(nres.failure == rq::Failure::MissingMember, "MissingMember, naming the path");
    check(nres.message.find("/people") != std::string::npos, "...and the path is in it");

    req::BadRow badrow;
    const auto  bres = fetch(badrow);
    check(!bres.success, "one row that will not map fails the answer");
    check(bres.failure == rq::Failure::MissingMember, "...as a missing member");
    check_eq((long long)bres.rows.size(), 0, "and half a list is not handed over");
}

DIL_TEST(ReqUnit, json_model)
{
    app::contacts() = app::Contacts();

    req::FillContacts fill;
    const auto        fres = fetch(fill);

    check(fres.success, "the rows reached the model");
    check_eq(fres.row_count, 2, "...and the result says how many");
    check_eq((long long)app::contacts().rows.size(), 2, "the model holds them");
    check_eq(app::contacts().rows[0].name, "Ann", "in the answer's order");
    check_eq(app::contacts().log, "assign;", "with no key, every row is replaced");

    // The same model, a different answer: one row gone, one kept, one new.
    app::contacts().log.clear();

    req::MergeContacts merge;
    const auto         mres = fetch(merge);

    check(mres.success, "the merge ran");
    check_eq((long long)app::contacts().rows.size(), 2, "two rows after it");
    check_eq(app::contacts().rows[0].id, "b", "the row that survived is first");
    check_eq(app::contacts().rows[0].name, "Bobby", "...and was updated in place");
    check_eq(app::contacts().rows[1].id, "c", "the new one is second");
    check_eq(app::contacts().log, "move 1->0;set 0;insert 1;remove 2,1;",
             "a key merges rather than replacing");
}

namespace {

// A key with == and no <: merge_model() looks for it along the model.
struct PlainKey
{
    std::string s;
    bool operator==(const PlainKey& o) const { return s == o.s; }
};

} // namespace

// merge_model() finds a row by its key's index (a key with <) or by looking
// along the model (one without): the same moves, sets, inserts and removals
// either way, over reorderings, duplicates, gains and losses (review
// 2026-11-08: the index made it O(n log n), from O(n * m)).
DIL_TEST(ReqUnit, merge_model_index_matches_scan)
{
    unsigned seed = 12345u;
    auto next = [&]() { seed = seed * 1103515245u + 12345u; return (int)((seed >> 16) & 0x7fff); };
    for (int round = 0; round < 300; ++round)
    {
        app::Contacts a, b;
        const int old = next() % 12, fresh = next() % 12;
        for (int i = 0; i < old; ++i)
        {
            app::Contact c;
            c.id   = std::string(1, (char)('a' + next() % 8));
            c.name = "old" + std::to_string(i);
            a.rows.push_back(c);
        }
        b.rows = a.rows;
        std::vector<app::Contact> answer;
        for (int i = 0; i < fresh; ++i)
        {
            app::Contact c;
            c.id   = std::string(1, (char)('a' + next() % 8));
            c.name = "new" + std::to_string(i);
            answer.push_back(c);
        }
        std::vector<app::Contact> copy = answer;
        dil::net::req::merge_model(a, std::move(answer), [](const app::Contact& c) { return c.id; });
        dil::net::req::merge_model(b, std::move(copy), [](const app::Contact& c) { return PlainKey{ c.id }; });
        EXPECT2(a.log == b.log, "round " + std::to_string(round) + ": the same steps: " + a.log + " / " + b.log);
        EXPECT2((int)a.rows.size() == fresh, "round " + std::to_string(round) + ": the answer's rows");
        bool same = a.rows.size() == b.rows.size();
        for (size_t i = 0; same && i < a.rows.size(); ++i)
            same = a.rows[i].id == b.rows[i].id && a.rows[i].name == b.rows[i].name;
        EXPECT2(same, "round " + std::to_string(round) + ": the same rows");
        if (a.log != b.log || !same)
            break;
    }
}

DIL_TEST(ReqUnit, json_into_and_blocking)
{
    // An object the app already holds: what the answer does not name is left
    // exactly as it was.
    app::Person mine;
    mine.nickname = "kept";
    mine.name     = "was here";

    bool done = false;
    req::GetPerson r;
    req::GetPerson::Result out;
    r.send_into(mine, [&](const req::GetPerson::Result& res) {
        out  = res;
        done = true;
    });
    check(pump_until(done), "send_into came back");
    check(out.success, "...having mapped");
    check_eq(mine.age_, 42, "the app's own object was filled");
    check_eq(mine.name, "Ada", "...member by member");
    check_eq(mine.nickname, "kept", "and what the answer does not name is untouched");
    check_eq(out.value.age_, 0, "Result::value stays empty: the object is where it went");

    // Blocking, on this thread.
    req::GetPerson b;
    const req::GetPerson::Result br = b.send_blocking();
    check(br.success, "send_blocking mapped too");
    check_eq(br.value.name, "Ada", "...into its own Result");

    req::ListPeople lb;
    const req::ListPeople::Result lr = lb.send_blocking();
    check_eq((long long)lr.rows.size(), 2, "and so did a blocking array");

    // The id-keyed API knows the block, and hands back the raw body: only the
    // generated class knows a shape to map into.
    bool       rdone = false;
    rq::Result rres;
    rq::make_request("getperson", net::Fields(), net::Fields(), [&](const rq::Result& res) {
        rres  = res;
        rdone = true;
    });
    check(pump_until(rdone), "make_request found the mapped block by its id");
    check(rres.success, "...and sent it");
    check(rres.body.find("\"age\":42") != std::string::npos, "...giving back the body itself");
}

//-----------------------------------------------------------------------------
// The bodies
//-----------------------------------------------------------------------------
//
// Every one of these goes to /echo, which sends back exactly what it was
// given, so what the block built is readable twice over: in the answer, and in
// what fake::seen() recorded.

namespace {

// A directory of this test's own, under the platform's temp, made once.
std::string work_dir()
{
    static std::string dir;
    if (!dir.empty())
        return dir;

    const char* tmp = getenv("TEMP");
    if (!tmp || !*tmp)
        tmp = getenv("TMPDIR");
    if (!tmp || !*tmp)
#if defined(_WIN32)
        tmp = ".";
#else
        tmp = "/tmp";   // not ".": a value's leading dot segment becomes "_" (files())
#endif

    dir = std::string(tmp) + "/dil-req-unit-dtest";
#if defined(_WIN32)
    _mkdir(dir.c_str());
#else
    mkdir(dir.c_str(), 0775);
#endif
    return dir;
}

std::string write_file(const char* name, const std::string& bytes)
{
    const std::string path = work_dir() + "/" + name;
    if (FILE* f = fopen(path.c_str(), "wb"))
    {
        if (!bytes.empty())
            fwrite(bytes.data(), 1, bytes.size(), f);
        fclose(f);
    }
    return path;
}

long long file_size(const std::string& path)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return -1;
    fseek(f, 0, SEEK_END);
    const long long n = ftell(f);
    fclose(f);
    return n;
}

bool contains(const std::string& haystack, const char* needle)
{
    return haystack.find(needle) != std::string::npos;
}

} // namespace

DIL_TEST(ReqUnit, bodies)
{
    //-- body json --------------------------------------------------------

    {
        req::PostJson r;
        r.set_name("Ann");

        bool done = false;
        req::PostJson::Result got;
        r.send([&](const req::PostJson::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the json body went out");
        check(got.success, "...and came back");

        // The fields are walked in the descriptor's order, which is sorted by
        // name -- so the document reads age, name, ok, size, tag.
        check_eq(got.text,
                 "{\"age\":7,\"name\":\"Ann\",\"ok\":true,\"size\":1.5,"
                 "\"tag\":[\"red\",\"green\"]}",
                 "`body json` writes the post params as one document");
        check_eq(seen_header("Content-Type"), "application/json", "...as application/json");
    }

    //-- body raw ---------------------------------------------------------

    {
        req::PostRaw r;
        r.set_Number("42");

        bool done = false;
        req::PostRaw::Result got;
        r.send([&](const req::PostRaw::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the raw body went out");
        check_eq(got.text, "hello 42", "`body raw` is the block's text, interpolated");
        check_eq(seen_header("Content-Type"), "text/plain; charset=utf-8",
                 "...with the type the block stated");
    }

    {
        req::PostRawPlain r;
        bool              done = false;
        req::PostRawPlain::Result got;
        r.send([&](const req::PostRawPlain::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the untyped raw body went out");
        check_eq(got.text, "plain", "...and is what the block wrote");
        check_eq(seen_header("Content-Type"), "text/plain; charset=utf-8",
                 "...with text/plain by default");
    }

    //-- body file --------------------------------------------------------

    {
        const std::string path = write_file("upload.txt", "the file's own bytes");

        req::PostFile r;
        r.set_Path(path);

        bool done = false;
        req::PostFile::Result got;
        r.send([&](const req::PostFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the file body went out");
        check_eq(got.text, "the file's own bytes", "`body file` sends the file as it is read");
        check_eq(seen_header("Content-Type"), "text/plain; charset=utf-8",
                 "...with the content type guessed from the extension");
    }

    {
        // A path that is not there fails before anything goes on the wire.
        const int before = seen_requests();

        req::PostFile r;
        r.set_Path(work_dir() + "/there-is-no-such-file.bin");

        bool done = false;
        req::PostFile::Result got;
        r.send([&](const req::PostFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a missing body file still calls the handler");
        check(!got.success, "...and it failed");
        check(got.failure == rq::Failure::FileWrite, "...with Failure::FileWrite");
        check(contains(got.message, "not there"), "...saying the file is not there");
        check_eq(seen_requests(), before, "...having sent nothing");
    }

    //-- body multipart ---------------------------------------------------

    {
        const std::string photo = write_file("photo.png", "\x89PNG-not-really");

        req::PostMultipart r;
        r.set_photo(photo);

        bool done = false;
        req::PostMultipart::Result got;
        r.send([&](const req::PostMultipart::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the multipart body went out");
        check(got.success, "...and came back");

        const std::string ct = seen_header("Content-Type");
        check(ct.compare(0, 30, "multipart/form-data; boundary=") == 0,
              "...as multipart/form-data with a boundary");

        check(contains(got.text, "name=\"note\""), "a post param is a form part");
        check(contains(got.text, "from DIL"), "...carrying its value");
        check(contains(got.text, "name=\"photo\""), "a file field is a file part");
        check(contains(got.text, "filename=\"photo.png\""), "...named after the file");
        check(contains(got.text, "Content-Type: image/png"), "...with the type the .req stated");
        check(contains(got.text, "PNG-not-really"), "...and the file's own bytes");
    }

    {
        req::PostMultipart r;
        r.set_photo(work_dir() + "/no-photo-here.png");

        bool done = false;
        req::PostMultipart::Result got;
        r.send([&](const req::PostMultipart::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a missing file part calls the handler");
        check(got.failure == rq::Failure::FileWrite, "...with Failure::FileWrite");
        check(contains(got.message, "photo"), "...naming the field");
    }

    //-- a verb that is not POST ------------------------------------------

    {
        req::PutRaw r;
        bool        done = false;
        req::PutRaw::Result got;
        r.send([&](const req::PutRaw::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a PUT with a body went out");
        check_eq(got.text, "put me", "...and carried it");

        fake::Seen&                 sn = fake::seen();
        std::lock_guard<std::mutex> lock(sn.m);
        check(sn.method == Method::Put, "...as a PUT");
    }

    //-- build(), for a caller that wants the Request itself ---------------

    {
        req::PostJson  r;
        r.set_name("x");
        const Request  built = r.build();
        check_eq(built.headers.value("Content-Type"), "application/json",
                 "build() forms the body too");
        check(contains(built.body, "\"name\":\"x\""), "...with what was set in it");
    }
}

//-----------------------------------------------------------------------------
// The file results
//-----------------------------------------------------------------------------

DIL_TEST(ReqUnit, files)
{
    const std::string dir = work_dir() + "/out";

    {
        req::GetFile r;
        r.set_Dir(dir);

        bool done = false;
        req::GetFile::Result got;
        r.send([&](const req::GetFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "the file result came back");
        check(got.success, "...having worked");
        check_eq(got.filename, "getfile-answer.bin", "the name is the template, interpolated");
        check_eq(got.path, (dir + "/getfile-answer.bin").c_str(),
                 "...under the directory it named");
        check_eq(file_size(got.path), 4096, "...and the bytes are on disk");
        check(got.body.empty(), "a file result never holds the body in memory");
        check_eq(got.received, 4096, "...but it says how much went past");
    }

    {
        // The directory is made if it is not there: two levels of it.
        const std::string deep = dir + "/a/b";
        req::GetFile      r;
        r.set_Dir(deep);

        bool done = false;
        req::GetFile::Result got;
        r.send([&](const req::GetFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a file result under a directory that did not exist");
        check(got.success, "...made it");
        check_eq(file_size(deep + "/getfile-answer.bin"), 4096, "...and wrote the file there");
    }

    {
        // A value going into a *name* loses its path separators: a field names
        // a file, never a directory.
        req::NamedFile r;
        r.set_Dir(dir);
        r.set_Leaf("a/b:c");

        bool done = false;
        req::NamedFile::Result got;
        r.send([&](const req::NamedFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a name made of a value came back");
        check_eq(got.filename, "a_b_c.bin", "...with its separators turned into underscores");
        check_eq(file_size(got.path), 64, "...and the file is where the name says");
    }

    {
        // review 2026-11-02e: a value that is "." or ".." -- alone, or two
        // values together -- has no separator to lose and still climbed out
        // of the directory the template named. Its dots become '_'; dots a
        // value shares a segment with ("..x") and the template's own stay.
        struct Case
        {
            const char *a, *b, *leaf, *want;
        };
        const Case cases[] = {
            { "..", "", "x.bin", "/__/x.bin" },
            { ".", ".", "x.bin", "/__/x.bin" },
            { "..", "x", "y.bin", "/..x/y.bin" },
            { "sub", "", "..", "/sub/__" },
            { "sub", "", ".", "/sub/_" },
        };
        for (const Case& c : cases)
        {
            req::DotFile r;
            r.set_Dir(dir);
            r.set_A(c.a);
            r.set_B(c.b);
            r.set_Leaf(c.leaf);
            bool                 done = false;
            req::DotFile::Result got;
            r.send([&](const req::DotFile::Result& res) {
                got  = res;
                done = true;
            });
            check(pump_until(done), "a dotted file result came back");
            check(got.success, "...having worked");
            check_eq(got.path, (dir + c.want).c_str(), "the dots a value made are no directory step");
        }
    }

    {
        // {cache} with nothing called: the platform is asked once.
        check(!rq::dirs().cache.empty(), "the platform named a cache directory");

        req::CacheFile r;
        bool           done = false;
        req::CacheFile::Result got;
        r.send([&](const req::CacheFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a {cache} file result came back");
        check(got.success, "...having worked");
        check(got.path.compare(0, rq::dirs().cache.size(), rq::dirs().cache) == 0,
              "...under the platform's own cache directory");
        check_eq(file_size(got.path), 1024, "...with the bytes in it");
        remove(got.path.c_str());
    }

    {
        // A directory that cannot be made, because a file is in the way.
        const std::string blocker = write_file("blocker", "not a directory");

        req::BadDir r;
        r.set_Dir(blocker + "/under-a-file");

        const int before = seen_requests();
        bool      done   = false;
        req::BadDir::Result got;
        r.send([&](const req::BadDir::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a directory that cannot be made calls the handler");
        check(!got.success, "...and it failed");
        check(got.failure == rq::Failure::FileWrite, "...with Failure::FileWrite");
        check_eq(seen_requests(), before, "...before anything went on the wire");
    }

    {
        // A 404 writes nothing, and says what the server said rather than
        // blaming the disk.
        req::MissingFile r;
        r.set_Dir(dir);

        bool done = false;
        req::MissingFile::Result got;
        r.send([&](const req::MissingFile::Result& res) {
            got  = res;
            done = true;
        });
        check(pump_until(done), "a 404 to a file result came back");
        check(!got.success, "...and it failed");
        check(got.failure == rq::Failure::HttpStatus, "...as an http status, not a write");
        check_eq(got.status, 404, "...saying which");
        check(got.path.empty(), "...and nothing was written");
        check_eq(file_size(dir + "/never.bin"), -1, "...not even a part of a file");
    }

    {
        // Blocking, on this thread, with the same result.
        req::GetFile r;
        r.set_Dir(dir);
        r.set_Name("blocking.bin");

        const req::GetFile::Result got = r.send_blocking();
        check(got.success, "send_blocking() wrote the file");
        check_eq(got.filename, "getfile-blocking.bin", "...under the name it was given");
        check_eq(file_size(got.path), 4096, "...with the bytes in it");
    }
}

//-----------------------------------------------------------------------------
// Progress
//-----------------------------------------------------------------------------

namespace {

// A stand-in for a DIL screen: it declares set_progress() and set_received()
// and no set_sent() or set_attempt(), which is what proves the adaptor writes
// only what a screen actually has.
struct FakeScreen
{
    float progress = -2.0f;
    float received = -1.0f;
    int   writes   = 0;

    void set_progress(float v)
    {
        progress = v;
        ++writes;
    }
    void set_received(float v) { received = v; }
};

} // namespace

DIL_TEST(ReqUnit, progress)
{
    {
        req::GetBytes r;

        int   calls = 0;
        float last  = -2.0f;
        bool  done  = false;

        r.send(
            [&](const req::GetBytes::Result&) { done = true; },
            [&](const net::Progress& p) {
                ++calls;
                last = p.fraction();
            });
        check(pump_until(done), "a request with a progress handler came back");
        check(calls > 0, "...and the progress handler ran");
        check(last >= 0.0f && last <= 1.0f, "...with a fraction between 0 and 1");
    }

    {
        // ...and the same, onto a screen's properties, which is the one line a
        // .dil-backed app writes.
        FakeScreen screen;

        req::GetBytes r;
        bool          done = false;
        r.send([&](const req::GetBytes::Result&) { done = true; },
               rq::progress_into(&screen));
        check(pump_until(done), "progress_into() delivered");
        check(screen.writes > 0, "...writing the screen's progress property");
        check(screen.received > 0.0f, "...and the one for bytes received");
        check(screen.progress >= 0.0f && screen.progress <= 1.0f,
              "...with a fraction the screen can bind a bar to");
    }

    {
        // An upload's progress: the file body is the half that moves first.
        const std::string path = write_file("big-upload.bin", std::string(200000, 'u'));

        req::PostFile r;
        r.set_Path(path);

        long long most = 0;
        bool      done = false;
        r.send([&](const req::PostFile::Result&) { done = true; },
               [&](const net::Progress& p) {
                   if (p.sent > most)
                       most = p.sent;
               });
        check(pump_until(done), "the upload came back");
        check_eq(most, 200000, "...and progress saw every byte of it go");
    }
}

//-----------------------------------------------------------------------------
// The pieces the rest leans on
//-----------------------------------------------------------------------------

DIL_TEST(ReqUnit, bits)
{
    check_eq(rq::failure_name(rq::Failure::Timeout), "timeout", "failure_name");
    check(rq::failure_of(Error::Timeout) == rq::Failure::Timeout, "failure_of folds an Error");
    check(rq::failure_of(Error::None) == rq::Failure::None, "...and None stays None");
    check_eq(rq::field_type_name(rq::FieldType::StringList), "list<string>", "field_type_name");

    rq::Outcome o;
    o.failure = rq::Failure::Timeout;
    o.message = "took too long";
    check(o.summary().find("timeout") != std::string::npos, "summary() names the failure");
    check(o.summary().find("took too long") != std::string::npos, "...and says what happened");

    // Where {cache}, {files} and {external} point.
    rq::Dirs d;
    d.cache = "/tmp/cache";
    rq::set_dirs(d);
    check_eq(rq::dirs().cache, "/tmp/cache", "set_dirs");

    // receiving_ms, the one thing dil::net grew for this: the answering half
    // on its own. The fake backend sends 10 MB in 4 KB blocks, so there is
    // measurably more than one of them.
    // The other thing dil::net grew for this: a transform between the answer
    // landing and the completion being queued. Off the frame thread is the
    // whole point of it, so that is what is checked.
    {
        Request          r(Method::Get, "http://fake.invalid/ok");
        r.tls.allow_cleartext = true;

        std::thread::id worker;
        bool            ran = false, done = false;
        r.on_worker = [&](Response& res) {
            worker = std::this_thread::get_id();
            ran    = true;
            res.body += " and then some";
        };

        std::string saw;
        dil::net::send(r, [&](const Response& res) {
            saw  = res.body;
            done = true;
        });
        check(pump_until(done), "the request came back");
        check(ran, "the worker step ran");
        check(worker != std::this_thread::get_id(), "...on the worker, not on this thread");
        check_eq(saw, "hello and then some", "...and what it left is what the handler saw");
    }

    Request big(Method::Get, "http://fake.invalid/big/10000000");
    big.tls.allow_cleartext = true;
    const Response res      = dil::net::send(big);
    check(res.ok(), "the big body arrived");
    check(res.receiving_ms > 0.0, "receiving_ms is the time the body itself took");
    check(res.receiving_ms <= res.elapsed_ms + 1.0, "...and it is part of elapsed_ms");
}
