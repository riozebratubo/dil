"""Samples/fetch gets a sixth page, "More": the HTTP cache, a
streamed list, a WebSocket { } echo and a request through a proxy that asks.
Idempotent."""

P = 'samples/fetch/fetch_app.h'
s = open(P, encoding='utf-8').read()
if 'cache_twice' not in s:
    s = s.replace('''#include "dil/json/dil_json.h"
#include "dil/net/dil_net.h"
''', '''#include "dil/json/dil_json.h"
#include "dil/json/dil_json_stream.h"
#include "dil/net/dil_net.h"
''', 1)
    s = s.replace('''    std::string      pin;           // the server's own pin, once it has been asked for
};''', '''    std::string      pin;           // the server's own pin, once it has been asked for
    bool             cache_on = false;   // cache::enable() has run (page 6)
};''', 1)
    tail = '''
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
            screen->set_mrOutcome("first: " + one + " in " + std::to_string(ms1) + " ms\\nsecond: " +
                                  second.summary() + (second.from_cache ? " from the cache" : " from the network") +
                                  " in " + std::to_string(ms_since(t1)) + " ms\\n" +
                                  std::to_string(dil::net::cache::count()) + " answers stored, " +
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
'''
    assert s.rstrip().endswith('} // namespace app')
    s = s.rstrip()[:-len('} // namespace app')] + tail.lstrip('\n')
    s = s.replace('#include <chrono>\n#include <string>\n', '#include <chrono>\n#include <memory>\n#include <string>\n', 1)
    open(P, 'w', encoding='utf-8').write(s)
    print('patched', P)

P = 'samples/fetch/fetch.dil'
s = open(P, encoding='utf-8').read()
if 'cacheTwice' not in s:
    s = s.replace('''//   JSON      a real API's answer parsed with Response::json(), its fields on
//             the screen and its array as model rows -- and a document built
//             here, posted, and read back out of what the server echoed
''', '''//   JSON      a real API's answer parsed with Response::json(), its fields on
//             the screen and its array as model rows -- and a document built
//             here, posted, and read back out of what the server echoed
//   More      the plan: the HTTP cache, a list streamed a row at a time, a
//             WebSocket { } echo, and a request through a proxy that asks
''', 1)
    s = s.replace('''// Five pages, one per thing the network module does:''', '''// Six pages, one per thing the network module does:''', 1)
    s = s.replace('''    // ---- what the host is doing ------------------------------------------------''', '''    // ---- page 6: more ----------------------------------------------
    //
    // httpbin.org/cache/60 says its answer is fresh for a minute, so the
    // second fetch of it never reaches the network. jsonplaceholder's /photos
    // is five thousand objects in one array: streamed, each is handled and
    // dropped as it completes. echo.websocket.org says back what it is sent.
    // The proxy is one the person names -- tests/net-http/proxy_server.py on a
    // computer on the same wifi will do.

    property string cacheUrl:      "https://httpbin.org/cache/60"
    property string streamUrl:     "https://jsonplaceholder.typicode.com/photos"
    property string wsUrl:         "wss://echo.websocket.org"
    property string proxyAddr:     ""
    property string proxyUser:     ""
    property string proxyPassword: ""

    property bool   mrBusy:    false
    property string mrOutcome: ""
    property int    mrRows:    0
    property string mrLastRow: ""
    property string wsSaid:    ""
    property int    wsHeard:   0

    // ---- what the host is doing ------------------------------------------------''', 1)
    s = s.replace('''    function fetchPinned(right: bool) native { app::fetch_pinned(self, right); }
''', '''    function fetchPinned(right: bool) native { app::fetch_pinned(self, right); }
    function cacheTwice() native { app::cache_twice(self); }
    function clearCache() native { app::clear_cache(self); }
    function streamRows() native { app::stream_rows(self); }
    function proxyGet() native { app::proxy_get(self); }

    // The WebSocket page's connection: an element, no native code at all. It
    // lives with the screen, and is closed when active goes false.
    WebSocket {
        id: echo
        url: app.wsUrl
        onOpened: { app.wsSaid = dTr("open, protocol \\"{protocol}\\"") }
        onTextMessageReceived: {
            app.wsSaid = message
            app.wsHeard = app.wsHeard + 1
        }
        onClosed: { app.wsSaid = dTr("closed {code} {reason}") }
        onErrorOccurred: { app.wsSaid = message }
    }
''', 1)
    s = s.replace('''                TabButton { text: dTr("JSON") }
''', '''                TabButton { text: dTr("JSON") }
                TabButton { text: dTr("More") }
''', 1)
    page = '''
                // ---- page 6 --------------------------------------------------

                ScrollView {
                    width: fill
                    height: fill

                    VerticalLayout {
                        width: fill
                        padding: 16
                        spacing: 12

                        Label { text: dTr("HTTP cache and a streamed list"); fontSize: Theme.largeFontSize }

                        HorizontalLayout {
                            width: fill
                            height: content
                            spacing: 8
                            Button {
                                text: dTr("Fetch twice")
                                highlighted: true
                                enabled: !app.mrBusy
                                onClicked: { app.cacheTwice() }
                            }
                            Button {
                                text: dTr("Clear cache")
                                enabled: !app.mrBusy
                                onClicked: { app.clearCache() }
                            }
                            Button {
                                text: dTr("Stream 5000 rows")
                                enabled: !app.mrBusy
                                onClicked: { app.streamRows() }
                            }
                        }

                        Text {
                            width: fill
                            wrapMode: Text.WordWrap
                            color: app.mrBusy ? Theme.onSurfaceVariant : Theme.labelColor
                            text: app.mrBusy ? dTr("working... {app.mrRows} rows so far")
                                : app.mrOutcome != "" ? app.mrOutcome : dTr("Nothing asked for yet")
                        }
                        Text {
                            width: fill
                            visible: app.mrLastRow != ""
                            wrapMode: Text.WordWrap
                            pixelSize: Theme.smallFontSize
                            color: Theme.onSurfaceVariant
                            text: app.mrLastRow
                        }

                        Label { text: dTr("WebSocket"); fontSize: Theme.largeFontSize }

                        HorizontalLayout {
                            width: fill
                            height: content
                            spacing: 8
                            Button {
                                text: echo.active ? dTr("Disconnect") : dTr("Connect")
                                highlighted: !echo.active
                                onClicked: { echo.active = !echo.active }
                            }
                            Button {
                                text: dTr("Say hello")
                                enabled: echo.status == 1
                                onClicked: { echo.sendTextMessage(dTr("hello from DIL, {app.frames}")) }
                            }
                        }
                        Text {
                            width: fill
                            wrapMode: Text.WordWrap
                            text: dTr("{echo.statusText} - {app.wsHeard} heard - {app.wsSaid}")
                        }

                        Label { text: dTr("A proxy that asks"); fontSize: Theme.largeFontSize }

                        TextField {
                            width: fill
                            placeholderText: dTr("proxy host:port")
                            onTextChanged: { app.proxyAddr = text }
                        }
                        TextField {
                            width: fill
                            placeholderText: dTr("user (DOMAIN\\\\user for NTLM)")
                            onTextChanged: { app.proxyUser = text }
                        }
                        TextField {
                            width: fill
                            placeholderText: dTr("password")
                            echoMode: TextInput.Password
                            onTextChanged: { app.proxyPassword = text }
                        }
                        Button {
                            text: dTr("GET through it")
                            enabled: !app.mrBusy && app.proxyAddr != ""
                            onClicked: { app.proxyGet() }
                        }
                    }
                }
'''
    marker = '''            }
        }
    }
}'''
    assert s.rstrip().endswith(marker), 'unexpected end of fetch.dil'
    i = s.rstrip().rfind(marker)
    s = s[:i] + page.lstrip('\n').rstrip('\n') + '\n' + s[i:]
    open(P, 'w', encoding='utf-8').write(s)
    print('patched', P)
