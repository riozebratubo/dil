// dilc review pass 2, 2026-10-18: the runtime half of the .req fixes, probed
// on the host. Compiles dil_net_req.cpp (and the dil_net pieces build() leans
// on) into a little exe and checks, without any network:
//
//   r4   a {hole} that falls back to a field's default interpolates it one
//        level (and a default that names itself cannot loop),
//   r2   a bound header or auth value with a CR or LF fails as BadField,
//   #7   a field hole in a `result file` DIRECTORY loses its path separators,
//   #11  NaN/Inf reals: JS spellings in text, null in a json body.
//
// Built by build\p2fix-req\build-probe.bat.

#include "dil/net/dil_net_req.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

using namespace dil::net;
using namespace dil::net::req;
namespace rqd = dil::net::req::detail;

// dil_net_req_dirs.cpp is not linked; set_dirs() below means it is never asked.
namespace dil { namespace net { namespace req { namespace detail {
bool platform_dirs(Dirs&) { return false; }
}}}}

// The host pieces a real app's runtime provides. Nothing here sends, so the
// transport stub is never reached.
namespace dil {
void wake_host() {}
void add_frame_task_hook(void (*)()) {}
namespace net { namespace backend {
void log(const char* text) { fprintf(stderr, "%s\n", text); }
bool log_enabled() { return false; }
void perform(const Request&, Response&, Transfer&) {}
}} // namespace net::backend
} // namespace dil

static int failures = 0;

static void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        ++failures;
}

//-----------------------------------------------------------------------------

// The fields, sorted by name as the generated tables are ("X-Greet" < "greet"
// < "name" < "r" < "selfref" < "tok" by strcmp).
static const FieldDesc kFields[] = {
    //  name       def             list  n  type               place          req    omit   ctype raw
    { "X-Greet",  "{greet}",       0, 0, FieldType::String, Place::Header, false, false, "",  false },
    { "greet",    "hello-{name}",  0, 0, FieldType::String, Place::Interp, false, false, "",  false },
    { "name",     "World",         0, 0, FieldType::String, Place::Interp, false, false, "",  false },
    { "r",        nullptr,         0, 0, FieldType::Real,   Place::Query,  false, true,  "",  false },
    { "selfref",  "{selfref}",     0, 0, FieldType::String, Place::Interp, false, false, "",  false },
    { "tok",      nullptr,         0, 0, FieldType::String, Place::Interp, false, true,  "",  false },
};

static RequestDesc desc(const char* url)
{
    RequestDesc d = {};
    d.id     = "probe";
    d.name   = "Probe";
    d.file   = "req_runtime_probe.cpp";
    d.line   = 1;
    d.method = Method::Get;
    d.base   = "";
    d.url    = url;
    d.fields      = kFields;
    d.field_count = sizeof(kFields) / sizeof(kFields[0]);
    d.read_timeout_ms   = 1000;
    d.connect_timeout_ms = 1000;
    d.retry_attempts  = 1;
    d.max_redirects   = 5;
    d.follow_redirects = true;
    d.proxy  = "";
    d.agent  = "";
    d.auth   = AuthKind::None;
    d.auth_a = "";
    d.auth_b = "";
    d.tls_ca_pem = "";
    d.body      = BodyKind::Form;
    d.body_text = "";
    d.body_type = "";
    d.result    = ResultKind::None;
    d.file_dir  = "";
    d.file_name = "";
    return d;
}

static bool has(const std::string& s, const char* what)
{
    return s.find(what) != std::string::npos;
}

int main()
{
    //-- r4: a url {hole}'s default interpolates one level ---------------------

    {
        RequestDesc d = desc("https://x.example/{greet}");
        Bag         b(&d);
        Request     r;
        Failure     why = Failure::None;
        std::string msg;
        const bool  ok = build(d, b, r, why, msg);
        check(ok, "r4: url {greet} builds");
        check(r.url == "https://x.example/hello-World",
              "r4: {greet} default resolved {name} one level");
        if (r.url != "https://x.example/hello-World")
            printf("     got: %s\n", r.url.c_str());

        // ...and the header that interpolates the same field agrees.
        const std::string* xg = r.headers.find("X-Greet");
        check(xg && *xg == "hello-World", "r4: header {greet} agrees with the url hole");
        if (xg && *xg != "hello-World")
            printf("     got: %s\n", xg->c_str());
    }

    // A default that names itself resolves to its own text, once: no loop.
    {
        RequestDesc d = desc("https://x.example/{selfref}");
        Bag         b(&d);
        Request     r;
        Failure     why = Failure::None;
        std::string msg;
        const bool  ok = build(d, b, r, why, msg);
        check(ok && has(r.url, "%7Bselfref%7D"),
              "r4: a self-naming default ends as its own text");
    }

    // A value the caller SET is still used exactly as set, not re-interpolated.
    {
        RequestDesc d = desc("https://x.example/{greet}");
        Bag         b(&d);
        b.put(1, "{name}-as-set");   // index 1 = greet
        Request     r;
        Failure     why = Failure::None;
        std::string msg;
        build(d, b, r, why, msg);
        check(has(r.url, "%7Bname%7D-as-set"), "r4: a set value stays verbatim");
    }

    //-- r2: bound header / auth values with CR or LF fail as BadField ---------

    {
        RequestDesc d = desc("https://x.example/a");
        Bag         b(&d);
        b.put(0, "ok\r\nX-Evil: injected");   // index 0 = X-Greet, a header
        Request     r;
        Failure     why = Failure::None;
        std::string msg;
        const bool  ok = build(d, b, r, why, msg);
        check(!ok && why == Failure::BadField && has(msg, "CR or LF"),
              "r2: a bound header value with CRLF fails as a bad field");
    }

    {
        RequestDesc d = desc("https://x.example/a");
        d.auth   = AuthKind::Bearer;
        d.auth_a = "{tok}";
        Bag         b(&d);
        b.put(5, "tok\r\nX-Evil2: boo");   // index 5 = tok
        Request     r;
        Failure     why = Failure::None;
        std::string msg;
        const bool  ok = build(d, b, r, why, msg);
        check(!ok && why == Failure::BadField && has(msg, "CR or LF"),
              "r2: a bound bearer token with CRLF fails as a bad field");
    }

    //-- #7: a field hole in a file result's DIRECTORY cannot add directories --

    {
        Dirs dirs;
        dirs.cache = "build/p2fix-req/probe-cache";
        set_dirs(dirs);

        RequestDesc d = desc("https://x.example/a");
        d.result    = ResultKind::File;
        d.file_dir  = "{cache}/sub/{name}";
        d.file_name = "{name}.bin";
        Bag         b(&d);
        b.put(2, "../evil");   // index 2 = name
        Request     r;
        Failure     why = Failure::None;
        std::string msg;
        const bool  ok = build(d, b, r, why, msg);
        check(ok, "fix7: the file result builds");
        check(!has(r.download_to, "../evil") && has(r.download_to, ".._evil"),
              "fix7: a directory hole loses its path separators");
        if (!r.download_to.empty())
            printf("     download_to: %s\n", r.download_to.c_str());
        check(has(r.download_to, "probe-cache/sub"),
              "fix7: the {cache} builtin stays a directory");
    }

    //-- #11: NaN and the infinities --------------------------------------------

    check(rqd::text_of((double)NAN) == "NaN", "fix11: text_of(NaN) is NaN");
    check(rqd::text_of((double)INFINITY) == "Infinity", "fix11: text_of(inf)");
    check(rqd::text_of(-(double)INFINITY) == "-Infinity", "fix11: text_of(-inf)");
    check(rqd::text_of(1.5) == "1.5", "fix11: a finite real is untouched");

    {
        // A query parameter renders the JS spelling...
        RequestDesc d = desc("https://x.example/a");
        Bag         b(&d);
        b.put(3, rqd::text_of((double)INFINITY));   // index 3 = r, a query param
        Request     r;
        Failure     why = Failure::None;
        std::string msg;
        build(d, b, r, why, msg);
        check(has(r.url, "r=Infinity"), "fix11: a query real renders Infinity");
    }

    {
        // ...and a json body writes null.
        static const FieldDesc kPost[] = {
            { "r", nullptr, 0, 0, FieldType::Real, Place::Post, false, true, "", false },
        };
        RequestDesc d = desc("https://x.example/a");
        d.method      = Method::Post;
        d.body        = BodyKind::Json;
        d.fields      = kPost;
        d.field_count = 1;
        Bag         b(&d);
        b.put(0, rqd::text_of((double)NAN));
        Request     r;
        Failure     why = Failure::None;
        std::string msg;
        build(d, b, r, why, msg);
        check(r.body == "{\"r\":null}", "fix11: a json body writes null for NaN");
        if (r.body != "{\"r\":null}")
            printf("     body: %s\n", r.body.c_str());
    }

    //-- r2, the map API: an UNDECLARED header skips the Bag, but not the belt --

    {
        RequestDesc d = desc("https://x.example/a");
        Prepared    p(&d);
        p.set_header("X-Any", "a\r\nb");
        check(p.failure() == Failure::BadField && has(p.message(), "CR or LF"),
              "r2: an undeclared header with CRLF fails in Prepared::set_header");
    }

    printf("%s (%d failures)\n", failures ? "PROBE FAILED" : "probe passed", failures);
    return failures ? 1 : 0;
}
