// Cookie jars of the app's own, and the public suffix list.
//
//   .\tests\net-http\cookies-test.ps1
//
// The list is checked against its own project's test vectors
// (tests/net-http/psl_test_vectors_ascii.txt, written by gen-psl.py from
// tests/test_psl.txt), and the jars against the fake backend in
// net2_harness.h: two jars side by side, a request with no jar still using the
// process's, a Client's jar reaching its requests, persistence under a key of
// the jar's own, and Domain= on a public suffix refused.

#include "dil/net/dil_net.h"
#include "dil/runtime/dil_settings.h"

#include "dil/test/dil_test.h"

#include "net2_harness.h"

#include <stdio.h>
#include <time.h>

#include <fstream>

using namespace dil::net;

namespace {

// The server: /set?<Set-Cookie line> sets that cookie, /seen answers 200.
void routes()
{
    fake2::reset();
    fake2::on("/set", [](const Request& r, Response& out) {
        Url u;
        Url::parse(r.url, u);
        out.status = 200;
        out.headers.add("Set-Cookie", percent_decode(u.query));
    });
    fake2::on("/seen", [](const Request&, Response& out) { out.status = 200; });
}

std::string cookie_sent()
{
    return fake2::last().headers.value("Cookie");
}

Request get_req(const std::string& url, std::shared_ptr<cookies::Jar> jar = nullptr)
{
    Request r(Method::Get, url);
    r.cookie_jar = std::move(jar);
    return r;
}

std::string set_url(const std::string& host, const std::string& line)
{
    return "https://" + host + "/set?" + percent_encode(line);
}

} // namespace

//-----------------------------------------------------------------------------
// The public suffix list
//-----------------------------------------------------------------------------

DIL_TEST(Psl, project_test_vectors)
{
    std::ifstream f("tests/net-http/psl_test_vectors_ascii.txt");
    VERIFY2(f.good(), "run from the repository root; the vectors are in tests/net-http");
    std::string domain, want;
    int         n = 0;
    while (f >> domain >> want)
    {
        ++n;
        const std::string got = cookies::registrable_domain(domain);
        const std::string exp = want == "null" ? std::string() : want;
        EXPECT2(got == exp, domain + " -> '" + got + "', the list's tests say '" + exp + "'");
    }
    EXPECT(n > 70);
}

DIL_TEST(Psl, suffixes)
{
    COMPARE(cookies::public_suffix("www.example.co.uk"), std::string("co.uk"));
    COMPARE(cookies::registrable_domain("www.example.co.uk"), std::string("example.co.uk"));
    VERIFY(cookies::is_public_suffix("co.uk"));
    VERIFY(cookies::is_public_suffix("github.io"));        // PRIVATE section too
    VERIFY(cookies::is_public_suffix("COM."));             // case and a trailing dot
    VERIFY(!cookies::is_public_suffix("example.com"));
    VERIFY(!cookies::is_public_suffix("user.github.io"));
    VERIFY(cookies::is_public_suffix("anything.ck"));       // *.ck
    VERIFY(!cookies::is_public_suffix("www.ck"));           // !www.ck
    COMPARE(cookies::registrable_domain("www.ck"), std::string("www.ck"));
    COMPARE(cookies::public_suffix("host.nosuchtld"), std::string("nosuchtld"));   // "*"
    COMPARE(cookies::public_suffix(".bad"), std::string());
    COMPARE(cookies::public_suffix("a..b"), std::string());
}

//-----------------------------------------------------------------------------
// Jars
//-----------------------------------------------------------------------------

DIL_TEST(Cookies, public_suffix_domain_refused)
{
    routes();
    auto jar = cookies::Jar::make();
    fake2::fetch(get_req(set_url("shop.example.co.uk", "a=1; Domain=co.uk"), jar));
    COMPARE(jar->count(), (size_t)0);   // would have gone to every *.co.uk

    fake2::fetch(get_req(set_url("me.github.io", "b=1; Domain=github.io"), jar));
    COMPARE(jar->count(), (size_t)0);

    fake2::fetch(get_req(set_url("shop.example.co.uk", "c=1; Domain=example.co.uk"), jar));
    COMPARE(jar->count(), (size_t)1);   // a registrable domain is fine
    fake2::fetch(get_req("https://other.example.co.uk/seen", jar));
    COMPARE(cookie_sent(), std::string("c=1"));

    // Domain= naming the host itself, when the host is a suffix: kept, but
    // host-only.
    fake2::fetch(get_req(set_url("github.io", "d=1; Domain=github.io"), jar));
    std::vector<cookies::Cookie> all = jar->all();
    bool found = false;
    for (const cookies::Cookie& c : all)
        if (c.name == "d")
        {
            found = true;
            VERIFY(c.host_only);
        }
    VERIFY(found);
}

// The expiry a jar gave the one cookie called `name`; -1 when it holds none.
static int64_t expiry_of(cookies::Jar& jar, const char* name)
{
    for (const cookies::Cookie& c : jar.all())
        if (c.name == name)
            return c.expires;
    return -1;
}

DIL_TEST(Cookies, two_digit_years)
{
    // RFC 850's date has a two-digit year; 2015 used to be dropped (a
    // session cookie), and every other two-digit year with it.
    auto jar = cookies::Jar::make();
    jar->set_from("https://a.test/", "x=1; Expires=Wednesday, 21-Oct-37 07:28:00 GMT");
    COMPARE(expiry_of(*jar, "x"), (int64_t)2139722880);   // 2037-10-21 07:28:00 UTC
    jar->set_from("https://a.test/", "y=1; Expires=Wed, 21 Oct 2037 07:28:00 GMT");
    COMPARE(expiry_of(*jar, "y"), (int64_t)2139722880);
    // Already past, by either spelling: a deletion, so nothing is kept.
    jar->set_from("https://a.test/", "z=1; Expires=Wed, 21-Oct-15 07:28:00 GMT");
    COMPARE(expiry_of(*jar, "z"), (int64_t)-1);
    jar->set_from("https://a.test/", "x=1; Expires=Sunday, 06-Nov-94 08:49:37 GMT");
    COMPARE(expiry_of(*jar, "x"), (int64_t)-1);
}

// The epoch itself is how a server deletes a cookie -- Express's clearCookie()
// sends "Thu, 01 Jan 1970 00:00:00 GMT". It read as 0 seconds, the same 0
// that means "a session cookie", so the cookie was kept (emptied) instead of
// gone (review 2026-11-03). An unreadable date still leaves a session cookie.
DIL_TEST(Cookies, epoch_expires_deletes)
{
    auto jar = cookies::Jar::make();
    jar->set_from("https://a.test/", "sid=abc; Expires=Wed, 21 Oct 2037 07:28:00 GMT");
    COMPARE(expiry_of(*jar, "sid"), (int64_t)2139722880);
    jar->set_from("https://a.test/", "sid=; Expires=Thu, 01 Jan 1970 00:00:00 GMT");
    COMPARE(expiry_of(*jar, "sid"), (int64_t)-1);
    COMPARE(jar->header_for("https://a.test/"), std::string());

    // Set at the epoch when it was not held: nothing to keep.
    jar->set_from("https://a.test/", "new=1; Expires=Thu, 01 Jan 1970 00:00:00 GMT");
    COMPARE(expiry_of(*jar, "new"), (int64_t)-1);

    // Not a date: the attribute is ignored, and the cookie lasts the session.
    jar->set_from("https://a.test/", "s=1; Expires=someday");
    COMPARE(expiry_of(*jar, "s"), (int64_t)0);
}

DIL_TEST(Cookies, max_age_that_is_not_a_number_is_ignored)
{
    auto jar = cookies::Jar::make();
    // Not digits: ignored, so Expires decides, rather than "0 -- gone now".
    jar->set_from("https://a.test/", "a=1; Max-Age=soon; Expires=Wed, 21 Oct 2037 07:28:00 GMT");
    COMPARE(expiry_of(*jar, "a"), (int64_t)2139722880);
    // Too large to add to now: held to a hundred years, not wrapped negative.
    jar->set_from("https://a.test/", "b=1; Max-Age=9223372036854775807");
    const int64_t b = expiry_of(*jar, "b");
    VERIFY(b > (int64_t)time(nullptr) + 50ll * 365 * 86400);
    // A negative one still deletes.
    jar->set_from("https://a.test/", "b=1; Max-Age=-1");
    COMPARE(expiry_of(*jar, "b"), (int64_t)-1);
}

DIL_TEST(Cookies, longer_paths_go_first)
{
    // RFC 6265 5.4: the most specific path first, and among equals the
    // older first. They used to go in the jar's order alone.
    auto jar = cookies::Jar::make();
    jar->set_from("https://a.test/", "id=root; Path=/");
    jar->set_from("https://a.test/", "id=deep; Path=/app/admin");
    jar->set_from("https://a.test/", "id=app; Path=/app");
    jar->set_from("https://a.test/", "z=1; Path=/app");
    COMPARE(jar->header_for("https://a.test/app/admin/page"),
            std::string("id=deep; id=app; z=1; id=root"));
    COMPARE(jar->header_for("https://a.test/other"), std::string("id=root"));
}

DIL_TEST(Cookies, plain_http_leaves_secure_cookies_alone)
{
    // RFC 6265bis 5.6: an http answer may not overwrite a Secure cookie of the
    // same name, nor shadow it from a parent domain or under a longer path --
    // a network attacker answering any http request could otherwise swap a
    // login cookie. It used to replace it (review 2026-11-01).
    auto jar = cookies::Jar::make();
    jar->set_from("https://www.a.test/", "sid=good; Secure; Path=/");
    jar->set_from("http://www.a.test/", "sid=evil; Path=/");
    jar->set_from("http://www.a.test/", "sid=evil2; Path=/app");
    jar->set_from("http://a.test/", "sid=evil3; Domain=a.test; Path=/");
    COMPARE(jar->header_for("https://www.a.test/app"), std::string("sid=good"));
    COMPARE(jar->count(), (size_t)1);
    // A name of its own over http is fine, and https may still replace it.
    jar->set_from("http://www.a.test/", "theme=dark; Path=/");
    jar->set_from("https://www.a.test/", "sid=new; Secure; Path=/");
    COMPARE(jar->header_for("https://www.a.test/"), std::string("sid=new; theme=dark"));
    // An unrelated host's same name is no shadow.
    jar->set_from("http://other.test/", "sid=x; Path=/");
    COMPARE(jar->header_for("http://other.test/"), std::string("sid=x"));
}

DIL_TEST(Cookies, jars_are_apart)
{
    routes();
    auto alice = cookies::Jar::make();
    auto bob   = cookies::Jar::make();

    fake2::fetch(get_req(set_url("api.test", "sid=alice"), alice));
    fake2::fetch(get_req(set_url("api.test", "sid=bob"), bob));

    fake2::fetch(get_req("https://api.test/seen", alice));
    COMPARE(cookie_sent(), std::string("sid=alice"));
    fake2::fetch(get_req("https://api.test/seen", bob));
    COMPARE(cookie_sent(), std::string("sid=bob"));

    // No jar named, and the process jar never enabled: nothing sent, nothing
    // kept.
    fake2::fetch(get_req(set_url("api.test", "sid=nobody")));
    fake2::fetch(get_req("https://api.test/seen"));
    COMPARE(cookie_sent(), std::string());
    COMPARE(cookies::count(), (size_t)0);
}

DIL_TEST(Cookies, process_jar_is_the_default)
{
    routes();
    cookies::enable();
    cookies::clear();
    auto own = cookies::Jar::make();

    fake2::fetch(get_req(set_url("api.test", "p=1")));
    COMPARE(cookies::count(), (size_t)1);
    COMPARE(own->count(), (size_t)0);
    VERIFY(cookies::process_jar()->count() == 1);

    fake2::fetch(get_req("https://api.test/seen", own));
    COMPARE(cookie_sent(), std::string());   // the own jar is empty
    fake2::fetch(get_req("https://api.test/seen"));
    COMPARE(cookie_sent(), std::string("p=1"));
    cookies::clear();
}

DIL_TEST(Cookies, client_names_a_jar)
{
    routes();
    Client c("https://svc.test/");
    c.cookie_jar = cookies::Jar::make();
    c.send(Request(Method::Get, "set?" + percent_encode("t=9")));
    c.send(Request(Method::Get, "seen"));
    COMPARE(cookie_sent(), std::string("t=9"));

    // A request's own jar wins over the Client's.
    auto mine = cookies::Jar::make();
    Request r(Method::Get, "seen");
    r.cookie_jar = mine;
    c.send(r);
    COMPARE(cookie_sent(), std::string());
}

DIL_TEST(Cookies, persisted_under_its_own_key)
{
    const std::string store = "build/net2-cookies/cookies.settings";
    remove(store.c_str());
    dil::settings::open(store);

    routes();
    {
        auto jar = cookies::Jar::make("app.work.cookies");
        fake2::fetch(get_req(set_url("work.test", "w=1; Max-Age=3600"), jar));
        fake2::fetch(get_req(set_url("work.test", "session=1"), jar));   // not persisted
        dil::run_frame_tasks();                                          // the flush hook
        VERIFY(jar->flush());
        COMPARE(jar->persist_key(), std::string("app.work.cookies"));
    }
    const std::string saved = dil::settings::get_string("app.work.cookies", std::string());
    VERIFY(saved.find("w\t1\twork.test") != std::string::npos);
    VERIFY(saved.find("session") == std::string::npos);
    VERIFY(dil::settings::get_string("dil.net.cookies", std::string()).empty());

    // A new jar under the same key reads it back.
    auto again = cookies::Jar::make("app.work.cookies");
    COMPARE(again->count(), (size_t)1);
    fake2::fetch(get_req("https://work.test/seen", again));
    COMPARE(cookie_sent(), std::string("w=1"));
}
