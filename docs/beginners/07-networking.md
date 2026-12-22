# 7. Networking: dil::net

**Module:** `dil/net` — an HTTP client (GET, POST, downloads, uploads), plus
WebSocket, TCP and UDP. **Switch it on:** nothing to switch on; an app that
never uses it carries none of it.

This page fetches a web page from a screen, then shows the same thing done
properly in C++.

## Before you start

On Android the app must be allowed to use the network. In
`AndroidManifest.xml`, inside `<manifest>`:

```xml
<uses-permission android:name="android.permission.INTERNET" />
```

The desktop preview needs nothing.

## Three rules worth knowing first

1. **Nothing waits.** A request returns at once; your code is called later,
   when the answer arrives. The screen never freezes while a server is slow.
2. **Answers arrive on the frame thread.** The function you give is called on
   the same thread as your handlers, so it may change the screen directly.
3. **Nothing throws.** A failure is a value you check: no answer at all, or an
   answer such as 404.

## Your first request

A screen reaches `dil::net` through a `native` function (see
[Talking to C++](06-talking-to-cpp.md)):

```dil
native {
#include "dil/net/dil_net.h"
}

Fetcher : ColumnLayout {
    id: page

    property string url: "https://example.com/"
    property bool   busy: false
    property string status: ""
    property string body: ""

    function fetch() native {
        self.set_busy(true);
        auto* screen = &self;
        dil::net::get(self.url(), [screen](const dil::net::Response& r) {
            screen->set_busy(false);
            screen->set_status(r.summary());    // "200 OK", or why it failed
            screen->set_body(r.text());
        });
    }

    Button {
        text: page.busy ? "Fetching…" : "Fetch"
        enabled: !page.busy
        onClicked: { page.fetch() }
    }
    Label { text: page.status }
    Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: page.body }
}
```

What happens when the button is pressed:

1. `fetch()` sets `busy`, so the button greys out and says "Fetching…".
2. `dil::net::get()` starts the request and returns immediately.
3. When the answer comes, the `[screen](...) { ... }` part — a **lambda**, a
   function written in place — runs on the frame thread, and fills in the
   status and the body.

`auto* screen = &self;` keeps a pointer to the screen for the lambda to use
later. A screen lives as long as the app, so the pointer stays good.

## Checking what came back

```cpp checked
void arrived(const dil::net::Response& r)
{
    if (r.failed())                     // no answer at all: offline, timeout, bad address
    {
        screen.set_outcome("No answer: " + r.message);
        return;
    }
    if (!r.ok())                        // the server answered, with an error status
    {
        screen.set_outcome(r.summary());   // "404 Not Found"
        return;
    }
    screen.set_payload(r.text());       // the body, as text
}
```

`failed()` means the server never answered; `ok()` means it answered with a
success status (200–299). A 404 is an answer, so it is not `failed()` but it is
not `ok()` either.

## Sending data: POST

```cpp checked
void send_note(const std::string& text)
{
    dil::net::Request r(dil::net::Method::Post, "https://example.com/notes");
    r.header("Accept", "application/json")
     .content("{\"text\":\"" + text + "\"}", "application/json")
     .timeout(5000, 20000)             // 5 s to connect, 20 s between pieces of the answer
     .retries(2);                      // try again twice if the network hiccups

    dil::net::send(r, [](const dil::net::Response& done) {
        screen.set_outcome(done.summary());
    });
}
```

Build JSON with `dil::json` rather than by gluing strings, as here — see
[JSON](08-json.md).

## Downloading a file, with a progress bar

```cpp checked
void get_big_file(const std::string& to_path)
{
    dil::net::download("https://example.com/big.zip", to_path,
        [](const dil::net::Response& r) {
            screen.set_outcome(r.ok() ? "saved" : r.summary());
        },
        [](const dil::net::Progress& p) {
            screen.set_progress(p.fraction());   // 0..1, or -1 when the size is not known
        });
}
```

## Showing a spinner while anything is loading

`dil::net::in_flight()` is how many requests are still running. Bind to it:

```dil
native {
#include "dil/net/dil_net.h"
}

Busy : Item {
    property int loading: 0 bind "dil::net::in_flight()"
    BusyIndicator { anchors.centerIn: parent; running: loading > 0 }
}
```

## Cancelling

Every call returns a `Handle`. Keep it if you may want to stop the request:

```cpp checked
dil::net::Handle search;

void type_ahead(const std::string& q)
{
    search.cancel();                    // the previous search is no longer wanted
    search = dil::net::get("https://example.com/search?q=" + dil::net::percent_encode(q),
                           [](const dil::net::Response& r) { screen.set_payload(r.text()); });
}
```

A cancelled request's handler still runs, once, with `error == Cancelled`.

## Common mistakes

- **Every request fails on the phone but works in the preview.** The
  `INTERNET` permission is missing from the manifest.
- **`http://` addresses fail with `Unsupported`.** DIL refuses unencrypted
  traffic unless the request's `tls.allow_cleartext` says otherwise (and on
  Android the manifest must allow it too). Use `https://`.
- **Calling `dil::net::send(request)` (with no handler) from a handler.** That
  is the *waiting* form: it freezes the app until the server answers. It is
  meant for background tasks, which have a thread of their own.

## Going further

- `samples/fetch` — five pages covering the whole module
- [Declared requests](09-declared-requests.md) — describe your API in a file,
  and call it with no C++
- [Networking reference](../../dil/README.md#networking) — cookies, TLS pinning,
  the HTTP cache, WebSocket, TCP, UDP

## Next

[8. JSON](08-json.md)
