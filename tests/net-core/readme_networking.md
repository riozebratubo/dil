## Networking

`dil::net` is an HTTP client for a DIL app: `dil/net/dil_net.h` is the whole
API, and it is reached from C++ -- a `native { }` block, a `bind`, or an app's
own code -- rather than from an element. On the phone it is `java.net.URL` and
`HttpURLConnection` over plain JNI, so there is no `.java`, no `classes.dex` and
no JDK involved in making a request, and the manifest's `android:hasCode="false"`
stays true. In the desktop preview it is WinHTTP, honouring the same API down to
pinning and a private CA, so a screen that fetches previews with real data.

All an app adds to its manifest is what it needs:

```xml
<uses-permission android:name="android.permission.INTERNET" />
<uses-permission android:name="android.permission.ACCESS_NETWORK_STATE" />
```

-- the second only if it asks what the network *is*; without it the answer is
"unknown" and requests still work.

Four things hold everywhere in this module, and the rest of the section is
detail on top of them:

- **Async by default.** Every call returns at once, having put the request on a
  small worker pool.
- **One thread rule.** Every callback `dil::net` makes -- the handler, progress,
  a chunk of a streamed body, a change of network -- runs on the **frame
  thread**, in order, at the top of the next frame drawn. Writing a screen's
  property from one is as ordinary as writing it from an `onClicked`. The single
  exception is a `BodySource`, which is a pull and runs where the bytes go out.
- **Nothing throws.** The device runtime is built `-fno-exceptions`, so a
  failure is a value: `Response::error`, an enum, with `Response::message`
  saying what the platform said.
- **Pay for what you use.** The module is split across translation units, and an
  app that never names `dil::net` links none of it -- no HTTP, no worker pool,
  no JNI networking glue. One that names `get()` and nothing else links no
  cookie jar, no multipart and no `Client`.

`samples/fetch` is the worked example: five pages over the whole of this
section, running the same code on the phone and in the preview.

### A request

```cpp checked
dil::net::get("https://example.com/status", [](const dil::net::Response& r) {
    if (r.ok())
        printf("%d, %zu bytes\n", r.status, r.size());
    else
        printf("%s\n", r.summary().c_str());
});
```

The free functions cover what most code does:

| | |
| --- | --- |
| `get(url, done)`, `get(url, headers, done)` | a GET, with headers if it needs them |
| `head(url, done)`, `del(url, done)` | a HEAD and a DELETE |
| `post(url, body, content_type, done)` | and `put`, `patch`, the same shape |
| `download(url, path, done, progress)` | straight to a file, with a bar |
| `upload(url, path, content_type, done, progress)` | a file as the body |
| `send(request, done)` | anything the others do not say |
| `send(request)` | **synchronous**, on the calling thread |

Start them from the frame thread -- which is where a screen starts one. The
synchronous `send()` is the escape hatch for code that is already on a thread of
its own; called on the frame thread it stops the app, frames and input included,
for as long as the server takes.

Anything the free functions do not say is said by writing the request out.
`Request` is a plain struct with chainable setters, so it reads as one
expression:

```cpp checked
std::string note = "{\"text\":\"from DIL\"}";

dil::net::Request r(dil::net::Method::Post, "https://example.com/notes");
r.header("Accept", "application/json")
 .content(note, "application/json")
 .param("draft", "1")
 .timeout(5000, 20000)
 .retries(2);

dil::net::send(r, [](const dil::net::Response& done) {
    printf("%s\n", done.summary().c_str());
});
```

| field | |
| --- | --- |
| `method`, `url`, `headers`, `body` | what goes out; `body` is a `std::string` holding bytes, zeroes included |
| `connect_timeout_ms`, `read_timeout_ms` | 15 s and 30 s. The read timeout is the longest gap between two pieces of the answer, not a deadline for the transfer |
| `follow_redirects`, `max_redirects` | DIL's own, not the platform's -- see below |
| `proxy` | `"host:port"`; empty means whatever the system says |
| `use_cookies` | does nothing until `cookies::enable()` |
| `retry`, `tls` | their own structs, below |
| `on_chunk`, `download_to`, `upload_from`, `body_source`, `body_length` | streaming, below |
| `on_progress` | how far along, below |

and the setters `header()`, `content()`, `param()`, `form()`, `basic()`,
`bearer()`, `timeout()`, `retries()` and `pin()`.

**Redirects are followed here rather than by the platform.** A backend performs
one hop and returns the 3xx as it stands; `dil_net.cpp` reads the `Location`,
resolves it against the URL it asked for and goes again. So `http` to `https` is
followed, a POST answered with 301, 302 or 303 continues as a GET with no body
-- what every browser does -- `max_redirects` means the same thing on every
platform, and `Response::url` is where the answer really came from.

**URLs** are parsed for DIL's own questions, and are also usable on their own:

```cpp checked
dil::net::Url u;
if (dil::net::Url::parse("https://example.com/v1", u))
{
    u.add_param("q", "a b&c");          // escaped: q=a%20b%26c
    printf("%s %s\n", u.origin().c_str(), u.str().c_str());
}

dil::net::Url next;
dil::net::Url::resolve(u, "../v2/items", next);   // RFC 3986
```

`percent_encode()`, `percent_decode()`, `query_string()`, `base64_encode()` and
`base64_decode()` are beside them.

### What comes back

```cpp checked
void arrived(const dil::net::Response& r)
{
    if (r.failed())                       // no answer at all
        screen.set_outcome(dil::net::error_name(r.error) + (": " + r.message));
    else
        screen.set_outcome(r.summary());  // "200 OK"

    screen.set_bytes((int)r.size());
    screen.set_payload(r.text());
}
```

| | |
| --- | --- |
| `status`, `status_text` | the status line; 0 when there was no answer |
| `headers` | ordered, looked up without case, `all()` for a name that repeats |
| `body`, `text()`, `data()`, `size()` | the bytes, whole -- empty when the body was streamed |
| `error`, `message` | why there was no answer; `Error::None` otherwise |
| `url`, `elapsed_ms` | where it came from after redirects, and how long it took |
| `downloaded`, `uploaded`, `attempts` | what moved, and how many tries it took |
| `saved_to` | the file, when `download_to` was set and the write worked |
| `peer_pin` | the server's own pin, when `Tls::report_peer_pin` asked |
| `ok()`, `failed()`, `summary()`, `json()` | |

**A 404 is not an error.** A server that answered has `error == Error::None` and
a status; `ok()` is false because of the status. `failed()` means there was no
answer at all, and `Error` says which kind: `BadUrl`, `Offline`, `Resolve`,
`Connect`, `Timeout`, `Tls`, `Io`, `TooManyRedirects`, `Cancelled`,
`Unsupported`, `Internal`. `error_name()` spells one in a word for a screen or a
log, and `summary()` is the one line worth showing either way.

### Where a handler runs, and when a frame is drawn

A worker puts the finished response on a queue and calls `dil::wake_host()`. The
host wakes, starts a frame, and runs `dil::run_frame_tasks()` at the top of it
-- before the app's per-frame callback and before the screen is built -- which
is where the handler is called. So:

- a handler runs on the frame thread, and may write the screen's properties, push
  a model, start another request;
- what it writes is in **that** frame, not the one after it;
- an app that is otherwise idle draws **no** frames while the request is in
  flight and exactly **one** when it lands.

That last one is worth watching: `samples/fetch`'s toolbar counts frames, and
its "Slow GET" takes three seconds, during which the count stands still.

`dil::net::pump()` is what `run_frame_tasks()` calls, and nothing in an app has
to call it. A host of its own -- something other than `dil::Application` and
`dil-preview` -- calls `dil::run_frame_tasks()` at the top of each frame and
installs a wake hook; see
[When to draw the next frame](#when-to-draw-the-next-frame).

`dil::net::in_flight()` is how many requests are queued or running and have not
reached their handler yet, readable at any moment, which is what a spinner binds
to.

### A handle: status, progress and cancelling

Every call gives back a `Handle`: a small, copyable, reference-counted name for
one request. Dropping every copy does not cancel anything -- the call holds a
reference of its own until it is finished -- so code that only wants the handler
may ignore it.

```cpp checked
// The one thing a screen cannot hold for itself: the request in flight.
dil::net::Handle transfer;

void start()
{
    transfer = dil::net::download("https://example.com/big.bin", "/data/big.bin",
        [](const dil::net::Response& r) {
            screen.set_busy(false);
            screen.set_outcome(r.summary());     // "cancelled: ..." if it was
        },
        [](const dil::net::Progress& p) {
            screen.set_progress(p.fraction());   // -1 when there is no total
        });
    screen.set_busy(true);
}

void cancel()
{
    transfer.cancel();
}
```

| | |
| --- | --- |
| `status()` | `Idle`, `Queued`, `Running`, `Finished` |
| `finished()` | the answer is there -- true from the moment the worker ended, before the frame that runs the handler |
| `response()` | it, once finished; a default `Response` until then |
| `progress()` | how far along, right now |
| `cancel()`, `cancelling()` | |
| `valid()`, `operator bool` | whether it names a request at all |

**Cancelling finishes the request exactly once.** A request still in the queue
never starts; one already on the wire is broken out of its blocking read -- on
Android by closing the connection under the worker, on Windows by the async
WinHTTP call the backend makes for this reason. Either way the handler still
runs, on the frame thread, with `Error::Cancelled`, so a screen that clears
`busy` there needs no second path. It is idempotent, harmless after the answer
landed, and called from the frame thread.

`Progress` carries `sent`, `to_send`, `received`, `to_receive` and `attempt`,
with `fraction()` giving 0..1 for whichever half is moving and **-1** when the
total is not known -- which is when a bar should go indeterminate rather than
lie. A progress handler is coalesced to the latest value per frame drawn, so a
fast connection cannot outrun the screen.

### A client

Everything a group of requests to the same place has in common. It holds no
connections of its own -- the pool is the process's -- so it is cheap to make,
to copy, and to keep in an app's state beside the screen.

```cpp checked
dil::net::Client api("https://example.com/v1/");

void configure()
{
    api.agent("MyApp/1.0")
       .header("Accept", "application/json")
       .bearer("a-token")
       .timeout(5000, 15000)
       .retries(2);
}

void refresh()
{
    api.get("users/42", [](const dil::net::Response& r) {   // resolved against base_url
        screen.set_payload(r.text());
    });
}
```

A request made through it keeps whatever it set for itself and takes the rest
from the client; `apply(Request&)` does that filling in for a caller that wants
to see the result or send it another way. `base_url`, `headers`, `user_agent`,
`proxy`, the timeouts, `follow_redirects`, `max_redirects`, `use_cookies`,
`retry` and `tls` are all fields, and `get`, `head`, `del`, `post`, `put`,
`patch` and `send` are all there.

### Bodies: forms, multipart and auth

```cpp checked
dil::net::Fields fields;
fields.push_back({ "name", "Ada" });
fields.push_back({ "note", "from DIL" });

dil::net::Request r(dil::net::Method::Post, "https://example.com/sign-up");
r.form(fields)                       // application/x-www-form-urlencoded
 .basic("ada", "hunter2");           // Authorization: Basic ...

dil::net::send(r, [](const dil::net::Response&) {});
```

`form()` escapes both sides and sets the content type; `basic()` and `bearer()`
set the header, and `basic_auth()` / `bearer_auth()` give the value on its own
for code that puts it somewhere itself.

`multipart/form-data` is what a file-upload form sends:

```cpp checked
dil::net::Multipart m;
m.field("note", "from DIL")
 .file("photo", "/data/photo.png", "image/png");

dil::net::Request r(dil::net::Method::Post, "https://example.com/upload");
m.apply(r);                          // content type, body source and length

dil::net::send(r, [](const dil::net::Response&) {});
```

A file part is **read as it is sent** rather than loaded first, so the body may
be far larger than memory -- and the length is still exact, so the server gets a
`Content-Length` and a progress bar gets a total. `bytes()` sends data already in
hand as a file part; an empty content type is guessed from the extension.

### Downloads, uploads and streaming

Three ways for a body not to sit in memory, all of them on `Request`:

| | |
| --- | --- |
| `download_to` | the answer is written to that file as it arrives; `Response::body` stays empty and `saved_to` names the file |
| `on_chunk` | the answer in pieces, in order, **on the frame thread** |
| `upload_from`, `body_source`, `body_length` | the request's body pulled from a file or a callback |

```cpp checked
dil::net::Request r(dil::net::Method::Get, "https://example.com/events");

r.on_chunk = [](const uint8_t* data, size_t n) {
    screen.set_payload(std::string((const char*)data, n));   // frame thread
};
r.on_progress = [](const dil::net::Progress& p) {
    screen.set_progress(p.fraction());
};

dil::net::send(r, [](const dil::net::Response& done) {
    screen.set_outcome(done.summary());      // body is empty; `downloaded` is not
});
```

A chunk handler that cannot keep up makes the **worker** wait rather than the
queue grow: about a megabyte of slack, then the reader slows to the screen's
speed. A partial download is removed rather than left to be mistaken for the
whole thing.

`BodySource` is the one callback that does **not** run on the frame thread: it
is a pull, and a pull that waited for a frame would hold a connection open
across it. Fill up to `cap` bytes, return how many, return 0 to end it, and do
not touch a screen from inside it. `upload_from` and `Multipart::file()` need no
such care -- they are files, and DIL reads them.

### Retrying

Off unless asked for, and then only over the failures worth repeating: a
connect, a timeout, a broken connection, and the statuses a server uses to say
"not now" -- 408, 425, 429, 502, 503 and 504. A 4xx that means what it says is
left alone, and so is any answer to a request that is not idempotent, unless
`idempotent_only` is cleared.

```cpp checked
dil::net::Request r(dil::net::Method::Get, "https://example.com/flaky");
r.retry.attempts           = 3;      // extra tries after the first
r.retry.initial_backoff_ms = 500;    // then 1 s, then 2 s
r.retry.multiplier         = 2.0;
r.retry.max_backoff_ms     = 30000;
r.retry.jitter             = true;   // so a fleet does not synchronise

dil::net::send(r, [](const dil::net::Response& done) {
    printf("took %d tries\n", done.attempts);
});
```

A `Retry-After` in seconds wins over the backoff. A body pulled from a
`BodySource` that cannot be rewound is never replayed.

### Cookies

One jar for the process, as a browser has one, and DIL's own rather than the
platform's: the same code stores and sends cookies on the phone and in the
preview, and persisting it is one value in the settings store rather than a walk
through a Java `CookieStore`. Nothing happens until `enable()` -- and an app
that never calls it links none of this.

```cpp checked
void session()
{
    dil::net::cookies::enable(true);     // true: kept in the settings store

    printf("%zu cookies\n", dil::net::cookies::count());
    for (const dil::net::cookies::Cookie& c : dil::net::cookies::all())
        printf("%s=%s for %s%s\n", c.name.c_str(), c.value.c_str(),
               c.domain.c_str(), c.session() ? " (session)" : "");
}
```

With `enable(true)` the jar is loaded from the settings store at once and
written back whenever it changes, so a login survives the app being killed;
`dil::settings::open()` must have happened first, which the host does before it
builds the screen. Domains, paths, `Secure`, `Max-Age` and `Expires` are all
honoured, `clear()` and `clear_session()` empty it, and `header_for(url)` and
`set_from(url, line)` are there for code doing its own thing.

### TLS: pinning, a private CA, and cleartext

```cpp checked
dil::net::Request r(dil::net::Method::Get, "https://example.com/");
r.pin("sha256/47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuFU=");
dil::net::send(r, [](const dil::net::Response&) {});

// How an app learns the pin it is going to pin, rather than being told it.
dil::net::Request ask(dil::net::Method::Head, "https://example.com/");
ask.tls.report_peer_pin = true;
dil::net::send(ask, [](const dil::net::Response& done) {
    printf("%s\n", done.peer_pin.c_str());       // "sha256/..."
});
```

A pin is `"sha256/<base64>"` of the leaf's public key -- which survives the
certificate being renewed with the same key -- or `"cert-sha256/<base64>"` of
the whole leaf. The connection is kept only if the server's leaf matches one of
them, and a wrong pin is `Error::Tls`.

The check happens **the moment the handshake is done**, before a byte of the
request body is written or of the answer is read. It is not a trust manager
inside the handshake, which would need Java source `dil::net` does not have, so
a pinned request does complete its handshake with a server it will then refuse.

`Tls::ca_pem` trusts a PEM certificate **instead of** the system store for that
request -- what a private CA or a test server needs -- and it replaces rather
than adds on both platforms. Plain `http://` is refused with
`Error::Unsupported` unless `Tls::allow_cleartext` says otherwise; on Android
the manifest's `usesCleartextTraffic` and the network security config have a say
on top of that, and the stricter of the two decides.

### What the network is doing

`status()` answers whether there is a network, whether it costs money, and what
kind it is. It is informational on purpose: a request is never refused because
this said offline, and the answer is stale the instant it is read -- so it is
what a screen *says*, not what code decides on.

```cpp checked
void watch()
{
    dil::net::watch_status([](const dil::net::Reachability& n) {
        screen.set_netStatus(n.summary());   // "wifi", "cellular, metered", "offline"
        screen.set_online(n.online);
    });
}
```

`Reachability` carries `online`, `metered`, `transport` (`Wifi`, `Cellular`,
`Ethernet`, `Bluetooth`, `Vpn`, `Other`, `None`, `Unknown`), `known` -- false
when nothing could be asked, which is when `online` is a guess -- and
`simulated`. Two answers that say the same three facts are the same answer.

`status()` reads what the watcher last saw, so it costs nothing in a `bind`.
`watch_status()` returns a number for `unwatch_status()` and calls the handler
once straight away, so a screen has something to show before anything moves;
handlers run on the frame thread and only when the answer actually **changed**.
`simulate_status()` and `use_real_status()` are what the preview panel's
network buttons do, and what a test uses to take the machine out of the
question.

Underneath, nothing polls where the platform will say. On Windows
`NotifyIpInterfaceChange` wakes a re-read of the Network List Manager. On
Android the platform says nothing an app may hear without a Java class -- a
`NetworkCallback` is abstract, so registering one needs a subclass and a
subclass needs a dex -- and a recent Android will not let an app bind the
kernel's netlink route socket either, though DIL tries and uses it where a
kernel allows it. What is left is asking every two seconds, **and only while the
app is on screen**: off screen the thread parks on an untimed wait and costs
nothing, and coming back is an immediate re-read, so an app returning from the
background shows the right network on its first frame.

Android needs `ACCESS_NETWORK_STATE` for any of it. Without it the answer is
`Unknown` with `online` true, so a screen shows nothing rather than something
wrong.

### Reaching it from a .dil

There is no `HttpRequest` element. A screen reaches the network through
[Native C++](#native-c) and `bind`, which is enough for the whole API and is
what the declarative layer over it is being written on top of:

```dil
native {
#include "dil/net/dil_net.h"
}

Now : VerticalLayout {
    id: page

    property string url:     "https://example.com/now"
    property bool   busy:    false
    property string outcome: ""
    property string body:    ""

    // Readable at any moment, so a binding may watch the module itself.
    property int inFlight: 0 bind "dil::net::in_flight()"

    padding: 16
    spacing: 8

    function fetch() native {
        self.set_busy(true);
        auto* screen = &self;
        dil::net::get(self.url(), [screen](const dil::net::Response& r) {
            screen->set_busy(false);
            screen->set_outcome(r.summary());
            screen->set_body(r.text());
        });
    }

    Button {
        text: "Now"
        enabled: !page.busy
        onClicked: { page.fetch() }
    }
    Text { text: page.busy ? "fetching..." : page.outcome }
    Text { width: fill; wrapMode: Text.WordWrap; text: page.body }
}
```

The body takes the address of `self` and captures that: the handler runs later,
on a frame of its own, so the capture has to name something that will still be
there -- and a DIL screen lives for the process, so the pointer never dangles.
`set_<name>()` is the generated setter, which ORs the dirty mask, so the binding
on `busy`, the text that reads `outcome` and everything downstream of them is
recomputed in the frame the handler ran in.

An app of any size puts those bodies in a header of its own instead, as
`samples/fetch` does in `fetch_app.h`, and writes one line in the `.dil`:

```dil fragment
function fetch() native { app::fetch(self); }
```

A `native` function that a **binding** calls must declare what it reads with
`reads(...)`, and is const. A function reached from a handler, which is what
starts a request, needs no list.

### JSON

`dil::json` (`dil/json/dil_json.h`) is enough JSON to talk to an API and no
more: parse text into a value, read what is in it, build one, print it back. It
is one translation unit, and `Response::json()` is another, so an app that
fetches without parsing links no parser and one that parses without fetching
links no network.

```cpp checked
void landed(const dil::net::Response& r)
{
    dil::json::Error err;
    const dil::json::Value doc = r.json(&err);
    if (!err.ok())
    {
        screen.set_outcome(err.summary());          // "3:17: expected ',' or '}'"
        return;
    }

    screen.set_title(doc["slideshow"]["title"].to_string());
    screen.set_author(doc["slideshow"]["author"].to_string("unknown"));
    screen.set_count((int)doc["slideshow"]["slides"].size());

    for (const dil::json::Value& slide : doc["slideshow"]["slides"])
        printf("%s\n", slide["title"].to_string().c_str());
}
```

**One value type does everything.** A `Value` is null, a bool, an int64, a
double, a string, an array or an object; it owns what is under it and copies and
moves like any other value, and the same type that comes out of `parse()` goes
into `dump()`. An object keeps the order it was parsed in; a lookup is a
backwards scan, so a duplicate name behaves as a browser's `JSON.parse()` leaves
it.

**Reading never fails, and never creates.** A name that is not there, or one
holding the wrong kind of thing, reads as the default:
`doc["a"]["b"].to_int(-1)` is `-1` whether `a` is missing, is a string, or is an
object with no `b`, and nothing in between has to be checked. That is the
**const** `operator[]`; the non-const one is the one that builds, which is why a
document being read is held as a `const Value` -- as `parse()` and
`Response::json()` hand it over.

| | |
| --- | --- |
| `type()`, `is_null()` … `is_object()`, `operator bool` | what it is |
| `to_bool()`, `to_int()`, `to_double()`, `to_string()`, `str()` | each taking the default to read as |
| `size()`, `empty()`, `has()`, `get()`, `at()`, `members()`, `begin()`/`end()` | arrays and objects |
| `make_object()`, `make_array()`, `set()`, `push_back()`, `remove()`, `clear()`, `reserve()` | building one |
| `dump(indent)`, `dump_to()` | 0 for one line, more to pretty-print |

**Numbers keep their kind.** An integer literal with no fraction and no exponent
that fits in an `int64` stays one, so a nineteen-digit id survives a round trip
exactly rather than landing on its nearest double. Anything else is a double,
printed back with the shortest text that reads as the same number, and with a
`.0` kept so that a double stays a double. `to_int()` and `to_double()` convert
either way, so a screen never has to know which the server sent.

```cpp checked
void post_one()
{
    dil::json::Value body = dil::json::object();
    body["from"]          = "DIL";
    body["version"]       = 13;
    body["exact"]         = 9007199254740993ll;    // comes back unchanged
    body["tags"].push_back("net");
    body["tags"].push_back("json");
    body["user"]["name"]  = "Ada";                 // makes the object on the way

    dil::net::post("https://example.com/echo", body.dump(), "application/json",
                   [](const dil::net::Response& r) {
                       screen.set_payload(r.json().dump(2));   // pretty
                   });
}
```

**Parsing is strict and says where it stopped.** RFC 8259 exactly: no leading
zeros, no `NaN` or `Infinity`, no comment and no trailing comma, control
characters in a string escaped, `\u` surrogates paired, and UTF-8 validated on
the way in -- an overlong spelling, a lone surrogate or anything past U+10FFFF
is refused rather than passed on to bite a renderer later. `Error` carries a
line, a column, an offset and a message. `Options` turns on the two relaxations
a hand-written file wants (`comments`, `trailing_commas`) and caps `max_depth`
(128), which is what a hostile document meets instead of the stack.

```cpp checked
void load(const std::string& text)
{
    dil::json::Options relaxed;        // for a file a person wrote, not a server
    relaxed.comments        = true;
    relaxed.trailing_commas = true;

    dil::json::Value config;
    dil::json::Error err;
    if (!dil::json::parse(text, config, &err, relaxed))
        printf("%s\n", err.summary().c_str());
}
```

`Response::json()` parses every time it is called and keeps nothing, so a
handler that wants the value twice keeps what it got. Turning an array into
typed rows a view repeats is a loop over it into a
[`dil::VecModel<T>`](#models) -- twenty lines in
`samples/fetch/fetch_json.cpp`, which is the honest measure of what a screen
needs doing for it.

### The ground for a declarative layer

v13 stops at the C++ API. The declarative layer over it -- an element a `.dil`
writes instead of a `native` block -- is being written on top of what follows,
so this is the part of `dil::net` that is a promise rather than an
implementation detail.

**Every fact about a request is readable, not only deliverable.** Nothing has to
be learned from a callback:

| what a wrapper wants | where it is |
| --- | --- |
| is it running, queued, done | `Handle::status()`, `Handle::finished()` |
| the answer | `Handle::response()` -- a default `Response` until it is there |
| how far along | `Handle::progress()`, the same value a progress handler is given |
| was it cancelled | `Handle::cancelling()` |
| is anything in flight at all | `dil::net::in_flight()` |
| what the network is | `dil::net::status()` -- a read of what the watcher last saw |
| how many cookies | `dil::net::cookies::count()` |

All of them are cheap and none of them allocates on the happy path, so a
property may be `bind`-ed straight to one and polled once per frame drawn:

```dil fragment
property int  inFlight: 0     bind "dil::net::in_flight()"
property int  cookies:  0     bind "(int)dil::net::cookies::count()"
property bool online:   true  bind "dil::net::status().online"
```

**A handle is a stable name for one request.** It is refcounted and copyable;
dropping every copy does not cancel or free anything, because the call holds a
reference until it is finished. So a wrapper may keep one in an element, copy it
into a closure, hand it to a screen and compare two of them, and a request that
outlives the element that started it still finishes cleanly.

**Every completion is on the frame thread, in order, through one queue.** The
handler, progress and a streamed chunk all arrive at the top of a frame, before
the screen is built. A wrapper therefore needs no thread of its own, no lock
around the state it publishes, and no "post this back to the UI thread" step.
The one thing it must not do is start a request from another thread: that is
where the frame-task hook is installed.

**What a wrapper must do to keep a screen's bindings dirty.** Writing an element
field directly bypasses DIL -- nothing that reads the property is recomputed.
There are exactly two ways to make a change visible, and a wrapper uses both:

1. **Call the generated setter** (`self.set_status(...)`, `screen->set_busy(false)`)
   from inside the handler. That ORs the property's transitive dirty mask, and
   because the handler ran at the top of the frame, everything downstream is
   recomputed in the same frame. This is the path for anything event-shaped: the
   answer landing, an error, a transfer being cancelled.
2. **`bind` a property to a value that is readable at any moment**, from the
   table above. `sync()` reads it once per frame drawn and calls the setter only
   when the value actually changed, so a bound property that sits still costs one
   comparison. This is the path for anything continuous: progress, in-flight
   counts, the network.

A `bind` is only read in a frame that is *drawn*, which is the other half of the
contract: `dil::net` already calls `dil::wake_host()` for every event it queues,
so the frame that shows a change happens without the wrapper asking for it. A
wrapper that computes something a request did *not* tell it about -- a timeout of
its own, say -- asks with `dil::want_next_frame()`.

**Rows are a model, not a property.** An array from a response becomes a
`dil::VecModel<Row>` the C++ side owns and the screen names with
`property model<Row> rows bind "..."`; one `assign()` is one notice, and the view
makes its rows again rather than working out what changed. See
[Models](#models).

### What it costs, and what it logs

```
adb shell setprop debug.dil.net 1
adb logcat -s dilnet
```

Every request logs the method and URL going out, any redirect it followed, any
retry it waited for, and the status, the size and the time coming back.
`dil::net::set_logging(true)` turns it on regardless of the property, on either
platform. `set_max_workers(n)` says how many requests may be on the wire at once
(4 by default); workers are made as they are needed and go away after a while
idle.

An app that makes no request pays **nothing**. The demo, notes and blank rebuild
to the same APK byte for byte with `dil::net` and `dil::json` in the tree, and
the check is the symbol table rather than a size that might have moved for
another reason: `llvm-nm` finds **0** `dil::net` and **0** `dil::json` symbols
in each of the three, and 268 and 37 in `samples/fetch`.

Within an app that does fetch, the split is by translation unit, so a feature
not used is a line that is not there. `tools/size-report.ps1` on `samples/fetch`
-- which uses everything but `Client` -- reads:

```
other: dil_net                     14,460     the core: URLs, redirects, retries,
                                              cancellation, streaming, the pool
other: dil_net_android             12,176     HttpURLConnection over JNI
other: dil_json                     6,756     the value, the parser, the printer
other: dil_net_cookies              5,056     the jar
other: dil_net_status_android       1,880     ConnectivityManager
other: dil_net_status                 728     reachability, the portable half
other: dil_net_body                   524     forms, multipart, auth
other: dil_json_net                   324     Response::json()
```

`dil_net_client` is absent from that list because the sample never makes a
`Client`. An app that calls `get()` and nothing else links the core and the
backend alone.

