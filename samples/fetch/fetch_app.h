#pragma once

// What fetch.dil's `native { }` blocks reach for.
//
// The whole native side of an app that talks to the network, and it is this
// small on purpose: dil::net is meant to be wrapped, and what a wrapper has to
// do is exactly what these functions do -- write the screen's properties when
// a request goes out, write them again as it moves, and write them once more
// when it lands.
//
// Every one of them is a template so that nothing here has to know the
// generated class's name; the screen passes itself. A real app would write
// them once and use them from every screen that fetches.
//
// The thread rule is what makes them ordinary: every callback dil::net makes
// -- the handler, progress -- runs on the frame thread, at the top of the
// frame that takes it, so writing a property here is as ordinary as writing
// it from an onClicked.

#include "dil/json/dil_json.h"
#include "dil/json/dil_json_stream.h"
#include "dil/net/dil_net.h"

#include <stdio.h>

#include <chrono>
#include <memory>
#include <string>

// What the JSON page's model is made of, and who owns it. Both are defined in
// fetch_json.cpp, which is the one file here that may name the generated
// types -- see the note at the top of it.
namespace ui {
struct Slide;
}
namespace dil {
template <class Row>
class Model;
}

namespace app {

// What the app keeps outside the screen.
//
// `download` is the one thing a screen cannot hold for itself yet: a handle to
// the request in flight, which is what Cancel needs. It is also exactly the
// thing the declarative layer will hold for a screen.
struct State
{
    int              frames = 0;   // counted in main.cpp's per-frame callback
    std::string      dir    = ".";  // where a download lands and an upload comes from
    dil::net::Handle download;      // the transfer the Cancel button stops
    std::string      pin;           // the server's own pin, once it has been asked for
    bool             cache_on = false;   // cache::enable() has run (page 6)
};

extern State state;

inline std::string file_in_dir(const char* name) { return state.dir + "/" + name; }

//-----------------------------------------------------------------------------
// What the network is
//-----------------------------------------------------------------------------

// Watch it, once, from the screen's Component.onCompleted.
//
// The handler runs on the frame thread like every other dil::net callback, so
// it writes a property as an onClicked would -- and it runs when the network
// actually changes, which is what makes the toolbar follow the wifi being
// switched off while the app sits there drawing nothing. Whatever dil::net has
// to do underneath to notice -- a platform notification on Windows, an
// on-screen-only poll on Android -- only a *changed* answer gets this far, and
// it arrives as one frame drawn.
//
// The watch is never taken down: the screen lives for the process, so there is
// nothing to take it down for. A screen that came and went would keep the
// number watch_status() gave it and hand it to unwatch_status().
template <class Screen>
void watch_network(Screen& s)
{
    auto* screen = &s;
    dil::net::watch_status([screen](const dil::net::Reachability& n) {
        screen->set_netStatus(n.summary());
        screen->set_online(n.online);
    });
}

//-----------------------------------------------------------------------------
// Page 1: a plain request
//-----------------------------------------------------------------------------

// A little JSON for the POST to send, kept here rather than written into the
// .dil so that the native blocks hold no braces of their own.
inline const char* post_body() { return "{\"from\":\"DIL\",\"version\":13}"; }

// The request is going out: clear what the last one left and remember the
// frame it was sent in.
template <class Screen>
void begin(Screen& s)
{
    s.set_busy(true);
    s.set_outcome("");
    s.set_bytes(0);
    s.set_elapsedMs(0);
    s.set_landedUrl("");
    s.set_payload("");
    s.set_sentAtFrame(state.frames);
}

// The response has landed.
template <class Screen>
void arrived(Screen& s, const dil::net::Response& r)
{
    s.set_busy(false);
    s.set_outcome(r.summary());
    s.set_bytes((int)r.size());
    s.set_elapsedMs((int)r.elapsed_ms);
    s.set_landedUrl(r.url);
    s.set_payload(r.text());
}

//-----------------------------------------------------------------------------
// Page 2: a big download, with progress and a cancel
//-----------------------------------------------------------------------------

template <class Screen>
void start_download(Screen& s)
{
    s.set_dlBusy(true);
    s.set_dlOutcome("");
    s.set_dlFile("");
    s.set_dlProgress(0);
    s.set_dlKb(0);
    s.set_dlTotalKb(0);

    Screen* screen = &s;

    dil::net::Request r(dil::net::Method::Get, s.downloadUrl());
    r.download_to = file_in_dir("download.bin");

    // Called on the frame thread, at most once per frame drawn: the value is
    // the latest rather than every step, so a fast connection cannot outrun
    // the screen.
    r.on_progress = [screen](const dil::net::Progress& p) {
        screen->set_dlProgress(p.fraction());
        screen->set_dlKb((int)(p.received / 1024));
        screen->set_dlTotalKb((int)(p.to_receive > 0 ? p.to_receive / 1024 : 0));
    };

    // The handle is kept because Cancel needs it. Dropping it would not
    // cancel anything -- the request holds a reference of its own.
    state.download = dil::net::send(r, [screen](const dil::net::Response& r2) {
        screen->set_dlBusy(false);
        screen->set_dlOutcome(r2.summary());
        screen->set_dlFile(r2.saved_to);
        if (r2.ok())
            screen->set_dlProgress(1);
    });
}

// A cancelled request still finishes exactly once, through its handler, so
// there is nothing to clear here: the handler above does it.
template <class Screen>
void cancel_download(Screen&)
{
    state.download.cancel();
}

//-----------------------------------------------------------------------------
// Page 3: a multipart upload
//-----------------------------------------------------------------------------

// The file the upload sends, made the first time it is needed. A real app
// would be uploading something it already had.
inline std::string make_upload_file(int kb)
{
    const std::string path = file_in_dir("upload.txt");
    FILE*             f    = fopen(path.c_str(), "wb");
    if (!f)
        return std::string();
    for (int i = 0; i < kb * 16; ++i)
        fprintf(f, "%04d DIL uploads this line to show a multipart body moving.\n", i);
    fclose(f);
    return path;
}

template <class Screen>
void start_upload(Screen& s)
{
    s.set_upBusy(true);
    s.set_upOutcome("");
    s.set_upProgress(0);
    s.set_upEcho("");

    const std::string path = make_upload_file(s.uploadKb());
    if (path.empty())
    {
        s.set_upBusy(false);
        s.set_upOutcome("nowhere to write the file to upload");
        return;
    }

    Screen* screen = &s;

    // A field and a file in one body. The file is read while the request is
    // being sent rather than loaded first, and the length is still exact, so
    // the server gets a Content-Length and the bar below gets a total.
    dil::net::Multipart body;
    body.field("from", "DIL").field("version", "13").file("report", path, "text/plain");

    dil::net::Request r(dil::net::Method::Post, s.uploadUrl());
    body.apply(r);

    r.on_progress = [screen](const dil::net::Progress& p) {
        screen->set_upProgress(p.fraction());
        screen->set_upKb((int)(p.sent / 1024));
        screen->set_upTotalKb((int)(p.to_send > 0 ? p.to_send / 1024 : 0));
    };

    dil::net::send(r, [screen](const dil::net::Response& r2) {
        screen->set_upBusy(false);
        screen->set_upOutcome(r2.summary());
        if (r2.ok())
            screen->set_upProgress(1);
        // Enough of what came back to see that the server took it.
        screen->set_upEcho(r2.text().substr(0, 900));
    });
}

//-----------------------------------------------------------------------------
// Page 4: a session -- cookies, a retry, and a pin
//-----------------------------------------------------------------------------

// The jar is off until this is called, which is how an app that does not want
// cookies links none of it. With `true` it is loaded from, and written back
// to, the settings store -- the same file a `persist property` uses -- so a
// login survives the app being killed.
inline void use_cookies()
{
    static bool once = false;
    if (once)
        return;
    once = true;
    dil::net::cookies::enable(true);
}

template <class Screen>
void session_begin(Screen& s)
{
    use_cookies();
    s.set_seBusy(true);
    s.set_seOutcome("");
    s.set_sePayload("");
    s.set_seAttempts(0);
}

template <class Screen>
void session_done(Screen& s, const dil::net::Response& r)
{
    s.set_seBusy(false);
    s.set_seOutcome(r.summary());
    s.set_seAttempts(r.attempts);
    s.set_sePayload(r.text().substr(0, 900));
    if (!r.peer_pin.empty())
        s.set_serverPin(r.peer_pin);
}

// Ask the server to set a cookie. httpbin answers with a redirect, which DIL
// follows, so what comes back is the page that lists what was sent -- and the
// cookie is in the jar by then.
template <class Screen>
void set_cookie(Screen& s)
{
    session_begin(s);
    Screen* screen = &s;
    dil::net::get(s.cookieSetUrl(),
                  [screen](const dil::net::Response& r) { session_done(*screen, r); });
}

template <class Screen>
void show_cookies(Screen& s)
{
    session_begin(s);
    Screen* screen = &s;
    dil::net::get(s.cookieShowUrl(),
                  [screen](const dil::net::Response& r) { session_done(*screen, r); });
}

template <class Screen>
void forget_cookies(Screen& s)
{
    use_cookies();
    dil::net::cookies::clear();
    dil::net::cookies::flush();
    s.set_seOutcome("the jar is empty");
    s.set_sePayload("");
}

// A server saying "not now": three tries with a growing wait between them,
// and Response::attempts says how many it took.
template <class Screen>
void retry_demo(Screen& s)
{
    session_begin(s);
    Screen* screen = &s;

    dil::net::Request r(dil::net::Method::Get, s.retryUrl());
    r.retry.attempts           = 2;
    r.retry.initial_backoff_ms = 400;

    dil::net::send(r, [screen](const dil::net::Response& r2) { session_done(*screen, r2); });
}

// Pinning, in the order an app actually does it: ask the server what its pin
// is, then insist on it.
template <class Screen>
void learn_pin(Screen& s)
{
    session_begin(s);
    Screen* screen = &s;

    dil::net::Request r(dil::net::Method::Get, s.pinUrl());
    r.tls.report_peer_pin = true;

    dil::net::send(r, [screen](const dil::net::Response& r2) {
        state.pin = r2.peer_pin;
        session_done(*screen, r2);
    });
}

// `correct` uses what learn_pin() found; otherwise a pin of the right shape
// that belongs to nobody, which is what a man in the middle would fail on.
template <class Screen>
void fetch_pinned(Screen& s, bool correct)
{
    session_begin(s);
    Screen* screen = &s;

    dil::net::Request r(dil::net::Method::Get, s.pinUrl());
    r.tls.pins.push_back(correct ? state.pin
                                 : "sha256/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=");
    if (correct && state.pin.empty())
    {
        s.set_seBusy(false);
        s.set_seOutcome("learn the pin first");
        return;
    }

    dil::net::send(r, [screen](const dil::net::Response& r2) { session_done(*screen, r2); });
}

//-----------------------------------------------------------------------------
// Page 5: JSON
//-----------------------------------------------------------------------------
//
// The whole of dil::json from an app's side: a response parsed with
// Response::json(), a few typed fields read out of it, an array mapped onto
// model rows, and -- the other direction -- a body built as a Value and posted.
//
// Reading is done through a `const Value`, which is how a parsed document
// should be held: the const [] finds what is there and creates nothing, so a
// member that is missing reads as the default rather than quietly growing the
// document.

// What fetch_json.cpp does with the array, and who owns the rows.
dil::Model<ui::Slide>* slides();
int                    fill_slides(const dil::json::Value& slideshow);
void                   clear_slides();

// How long the parse took, which is the honest number to put next to the
// bytes: microseconds, because on a phone it is rarely more than a few hundred.
inline int64_t now_us()
{
    using clock = std::chrono::steady_clock;
    return (int64_t)std::chrono::duration_cast<std::chrono::microseconds>(
               clock::now().time_since_epoch())
        .count();
}

template <class Screen>
void json_begin(Screen& s)
{
    s.set_jsBusy(true);
    s.set_jsOutcome("");
    s.set_jsError("");
    s.set_jsEcho("");
}

// Fetch a real API and take it apart.
template <class Screen>
void fetch_json(Screen& s)
{
    json_begin(s);
    s.set_jsTitle("");
    s.set_jsAuthor("");
    s.set_jsDate("");
    s.set_jsCount(0);
    clear_slides();

    Screen* screen = &s;

    dil::net::get(s.jsonUrl(), [screen](const dil::net::Response& r) {
        screen->set_jsBusy(false);
        screen->set_jsOutcome(r.summary());
        screen->set_jsBytes((int)r.size());
        if (!r.ok())
            return;

        // The bridge: the body, parsed. It parses every time it is called, so
        // a handler that wants the document twice keeps what it got -- which
        // is what this one does.
        const int64_t          started = now_us();
        dil::json::Error       err;
        const dil::json::Value doc = r.json(&err);
        screen->set_jsParseUs((int)(now_us() - started));

        if (!err.ok())
        {
            // A body that is not JSON is a null value and a line and column,
            // not something to catch.
            screen->set_jsError(err.summary());
            return;
        }

        const dil::json::Value& show = doc["slideshow"];
        screen->set_jsTitle(show["title"].to_string());
        screen->set_jsAuthor(show["author"].to_string());
        screen->set_jsDate(show["date"].to_string());
        screen->set_jsCount(fill_slides(show));
    });
}

// And the other direction: a document built here, sent, and read back out of
// what the server echoed.
template <class Screen>
void post_json(Screen& s)
{
    json_begin(s);

    dil::json::Value body = dil::json::object();
    body["from"]    = "DIL";
    body["version"] = 13;
    body["pages"]   = 5;
    body["exact"]   = 9007199254740993LL;   // past what a double holds, and it survives
    body["ratio"]   = 0.1;
    body["tags"].push_back("json").push_back("net");

    Screen* screen = &s;

    dil::net::post(s.jsonPostUrl(), body.dump(), "application/json",
                   [screen](const dil::net::Response& r) {
                       screen->set_jsBusy(false);
                       screen->set_jsOutcome(r.summary());
                       screen->set_jsBytes((int)r.size());
                       if (!r.ok())
                           return;

                       // httpbin parses what it was sent and hands it back
                       // under "json", so what lands here went out as a Value,
                       // across the network, and came back as one -- the big
                       // id included, exactly as it was written.
                       const int64_t          started = now_us();
                       const dil::json::Value echo    = r.json();
                       screen->set_jsParseUs((int)(now_us() - started));
                       screen->set_jsEcho(echo["json"].dump(2));
                   });
}

//-----------------------------------------------------------------------------
// Page 6: the cache, a streamed list, a proxy that asks
//-----------------------------------------------------------------------------

inline int ms_since(int64_t started_us) { return (int)((now_us() - started_us) / 1000); }

// The HTTP cache, in the app's own directory, the first time it is wanted.
inline void use_cache()
{
    if (state.cache_on)
        return;
    dil::net::cache::Options o;
    o.dir = file_in_dir("http-cache");
    dil::net::cache::enable(o);
    state.cache_on = true;
}

template <class Screen>
void more_begin(Screen& s)
{
    s.set_mrBusy(true);
    s.set_mrOutcome("");
}

// The same URL twice: httpbin.org/cache/60 says "fresh for a minute", so the
// second answer comes out of the cache without the network being asked.
template <class Screen>
void cache_twice(Screen& s)
{
    use_cache();
    more_begin(s);
    Screen*           screen = &s;
    const std::string url    = s.cacheUrl();
    const int64_t     t0     = now_us();
    dil::net::get(url, [screen, url, t0](const dil::net::Response& first) {
        const int         ms1  = ms_since(t0);
        const std::string one  = first.summary() + (first.from_cache ? " from the cache" : " from the network");
        const int64_t     t1   = now_us();
        dil::net::get(url, [screen, one, ms1, t1](const dil::net::Response& second) {
            screen->set_mrBusy(false);
            screen->set_mrOutcome("first: " + one + " in " + std::to_string(ms1) + " ms\nsecond: " +
                                  second.summary() + (second.from_cache ? " from the cache" : " from the network") +
                                  " in " + std::to_string(ms_since(t1)) + " ms\n" +
                                  "stored: " + std::to_string(dil::net::cache::count()) + " answers, " +
                                  std::to_string(dil::net::cache::size() / 1024) + " KB");
        });
    });
}

template <class Screen>
void clear_cache(Screen& s)
{
    use_cache();
    dil::net::cache::clear();
    s.set_mrOutcome("the cache is empty");
}

// Five thousand rows, each handed over the moment its bytes are in and then
// forgotten: the body is never whole in memory.
template <class Screen>
void stream_rows(Screen& s)
{
    more_begin(s);
    s.set_mrRows(0);
    Screen* screen = &s;

    dil::net::Request r(dil::net::Method::Get, s.streamUrl());
    auto              count = std::make_shared<int>(0);
    auto rows = dil::json::stream_elements(r, "", [screen, count](dil::json::Value&& row) {
        if (++*count % 250 == 0)
        {
            screen->set_mrRows(*count);
            screen->set_mrLastRow(row["title"].to_string());
        }
        return true;
    });
    const int64_t t0 = now_us();
    dil::net::send(r, [screen, rows, count, t0](const dil::net::Response& done) {
        screen->set_mrBusy(false);
        screen->set_mrRows(*count);
        if (done.ok() && !rows->finish())
        {
            screen->set_mrOutcome("not JSON: " + rows->error().summary());
            return;
        }
        screen->set_mrOutcome(done.summary() + ", " + std::to_string(*count) + " rows in " +
                              std::to_string(ms_since(t0)) + " ms, never more than one of them in memory");
    });
}

// Through a proxy the person names, answering it with what they typed: Basic,
// Digest, NTLM or Negotiate, whichever it asks for. On Android that is DIL's
// own HTTP/1.1 client over a socket; on Windows, WinHTTP.
template <class Screen>
void proxy_get(Screen& s)
{
    more_begin(s);
    Screen* screen = &s;
    dil::net::set_proxy_credentials(s.proxyAddr(), s.proxyUser(), s.proxyPassword());
    dil::net::on_proxy_auth_required([screen](const dil::net::ProxyChallenge& c) {
        std::string asked;
        for (const std::string& scheme : c.schemes)
            asked += (asked.empty() ? "" : ", ") + scheme;
        screen->set_mrLastRow("the proxy " + c.proxy + " asked for " + asked +
                              (c.refused ? ", and refused what it was given" : ""));
    });

    dil::net::Request r(dil::net::Method::Get, s.getUrl());
    r.proxy = s.proxyAddr();
    dil::net::send(r, [screen](const dil::net::Response& done) {
        screen->set_mrBusy(false);
        screen->set_mrOutcome("through the proxy: " + done.summary());
    });
}

} // namespace app
