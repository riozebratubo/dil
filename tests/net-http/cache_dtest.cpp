// The HTTP cache, over net2_harness.h's fake server.
//
//   .\tests\net-http\cache-test.ps1
//
// Each test writes the server it needs (what headers an answer carries, what it
// does with If-None-Match) and counts how often the server was actually asked,
// which is the only honest way to tell a cache hit from a fast network.

#include "dil/net/dil_net.h"
#include "dil/platform/dil_platform.h"

#include "dil/test/dil_test.h"

#include "net2_harness.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace dil::net;

// The cache TU names the platform's cache directory for its default; every test
// here gives it a directory of its own, so this is never the answer used.
namespace dil {
namespace platform {
std::string cache_dir() { return "build/net2-cache/default"; }
} // namespace platform
} // namespace dil

namespace {

const char* const kDir = "build/net2-cache/store";

void fresh_cache(int64_t max_bytes = 50ll << 20, int64_t max_entry = 8ll << 20)
{
    cache::Options o;
    o.dir       = kDir;
    o.max_bytes = max_bytes;
    o.max_entry = max_entry;
    cache::enable(o);
    cache::clear();
    fake2::reset();
}

Response get_(const std::string& path, CacheMode mode = CacheMode::Default,
              const Headers& extra = Headers())
{
    Request r(Method::Get, "https://cache.test" + path);
    r.cache_mode = mode;
    for (const Headers::Entry& h : extra)
        r.headers.set(h.name, h.value);
    return fake2::fetch(r);
}

// A server whose answer carries these headers and says `body`, counting on
// itself; it answers 304 to a matching If-None-Match when it has an ETag.
void serve(const std::string& path, const std::string& body, const Headers& headers)
{
    fake2::on(path, [body, headers](const Request& r, Response& out) {
        const std::string etag = headers.value("ETag");
        if (!etag.empty() && r.headers.value("If-None-Match") == etag)
        {
            out.status      = 304;
            out.status_text = "Not Modified";
            out.headers.set("ETag", etag);
            out.headers.set("X-Refreshed", "yes");
            return;
        }
        out.status  = 200;
        out.headers = headers;
        out.body    = body;
    });
}

Headers hdrs(std::initializer_list<std::pair<const char*, const char*>> list)
{
    Headers h;
    for (const auto& kv : list)
        h.add(kv.first, kv.second);
    return h;
}

} // namespace

DIL_TEST(Cache, max_age_is_served_without_asking)
{
    fresh_cache();
    serve("/a", "alpha", hdrs({ { "Cache-Control", "max-age=60" } }));

    Response one = get_("/a");
    VERIFY(one.ok());
    VERIFY(!one.from_cache);
    COMPARE(fake2::hits(), 1);

    Response two = get_("/a");
    VERIFY(two.ok());
    VERIFY(two.from_cache);
    VERIFY(!two.revalidated);
    COMPARE(two.body, std::string("alpha"));
    COMPARE(fake2::hits(), 1);   // the server was not asked again
    VERIFY(two.headers.has("Age"));
    COMPARE(cache::count(), (size_t)1);
}

DIL_TEST(Cache, an_upstream_age_counts_against_max_age)
{
    // A CDN's copy already 50 s old, fresh for 60: ten seconds are left, so the
    // second request still comes from here. 100 s old is already stale, and
    // with nothing to revalidate by the server is asked again. The cache used
    // to drop Age when it stored the answer, and served it for a full minute.
    fresh_cache();
    serve("/aged", "young", hdrs({ { "Cache-Control", "max-age=60" }, { "Age", "50" } }));
    serve("/old", "stale", hdrs({ { "Cache-Control", "max-age=60" }, { "Age", "100" } }));

    VERIFY(get_("/aged").ok());
    Response young = get_("/aged");
    VERIFY(young.from_cache);
    COMPARE(fake2::hits(), 1);
    VERIFY(atoi(young.headers.value("Age").c_str()) >= 50);

    VERIFY(get_("/old").ok());
    Response again = get_("/old");
    VERIFY(again.ok());
    VERIFY(!again.from_cache);
    COMPARE(fake2::hits(), 3);
}

DIL_TEST(Cache, expires_without_a_date_counts_from_arrival)
{
    // An hour ahead, and no Date: the answer was made when it arrived, so it
    // is fresh for that hour. It used to be never fresh, asked every time.
    fresh_cache();
    const time_t later = time(nullptr) + 3600;
    char         when[64];
    struct tm    g;
#ifdef _WIN32
    gmtime_s(&g, &later);
#else
    gmtime_r(&later, &g);
#endif
    strftime(when, sizeof when, "%a, %d %b %Y %H:%M:%S GMT", &g);
    serve("/x", "expiring", hdrs({ { "Expires", when } }));

    VERIFY(get_("/x").ok());
    Response two = get_("/x");
    VERIFY(two.from_cache);
    COMPARE(two.body, std::string("expiring"));
    COMPARE(fake2::hits(), 1);
}

DIL_TEST(Cache, etag_revalidation)
{
    fresh_cache();
    serve("/e", "etagged", hdrs({ { "Cache-Control", "no-cache" }, { "ETag", "\"v1\"" } }));

    VERIFY(get_("/e").ok());
    Response again = get_("/e");
    COMPARE(fake2::hits(), 2);   // no-cache: always asked
    COMPARE(fake2::last().headers.value("If-None-Match"), std::string("\"v1\""));
    COMPARE(again.status, 200);   // the app sees the stored 200, not the 304
    VERIFY(again.from_cache && again.revalidated);
    COMPARE(again.body, std::string("etagged"));
    COMPARE(again.header("X-Refreshed"), std::string("yes"));   // the 304's headers folded in
}

DIL_TEST(Cache, a_revalidated_answer_starts_its_age_again)
{
    // Age 100 against a max-age of 60: stale on arrival, so it is asked about.
    // The 304 says it is still good: fresh again for its minute. The old Age
    // stayed in the entry, and every later use went back to the server.
    fresh_cache();
    serve("/r", "again", hdrs({ { "Cache-Control", "max-age=60" }, { "ETag", "\"v1\"" }, { "Age", "100" } }));

    VERIFY(get_("/r").ok());
    Response second = get_("/r");
    VERIFY(second.from_cache && second.revalidated);
    COMPARE(fake2::hits(), 2);

    Response third = get_("/r");
    VERIFY(third.from_cache);
    VERIFY(!third.revalidated);
    COMPARE(fake2::hits(), 2);
}

DIL_TEST(Cache, last_modified_heuristic_and_revalidation)
{
    fresh_cache();
    // Modified ten days before its Date: a tenth of that is a day, capped at a
    // day -- fresh now.
    serve("/lm", "old news",
          hdrs({ { "Date", "Wed, 30 Sep 2026 10:00:00 GMT" },
                 { "Last-Modified", "Sun, 20 Sep 2026 10:00:00 GMT" } }));
    VERIFY(get_("/lm").ok());
    // Date is in the past of this machine's clock only if the clock is past
    // it; either way the stored answer is either fresh (no hit) or
    // revalidated with If-Modified-Since.
    Response r = get_("/lm");
    VERIFY(r.ok());
    VERIFY(r.from_cache || fake2::last().headers.has("If-Modified-Since"));
}

DIL_TEST(Cache, no_store_is_not_kept)
{
    fresh_cache();
    serve("/ns", "secret", hdrs({ { "Cache-Control", "no-store, max-age=60" } }));
    get_("/ns");
    get_("/ns");
    COMPARE(fake2::hits(), 2);
    COMPARE(cache::count(), (size_t)0);
}

DIL_TEST(Cache, nothing_to_reuse_is_not_kept)
{
    fresh_cache();
    serve("/plain", "no headers at all", Headers());
    get_("/plain");
    COMPARE(cache::count(), (size_t)0);
}

DIL_TEST(Cache, vary)
{
    fresh_cache();
    fake2::on("/v", [](const Request& r, Response& out) {
        out.status = 200;
        out.headers.set("Cache-Control", "max-age=60");
        out.headers.set("Vary", "Accept-Language");
        out.body = "lang=" + r.headers.value("Accept-Language");
    });
    COMPARE(get_("/v", CacheMode::Default, hdrs({ { "Accept-Language", "en" } })).body, std::string("lang=en"));
    COMPARE(get_("/v", CacheMode::Default, hdrs({ { "Accept-Language", "en" } })).body, std::string("lang=en"));
    COMPARE(fake2::hits(), 1);
    Response pt = get_("/v", CacheMode::Default, hdrs({ { "Accept-Language", "pt" } }));
    COMPARE(pt.body, std::string("lang=pt"));
    VERIFY(!pt.from_cache);
    COMPARE(fake2::hits(), 2);
}

DIL_TEST(Cache, modes)
{
    fresh_cache();
    serve("/m", "stale soon", hdrs({ { "Cache-Control", "max-age=0" } }));   // stale at once, no validator

    // max-age=0 with no validator is fresh for no time and cannot be
    // revalidated -- but it is still worth keeping? No: nothing to reuse.
    get_("/m");
    COMPARE(cache::count(), (size_t)0);

    serve("/m2", "keep me", hdrs({ { "Cache-Control", "max-age=0" }, { "ETag", "\"k\"" } }));
    get_("/m2");
    COMPARE(cache::count(), (size_t)1);

    const int before = fake2::hits();
    Response prefer  = get_("/m2", CacheMode::PreferCache);
    VERIFY(prefer.from_cache);
    COMPARE(prefer.body, std::string("keep me"));
    COMPARE(fake2::hits(), before);   // stale, and not asked

    Response only = get_("/m2", CacheMode::CacheOnly);
    VERIFY(only.from_cache);
    COMPARE(fake2::hits(), before);

    Response missing = get_("/never", CacheMode::CacheOnly);
    COMPARE(missing.error, Error::Offline);
    COMPARE(fake2::hits(), before);

    serve("/n", "net", hdrs({ { "Cache-Control", "max-age=60" } }));
    get_("/n", CacheMode::NetworkOnly);
    get_("/n", CacheMode::NetworkOnly);
    COMPARE(fake2::hits(), before + 2);        // always the network...
    VERIFY(get_("/n").from_cache);            // ...but what it fetched was stored
    COMPARE(fake2::hits(), before + 2);

    get_("/n", CacheMode::NoStore);
    COMPARE(fake2::hits(), before + 3);
}

DIL_TEST(Cache, request_no_cache_asks)
{
    fresh_cache();
    serve("/r", "fresh", hdrs({ { "Cache-Control", "max-age=60" }, { "ETag", "\"r\"" } }));
    get_("/r");
    Response again = get_("/r", CacheMode::Default, hdrs({ { "Cache-Control", "no-cache" } }));
    COMPARE(fake2::hits(), 2);
    VERIFY(again.revalidated);
}

DIL_TEST(Cache, unsafe_method_invalidates)
{
    fresh_cache();
    serve("/item", "v1", hdrs({ { "Cache-Control", "max-age=60" } }));
    fake2::on("/item-post", [](const Request&, Response& out) {
        out.status = 201;
        out.headers.set("Location", "/item");
    });
    get_("/item");
    COMPARE(cache::count(), (size_t)1);
    Request post(Method::Post, "https://cache.test/item-post");
    post.body = "x";
    fake2::fetch(post);
    COMPARE(cache::count(), (size_t)0);   // Location: /item, same origin, gone
    VERIFY(!get_("/item").from_cache);
}

DIL_TEST(Cache, streamed_requests)
{
    fresh_cache();
    serve("/file", std::string(5000, 'z'), hdrs({ { "Cache-Control", "max-age=60" } }));

    const std::string path = "build/net2-cache/downloaded.bin";
    ::remove(path.c_str());
    Request d(Method::Get, "https://cache.test/file");
    d.download_to = path;
    VERIFY(fake2::fetch(d).ok());
    COMPARE(cache::count(), (size_t)1);   // stored although it went to a file

    ::remove(path.c_str());
    Response again = fake2::fetch(d);
    VERIFY(again.from_cache);
    COMPARE(fake2::hits(), 1);
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    COMPARE(ss.str().size(), (size_t)5000);   // and the cache wrote the file
}

DIL_TEST(Cache, too_big_is_not_kept)
{
    fresh_cache(50ll << 20, 1000);
    serve("/big", std::string(2000, 'b'), hdrs({ { "Cache-Control", "max-age=60" } }));
    VERIFY(get_("/big").ok());
    COMPARE(cache::count(), (size_t)0);
}

DIL_TEST(Cache, eviction_keeps_it_under_max_bytes)
{
    fresh_cache(3000);   // room for two ~1 KB entries
    for (const char* p : { "/1", "/2", "/3" })
        serve(p, std::string(1000, 'x'), hdrs({ { "Cache-Control", "max-age=60" } }));
    get_("/1");
    get_("/2");
    get_("/3");
    VERIFY(cache::size() <= 3000);
    COMPARE(cache::count(), (size_t)2);
    const int hits = fake2::hits();
    VERIFY(get_("/3").from_cache);   // the newest survived
    COMPARE(fake2::hits(), hits);
}

// One write that needs several entries gone: they all go in the same pass, the
// new one kept (review 2026-11-08: the oldest from a heap, not a scan of every
// entry for each one removed).
DIL_TEST(Cache, one_big_entry_evicts_several)
{
    fresh_cache(3000);
    for (const char* p : { "/s1", "/s2", "/s3", "/s4" })
    {
        serve(p, std::string(600, 's'), hdrs({ { "Cache-Control", "max-age=60" } }));
        get_(p);
    }
    COMPARE(cache::count(), (size_t)4);
    serve("/big", std::string(2000, 'b'), hdrs({ { "Cache-Control", "max-age=60" } }));
    get_("/big");
    VERIFY(cache::size() <= 3000);
    COMPARE(cache::count(), (size_t)2);
    const int hits = fake2::hits();
    VERIFY(get_("/big").from_cache);
    COMPARE(fake2::hits(), hits);
}

DIL_TEST(Cache, survives_being_enabled_again)
{
    fresh_cache();
    serve("/keep", "kept", hdrs({ { "Cache-Control", "max-age=600" } }));
    get_("/keep");

    cache::Options o;
    o.dir = kDir;
    cache::enable(o);   // what a restart does: the directory is read again
    COMPARE(cache::count(), (size_t)1);
    VERIFY(get_("/keep").from_cache);
    VERIFY(cache::remove("https://cache.test/keep"));
    COMPARE(cache::count(), (size_t)0);
}

DIL_TEST(Cache, set_cookie_is_not_replayed)
{
    fresh_cache();
    auto jar = cookies::Jar::make();
    fake2::on("/c", [](const Request&, Response& out) {
        out.status = 200;
        out.headers.set("Cache-Control", "max-age=60");
        out.headers.add("Set-Cookie", "c=1");
        out.body = "with a cookie";
    });
    Request r(Method::Get, "https://cache.test/c");
    r.cookie_jar = jar;
    fake2::fetch(r);
    COMPARE(jar->count(), (size_t)1);
    jar->clear();
    Response again = fake2::fetch(r);
    VERIFY(again.from_cache);
    VERIFY(!again.headers.has("Set-Cookie"));
    COMPARE(jar->count(), (size_t)0);
}

DIL_TEST(Cache, off_is_off)
{
    fresh_cache();
    serve("/off", "x", hdrs({ { "Cache-Control", "max-age=60" } }));
    detail::set_cache_hooks(nullptr);   // as if cache::enable() had never been called
    get_("/off");
    get_("/off");
    COMPARE(fake2::hits(), 2);
}

// Paths are UTF-8: on Windows the cache once used the ANSI file calls, so a
// directory under a profile like C:\Users\Jo<a-tilde>o could not be made and the
// cache stayed off (review 2026-11-04d).
DIL_TEST(Cache, a_utf8_directory_works)
{
    const char* const dir = "build/net2-cache/caf\xc3\xa9-\xe2\x82\xac";
    cache::Options    o;
    o.dir = dir;
    cache::enable(o);
    cache::clear();
    fake2::reset();
    VERIFY(cache::enabled());
    COMPARE(cache::directory(), std::string(dir));   // not the last directory, kept on a failure
    serve("/u", "unicode", hdrs({ { "Cache-Control", "max-age=600" } }));
    get_("/u");
    VERIFY(get_("/u").from_cache);
    COMPARE(fake2::hits(), 1);
    // In the directory named, not one spelled from its bytes in the code page.
    size_t          entries = 0;
    std::error_code ec;
    for (const auto& f : std::filesystem::directory_iterator(std::filesystem::u8path(dir), ec))
        entries += f.path().extension() == ".dhc" ? 1 : 0;
    COMPARE(entries, (size_t)1);
    cache::enable(o);   // read back from the directory
    COMPARE(cache::count(), (size_t)1);
    cache::clear();
    COMPARE(cache::count(), (size_t)0);
}

// Options::dir may be a directory the app keeps other files in. Turning the
// cache on there cleared away every file with ".tmp" anywhere in its name --
// "notes.tmpl" too -- for the leftovers of its own unfinished writes (review
// 2026-11-05d). Only those go: "<16 hex>.dhc.tmp<n>".
DIL_TEST(Cache, enabling_in_a_shared_directory_keeps_other_files)
{
    namespace fs = std::filesystem;
    const fs::path dir = "build/net2-cache/shared";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const char* const theirs[] = { "notes.tmpl", "draft.tmp", "0123456789abcdef.dhc.tmpx" };
    for (const char* n : theirs)
        std::ofstream(dir / n) << "the app's own";
    std::ofstream(dir / "0123456789abcdef.dhc.tmp7") << "a write cut short";
    // Cut short a while ago: a leftover younger than a minute may be another
    // process's write in flight, and is kept (list_dir()).
    fs::last_write_time(dir / "0123456789abcdef.dhc.tmp7",
                        fs::file_time_type::clock::now() - std::chrono::minutes(5), ec);
    std::ofstream(dir / "0123456789abcdef.dhc.tmp8") << "a write in flight";

    cache::Options o;
    o.dir = dir.string();
    cache::enable(o);
    VERIFY(cache::enabled());
    for (const char* n : theirs)
        EXPECT2(fs::exists(dir / n), std::string(n) + " is not the cache's: kept");
    EXPECT2(!fs::exists(dir / "0123456789abcdef.dhc.tmp7"), "the cache's own leftover: cleared");
    EXPECT2(fs::exists(dir / "0123456789abcdef.dhc.tmp8"), "a young one may be in flight: kept");

    fresh_cache();   // back to the directory the other tests use
    fs::remove_all(dir, ec);
}

// A directory that cannot be made turns the cache off; it used to carry on in
// the one the enable() before named (review 2026-11-04d).
DIL_TEST(Cache, an_unusable_directory_turns_it_off)
{
    fresh_cache();
    serve("/off2", "x", hdrs({ { "Cache-Control", "max-age=60" } }));
    if (FILE* f = fopen("build/net2-cache/a-file", "wb"))
        fclose(f);
    cache::Options o;
    o.dir = "build/net2-cache/a-file/below";   // under a file: never a directory
    cache::enable(o);
    VERIFY(!cache::enabled());
    COMPARE(cache::directory(), std::string());
    get_("/off2");
    get_("/off2");
    COMPARE(fake2::hits(), 2);
    COMPARE(cache::count(), (size_t)0);
    remove("build/net2-cache/a-file");
}
