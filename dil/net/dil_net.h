// dil::net -- HTTP, for a DIL app.
//
// A complete client over whatever the platform already has: on Android that is
// java.net.HttpURLConnection reached by plain JNI, so there is no Java source,
// no classes.dex and no JDK needed to make a request, and the manifest's
// android:hasCode="false" stays true. All the app adds is the INTERNET
// permission.
//
//     dil::net::get("https://example.com/api", [](const dil::net::Response& r) {
//         if (r.ok())
//             printf("%d %s\n", r.status, r.text().c_str());
//     });
//
// Async by default. The request runs on a worker; the handler runs on the
// frame thread, at the top of the next frame, so it may touch a screen -- set
// a property, push a model, whatever -- exactly as a handler inside build()
// may. An idle app draws nothing while the request is in flight and exactly
// one frame when it lands: the worker calls dil::wake_host() and the loop
// takes it from there.
//
// One thread rule, for everything: every callback dil::net makes -- the
// handler, progress, a chunk of a streamed body -- runs on the frame thread,
// in order, through the same queue. The single exception is a BodySource, a
// callback the request pulls its body *from*, which has to run where the bytes
// are going out; it says so where it is declared.
//
// Nothing here throws. The runtime is built -fno-exceptions, so every failure
// is a value: Response::error, an enum, with Response::message saying what the
// platform said.
//
// Pay for what you use: the module is split across translation units -- the
// core, the Client, the cookie jar, the body builders, the platform backend --
// and an app that never names dil::net links none of it. An app that names
// get() and nothing else links no cookie jar, no multipart and no Client.
//
// Every platform DIL runs on has a backend: java.net.HttpURLConnection on the
// phone, WinHTTP in the desktop preview. The same screen fetches the same URL
// in both, and status() says what the network under it is doing.
//
// A JSON body is dil::json's, which Response::json() reaches; see
// dil/json/dil_json.h.
//
// Deliberately not here: a declarative element. A .dil reaches the network
// through `native { }` and `bind`, and the declarative layer over it is being
// written on top of this API. What that layer needs, this API promises:
// completions on the frame thread, a stable handle per request, and status,
// progress and the response readable as plain values at any moment rather than
// only through a callback.
#pragma once

#include <stdint.h>
#include <stdio.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace dil {

// For Response::json(). Declared rather than included: dil_net.h is what every
// app that fetches includes, and the JSON module is not part of what it costs
// them -- Response::json() is defined in a translation unit of its own, which
// the linker pulls in only for an app that calls it.
namespace json {
class Value;
struct Error;
}

namespace net {

// A cookie jar of the app's own -- see "Cookies" below. Declared here because a
// Request may name one.
namespace cookies {
class Jar;
}

//-----------------------------------------------------------------------------
// Methods
//-----------------------------------------------------------------------------

enum class Method
{
    Get,
    Head,
    Post,
    Put,
    Patch,
    Delete
};

// "GET", "HEAD", ... -- what goes on the wire.
const char* method_name(Method m);

// GET, HEAD, PUT and DELETE: the ones a server is entitled to see twice. What
// Retry will replay unless it is told not to care.
bool method_is_idempotent(Method m);

//-----------------------------------------------------------------------------
// Errors
//-----------------------------------------------------------------------------
//
// Why a request did not come back with a response. A server that answered 404
// is not an error: that is Error::None with status 404, and ok() is false
// because of the status. An error means there was no answer at all.

enum class Error
{
    None = 0,
    BadUrl,            // not a URL, or a scheme with no backend
    Offline,           // the device has no network at all
    Resolve,           // the host does not resolve
    Connect,           // it resolves but refuses, or is unreachable
    Timeout,           // the connect or the read timeout ran out
    Tls,               // the handshake, the certificate, the hostname or a pin
    Io,                // the connection failed partway through
    TooManyRedirects,  // more than Request::max_redirects
    Cancelled,         // Handle::cancel(), before the answer was whole
    Unsupported,       // the backend cannot do this -- see the message
    Internal           // DIL's own fault; the message says where
};

// "timeout", "tls", ... -- short, lower case, for a log or a screen.
const char* error_name(Error e);

//-----------------------------------------------------------------------------
// Odds and ends
//-----------------------------------------------------------------------------

// Percent-escape everything that is not unreserved (RFC 3986): A-Z a-z 0-9 and
// the characters in `keep`. The default keeps exactly the unreserved set, which
// is what a query value or a path segment wants.
std::string percent_encode(const std::string& s, const char* keep = "-_.~");
std::string percent_decode(const std::string& s);

// Base64, without line breaks. Here because three things want it -- basic
// auth, a certificate pin and a PEM certificate -- and none of them should
// carry its own.
std::string base64_encode(const std::string& bytes);
bool        base64_decode(const std::string& text, std::string& out);

// name=value&name=value, each side escaped. `+` is not used for a space;
// %20 is correct in a query and accepted everywhere.
using Fields = std::vector<std::pair<std::string, std::string>>;
std::string query_string(const Fields& fields);

//-----------------------------------------------------------------------------
// URLs
//-----------------------------------------------------------------------------

// A URL taken apart. DIL parses it for its own questions -- is this https,
// what host is this, resolve this redirect against that -- and hands the
// platform the whole string, which is what every backend wants anyway.
struct Url
{
    std::string scheme;     // lower case, without the ':'
    std::string user;       // rarely set; from scheme://user:password@host
    std::string password;
    std::string host;       // lower case; an IPv6 literal keeps its brackets
    int         port = 0;   // 0 means the scheme's default
    std::string path;       // "/..."; "/" when the URL had none
    std::string query;      // without the '?'
    std::string fragment;   // without the '#'

    // False for anything that is not <scheme>://<host>... -- which includes a
    // relative reference; resolve() is for those.
    static bool parse(const std::string& text, Url& out);

    // `ref` against this URL, as RFC 3986 section 5.2 resolves it: an absolute
    // URL replaces it, "//host/x" keeps only the scheme, a path starting with
    // '/' replaces the path, any other path is relative to the directory this
    // URL's path is in, and "." and ".." are flattened. A reference with no
    // path keeps this one's: "?q=2" brings a query of its own, "#top" keeps the
    // query too, and "" is this URL without its fragment. False for a
    // reference with another scheme and no "//host" ("mailto:x"), which no Url
    // can hold. What a redirect's Location needs, and what a Client's base URL
    // is for.
    static bool resolve(const Url& base, const std::string& ref, Url& out);

    bool empty() const { return host.empty() && scheme.empty(); }
    bool secure() const { return scheme == "https"; }
    int  effective_port() const;            // 443, 80, or the explicit one
    std::string str() const;                // put back together
    std::string origin() const;             // scheme://host[:port]

    // Add one query parameter, escaped, with the '&' if it is needed.
    void add_param(const std::string& name, const std::string& value);
};

//-----------------------------------------------------------------------------
// Headers
//-----------------------------------------------------------------------------
//
// An ordered list, looked up without case. Ordered because a response's are
// worth showing in the order they arrived, and because a header may legally
// appear more than once -- Set-Cookie does, and the jar reads every one.

class Headers
{
public:
    struct Entry
    {
        std::string name;
        std::string value;
    };

    void set(const std::string& name, const std::string& value);   // replaces every one
    void add(const std::string& name, const std::string& value);   // appends another
    void remove(const std::string& name);
    void clear() { entries_.clear(); }

    bool has(const std::string& name) const { return find(name) != nullptr; }

    // The first one of that name, or null / `fallback`.
    const std::string* find(const std::string& name) const;
    std::string        value(const std::string& name, const std::string& fallback = std::string()) const;

    // Every one of that name, in order.
    std::vector<std::string> all(const std::string& name) const;

    size_t       size() const { return entries_.size(); }
    bool         empty() const { return entries_.empty(); }
    const Entry& operator[](size_t i) const { return entries_[i]; }

    std::vector<Entry>::const_iterator begin() const { return entries_.begin(); }
    std::vector<Entry>::const_iterator end() const { return entries_.end(); }

    // Case-insensitive ASCII compare, which is what a header name is.
    static bool same_name(const std::string& a, const std::string& b);

private:
    std::vector<Entry> entries_;
};

//-----------------------------------------------------------------------------
// How far along
//-----------------------------------------------------------------------------

struct Progress
{
    int64_t sent       = 0;    // request bytes written so far
    int64_t to_send    = -1;   // how many there are, or -1 when not known
    int64_t received   = 0;    // response bytes read so far
    int64_t to_receive = -1;   // Content-Length, or -1 when the server did not say
    int     attempt    = 1;    // which try this is, with Retry
    int     status     = 0;    // the answer's status once its head is in; 0 before

    // 0..1 for whichever half is moving -- the download once bytes are coming
    // back, the upload before that -- or -1 when the total is not known, which
    // is when a screen wants an indeterminate bar.
    float fraction() const;
};

// Called on the frame thread, at most once per frame drawn: the value is the
// latest, not a queue of every step. Handle::progress() is the same value,
// readable at any moment.
using ProgressHandler = std::function<void(const Progress&)>;

// A piece of the response body, in order, on the frame thread. Setting one
// means the body is not kept: Response::body stays empty and the bytes are the
// app's to do something with.
using ChunkHandler = std::function<void(const uint8_t* data, size_t n)>;

// Where a request's body comes from when it is not a string: fill up to `cap`
// bytes and return how many, or 0 to end it.
//
// This one runs on the worker thread, not the frame thread -- it is a pull,
// and a pull that waited for a frame would hold a connection open across it.
// Do not touch a screen from here. Multipart::file() and Request::upload_from
// are the two that need no such care.
//
// A source that cannot go on -- a file it was to send is gone -- returns
// kBodyFailed: the request then fails with Error::Io instead of going out with
// a short body that the server would take as the whole of it.
using BodySource = std::function<size_t(uint8_t* buf, size_t cap)>;
constexpr size_t kBodyFailed = (size_t)-1;

// The answer, on the worker that fetched it, before the completion is queued
// for the frame thread. What it is for is turning bytes into something the
// frame thread can use without doing the turning there: parsing a megabyte of
// JSON and walking it into a struct is pure CPU over bytes nobody else can
// see, and a frame is a poor place for it.
//
// It runs exactly once, on the worker thread (or on the calling thread for the
// synchronous send), whether the request worked or failed, and whatever it
// leaves in the Response is what the handler sees -- so it may also throw the
// body away once it has read it. Do not touch a screen from here, for the same
// reason a BodySource must not.
//
// This is what dil::net::req's mapping runs in, and it is the whole of the
// hook: the layer above keeps its own result beside the call.
struct Response;
using Transform = std::function<void(Response&)>;

//-----------------------------------------------------------------------------
// Retrying
//-----------------------------------------------------------------------------
//
// Off unless asked for. When it is on, only a failure worth trying again is
// tried again: a connect, a timeout or a broken connection, and the statuses a
// server uses to say "not now" -- 408, 425, 429, 502, 503 and 504. A 4xx that
// means what it says, and any answer at all to a request that is not
// idempotent, is left alone.

struct Retry
{
    int    attempts           = 0;       // extra tries after the first; 0 = none
    int    initial_backoff_ms = 500;
    double multiplier         = 2.0;     // each wait this much longer
    int    max_backoff_ms     = 30000;
    bool   jitter             = true;    // spread the waits, so a fleet does not sync up
    bool   respect_retry_after = true;   // a Retry-After in seconds wins over the backoff
    bool   idempotent_only    = true;    // false retries a POST too, which a server may see twice

    bool on() const { return attempts > 0; }
};

//-----------------------------------------------------------------------------
// TLS
//-----------------------------------------------------------------------------

struct Tls
{
    // Certificate pinning. Each entry is one of
    //
    //     "sha256/<base64>"        the SHA-256 of the leaf's public key (SPKI)
    //     "cert-sha256/<base64>"   the SHA-256 of the whole leaf certificate
    //
    // and the connection is kept only if the server's leaf matches one of
    // them. A public-key pin survives the certificate being renewed with the
    // same key, which is why it is the usual one.
    //
    // A wrong pin is Error::Tls, and the server that presented it has been
    // sent nothing -- not the body, and not the headers either, so an
    // Authorization or a Cookie never reaches it. On Android the pins are
    // checked by a trust manager inside the handshake (DilPinning, in DIL's
    // embedded dex); without that dex a pinned request with a body is refused
    // with Error::Unsupported, since the headers would otherwise go out
    // first. On Windows they are checked in WinHTTP's SENDING_REQUEST
    // callback, after the handshake and before the headers.
    std::vector<std::string> pins;

    // A PEM certificate to trust instead of the system's store: what a private
    // CA, or a test server with its own, needs. It replaces the system trust
    // store for this request rather than adding to it.
    std::string ca_pem;

    // Plain http:// is refused with Error::Unsupported unless this is set. On
    // Android the platform has a rule of its own on top of this one -- the
    // manifest's android:usesCleartextTraffic and the network security config
    // -- and it is the stricter of the two that decides.
    bool allow_cleartext = false;

    // Fill Response::peer_pin with the server's own "sha256/..." -- which is
    // how an app learns the pin it is going to pin. A few extra calls per
    // request, so it is asked for rather than always done.
    bool report_peer_pin = false;

    // Whether the server's certificate chain and name are checked at all.
    // False accepts whatever the server presents -- a self-signed certificate,
    // an expired one, one for another name -- and leaves `pins` as the only
    // check there is. That pairing is trust-on-first-use: ask once with
    // verify off and report_peer_pin on, show the person the certificate's
    // fingerprint, and from then on send verify off with that one pin, which
    // refuses every other certificate. Verify off with no pin trusts anyone,
    // a man in the middle included; an app should only do it on request.
    bool verify = true;

    bool empty() const
    {
        return pins.empty() && ca_pem.empty() && !allow_cleartext && !report_peer_pin && verify;
    }
};

//-----------------------------------------------------------------------------
// Answering a challenge
//-----------------------------------------------------------------------------
//
// Basic and Bearer are a header, and Request::basic() and bearer() put one
// there. Digest is not: it is an answer to a question the server has to ask
// first (RFC 7616), so what a request carries is the credentials and the
// promise to use them when a 401 comes back.
//
//     Digest  answers a `WWW-Authenticate: Digest` challenge, SHA-256 in
//             preference to MD5, qop=auth. calibre's content server uses it by
//             default over plain HTTP.
//     Any     answers whichever the server asks for -- Digest if it offers it,
//             Basic otherwise -- and sends nothing until it is asked, which is
//             for the authentication ask for an app.
//
// The answer is given once: a second 401 to it means the credentials are wrong
// and is the request's result. It is given only to the origin the request was
// made to, never to wherever a redirect leads. What was learnt from a challenge
// is kept per origin, so the requests that follow go out authorised at once
// and the server is asked once, not once per request.
//
// A request with an Authorization header of its own is left alone; it wins.
//
// Defined in dil_net_digest.cpp: an app that never sets one links none of it.

enum class AuthScheme
{
    None,
    Digest,
    Any
};

//-----------------------------------------------------------------------------
// The HTTP cache
//-----------------------------------------------------------------------------
//
// What a request wants of the cache, once cache::enable() has turned it on
// (before that there is no cache, and every mode is the network). The cache is
// DIL's own, on disk, a private cache in RFC 9111's sense -- the app's, not a
// proxy's -- and behaves the same on the phone and in the preview.
//
//   Default      HTTP's rules: a fresh stored answer is used as it is, a stale
//                one with a validator is revalidated (If-None-Match /
//                If-Modified-Since) and a 304 revives it, anything else goes
//                to the network; a cacheable answer is stored.
//   PreferCache  any stored answer, fresh or stale, without asking the server;
//                the network only when there is none. What an offline-first
//                screen shows before it refreshes.
//   CacheOnly    never the network: a stored answer, or Error::Offline with a
//                message saying it was not in the cache.
//   NetworkOnly  always the network, but a cacheable answer is still stored --
//                a pull-to-refresh.
//   NoStore      the cache is not consulted and nothing is stored.
//
// Only GET is served from the cache. A POST, PUT, PATCH or DELETE that
// succeeds throws away what was stored for its URL (and for its Location).

enum class CacheMode
{
    Default,
    PreferCache,
    CacheOnly,
    NetworkOnly,
    NoStore
};

//-----------------------------------------------------------------------------
// The request
//-----------------------------------------------------------------------------

struct Request
{
    Method      method = Method::Get;
    std::string url;
    Headers     headers;

    // The bytes to send, if any. A std::string because that is what holds
    // bytes here without a second vector type; it may hold zeroes. Ignored
    // when upload_from or body_source is set.
    std::string body;

    // Milliseconds. The connect timeout covers the handshake; the read timeout
    // is the longest gap allowed between two pieces of the answer, not a
    // deadline for the whole transfer. 0 means "no limit", which is the
    // platform's own default and rarely what anyone wants.
    int connect_timeout_ms = 15000;
    int read_timeout_ms    = 30000;

    // The read timeout in two phases, for a server that legitimately spends a
    // long time before it says anything and then talks steadily -- calibre
    // rewrites a book's metadata before it sends the first byte of the book,
    // which was measured at fifty seconds to two minutes.
    //
    //   first_byte_timeout_ms  how long the server may stay silent after the
    //                          request has been handed to it, until the status
    //                          line and headers arrive. The clock is held back
    //                          while the request body is still going up.
    //   stall_timeout_ms       once the answer has begun, the longest gap
    //                          allowed between two pieces of it.
    //
    // 0 means "read_timeout_ms" for that phase, so setting only one of them
    // changes only that phase. With either set, read_timeout_ms is not given to
    // the platform at all: the two phases replace it. A phase that runs out is
    // Error::Timeout, the same as a read timeout is. Enforced by dil::net
    // itself, above both backends, so it behaves the same on the phone and in
    // the preview. Setting one through phases() links the watchdog (see
    // dil_net_watchdog.cpp); an app that never does links none of it.
    int first_byte_timeout_ms = 0;
    int stall_timeout_ms      = 0;

    // A 3xx with a Location is followed, up to max_redirects of them, and the
    // Response says where it ended up (Response::url). Following is DIL's
    // rather than the platform's, so http -> https is followed too, and a
    // redirect that answers a POST with 301, 302 or 303 becomes a GET with no
    // body -- which is what every browser does and what servers expect.
    bool follow_redirects = true;
    int  max_redirects    = 10;

    // "host:port", or "http://host:port". Empty means whatever the system is
    // configured to use, which is what nearly every app wants. Credentials may
    // be written into it -- "http://user:password@host:port", escaped as a URL
    // escapes them -- which is the same as setting the two fields below.
    std::string proxy;

    // What to answer a proxy that says 407 Proxy Authentication Required:
    // Basic, Digest, NTLM (v2) or Negotiate (NTLM inside), whichever it asks
    // for, strongest first. "DOMAIN\\user" gives NTLM a domain. Nothing is sent
    // until the proxy asks, and only ever to the proxy -- never to the server
    // behind it. See also set_proxy_credentials(), which answers for every
    // request that names none here.
    //
    // On Windows it is WinHTTP that answers. On Android a request that carries
    // proxy credentials is not given to HttpURLConnection -- which can answer
    // a proxy only with Basic -- but goes out over DIL's own HTTP/1.1 client
    // on a plain socket, tunnelling with CONNECT for https: HTTP/1.1, one
    // connection per request, the same TLS options.
    std::string proxy_user;
    std::string proxy_password;

    // Windows only: answer a proxy that asks for NTLM or Negotiate with the
    // signed-in user's own credentials, as a browser on a company network does.
    // Off by default, since it tells the proxy who is signed in.
    bool proxy_system_credentials = false;

    // Send the jar's cookies for this URL, and keep the Set-Cookie that comes
    // back. With no cookie_jar, "the jar" is the process's, which does nothing
    // at all until cookies::enable().
    bool use_cookies = true;

    // Which jar: null is the process's; one from cookies::Jar::make() keeps
    // this request's cookies apart from every other jar's -- two accounts
    // signed in side by side, or a request that must not carry the app's
    // session. Shared, so the jar lives as long as a request still using it.
    std::shared_ptr<cookies::Jar> cookie_jar;

    // What this request wants of the HTTP cache -- see CacheMode. Nothing at
    // all until cache::enable().
    CacheMode cache_mode = CacheMode::Default;

    Retry retry;
    Tls   tls;

    // Answering a 401 -- see AuthScheme. Set through digest() or any_auth().
    AuthScheme  auth_scheme = AuthScheme::None;
    std::string auth_user;
    std::string auth_password;

    //-- streaming ------------------------------------------------------------

    // The response, in pieces, as it arrives, rather than whole at the end.
    // With one of these set Response::body stays empty. Retry stops applying
    // the moment a piece has reached on_chunk: it cannot be taken back the way
    // download_to's partial file can, so a later failure is the answer.
    ChunkHandler on_chunk;       // frame thread, in order
    std::string  download_to;    // a file path; the body is written straight to it

    // The request body from somewhere other than `body`.
    std::string upload_from;     // a file path, read as it is sent
    BodySource  body_source;     // worker thread -- see BodySource
    int64_t     body_length = -1;   // how long body_source's body is; -1 = chunked
    // A body that can be had again from its first byte: called (worker thread)
    // for a fresh BodySource at each send of it -- the first, a retry, a body a
    // 307/308 or an answered 401/407 sends again -- in place of body_source,
    // which is then only what says the body is streamed. A Request sent twice,
    // or two copies of it at once, each send the whole body. Multipart sets it;
    // without it a streamed body goes out once and those cases take the first
    // answer.
    std::function<BodySource()> body_open;

    // How far along, on the frame thread, at most once a frame.
    ProgressHandler on_progress;

    // The answer, on the worker, before the handler is queued -- see
    // Transform. Empty for a request that wants the bytes as they are.
    Transform on_worker;

    //-- putting one together -------------------------------------------------

    Request() = default;
    Request(Method m, std::string u)
        : method(m)
        , url(std::move(u))
    {
    }

    // Chainable, so a request reads as one expression.
    Request& header(const std::string& name, const std::string& value)
    {
        headers.set(name, value);
        return *this;
    }

    // The body, and the Content-Type that goes with it.
    Request& content(std::string bytes, const std::string& content_type)
    {
        body = std::move(bytes);
        headers.set("Content-Type", content_type);
        return *this;
    }

    // One query parameter, escaped, appended to the URL.
    Request& param(const std::string& name, const std::string& value);

    // application/x-www-form-urlencoded, which is what an HTML form posts.
    Request& form(const Fields& fields);

    // Authorization: Basic / Bearer.
    Request& basic(const std::string& user, const std::string& password);
    Request& bearer(const std::string& token);

    // Answer a Digest challenge / whichever one the server sends. Defined in
    // dil_net_digest.cpp, which is what makes calling them the thing that
    // links it.
    Request& digest(const std::string& user, const std::string& password);
    Request& any_auth(const std::string& user, const std::string& password);

    Request& timeout(int connect_ms, int read_ms)
    {
        connect_timeout_ms = connect_ms;
        read_timeout_ms    = read_ms;
        return *this;
    }

    // The two-phase read timeout -- see first_byte_timeout_ms. Defined in
    // dil_net_watchdog.cpp.
    Request& phases(int first_byte_ms, int stall_ms);

    Request& retries(int attempts)
    {
        retry.attempts = attempts;
        return *this;
    }

    Request& pin(const std::string& p)
    {
        tls.pins.push_back(p);
        return *this;
    }

    // proxy_user and proxy_password, and enable_proxy_auth(). Defined in
    // dil_net_proxyauth.cpp.
    Request& proxy_login(const std::string& user, const std::string& password);
};

//-----------------------------------------------------------------------------
// The response
//-----------------------------------------------------------------------------

struct Response
{
    // The status line. 0 when error != None, since then there was no answer.
    int         status = 0;
    std::string status_text;

    Headers headers;

    // The bytes of the body, whole -- unless the request streamed it to a
    // chunk handler or a file, in which case this is empty and `downloaded`
    // says how much went past.
    std::string body;

    Error       error = Error::None;
    std::string message;     // why, when error != None; empty otherwise

    // Where the answer actually came from, after any redirects, and how long
    // the whole thing took.
    std::string url;
    double      elapsed_ms = 0.0;

    // The answering half alone: the first byte of the body to the last. What
    // elapsed_ms cannot give, since it also holds the connect, the handshake,
    // the request and any wait between attempts -- and what tells a slow
    // server apart from a slow network. 0 when the answer arrived in one
    // piece, or when there was no answer.
    double receiving_ms = 0.0;

    // What moved, whether or not it was kept: bytes of the body received and
    // of the body sent.
    int64_t downloaded = 0;
    int64_t uploaded   = 0;

    // How many tries this took. 1 unless Retry asked for more.
    int attempts = 1;

    // The file the body was written to, when download_to was set and the write
    // worked. Empty otherwise, including when the download failed -- a partial
    // file is removed rather than left to be mistaken for the whole thing.
    std::string saved_to;

    // The server's own pin, "sha256/<base64>" of its leaf public key, when
    // Tls::report_peer_pin asked for it.
    std::string peer_pin;

    // The same leaf's whole-certificate pin, "cert-sha256/<base64>", filled
    // beside peer_pin: the one to store for trust-on-first-use of a
    // self-signed certificate, which is replaced rather than renewed.
    std::string peer_cert;

    // The answer came out of the HTTP cache: without asking the server at all
    // (from_cache alone), or after the server said 304 Not Modified to a
    // revalidation (both set).
    bool from_cache  = false;
    bool revalidated = false;

    // An answer, and one the server is happy with.
    bool ok() const { return error == Error::None && status >= 200 && status < 300; }
    bool failed() const { return error != Error::None; }

    const std::string& text() const { return body; }
    const uint8_t*     data() const { return (const uint8_t*)body.data(); }
    size_t             size() const { return body.size(); }

    std::string header(const std::string& name) const { return headers.value(name); }

    // "200 OK", or "timeout: ..." -- one line for a screen or a log.
    std::string summary() const;

    // The body, parsed -- the bridge to dil::json, and the whole of it.
    //
    //     const dil::json::Value v = r.json();
    //     title = v["slideshow"]["title"].to_string();
    //
    // A body that is not JSON comes back as a null Value, with `err` saying
    // where the parse stopped when one was passed. It parses every time it is
    // called and nothing is kept, so a handler that wants the value twice
    // should keep what it got.
    //
    // Include "dil/json/dil_json.h" to use it. An app that does not is not
    // paying for it: this is defined in dil/json/dil_json_net.cpp.
    ::dil::json::Value json(::dil::json::Error* err = nullptr) const;
};

//-----------------------------------------------------------------------------
// A request in flight
//-----------------------------------------------------------------------------

namespace detail {
struct Call;
}

enum class Status
{
    Idle,       // a Handle that names no request
    Queued,     // waiting for a worker
    Running,    // a worker has it
    Finished    // the response is there; its handler runs on the next frame
};

// What every request gives back: a small, copyable, reference-counted name for
// one request. Dropping every copy does not cancel anything -- the call holds a
// reference of its own until it is finished -- so an app that wants only the
// handler may ignore what get() returned.
//
// It is the thing the declarative layer wraps: status(), progress() and
// response() are plain values, readable from the frame thread at any moment,
// so a binding can watch a request without a callback having been the only way
// to hear about it.
class Handle
{
public:
    Handle() = default;
    Handle(const Handle& other);
    Handle(Handle&& other) noexcept
        : call_(other.call_)
    {
        other.call_ = nullptr;
    }
    ~Handle();
    Handle& operator=(const Handle& other);
    Handle& operator=(Handle&& other) noexcept;

    bool valid() const { return call_ != nullptr; }
    explicit operator bool() const { return call_ != nullptr; }

    Status status() const;

    // The response has arrived. True from the moment the worker finished,
    // which is before the frame that runs the handler.
    bool finished() const { return status() == Status::Finished; }

    // Meaningful once finished(); a default Response until then. Read it from
    // the frame thread.
    const Response& response() const;

    // How far along, right now. Zeroes for a handle that names nothing.
    Progress progress() const;

    // Stop it. A request still in the queue never starts; one on the wire is
    // broken off, which on Android means closing the connection under the
    // worker. Either way the request finishes exactly once, with
    // Error::Cancelled, and its handler still runs on the frame thread -- so a
    // screen that clears `busy` in its handler needs no second path.
    //
    // Idempotent, and harmless after the answer has landed (it does nothing).
    // Call it from the frame thread.
    void cancel();

    // cancel() has been asked for. Still true after the request finished.
    bool cancelling() const;

private:
    // Only the call itself makes one: a Handle is always a name for something
    // that exists.
    friend struct detail::Call;
    explicit Handle(detail::Call* c)
        : call_(c)
    {
    }

    detail::Call* call_ = nullptr;
};

//-----------------------------------------------------------------------------
// Making a request
//-----------------------------------------------------------------------------

// What a completed request calls, on the frame thread. It may be empty: the
// Handle still says what happened.
using Handler = std::function<void(const Response&)>;

// Async. Each returns at once, having put the request on the pool.
//
// Start them from the frame thread -- which is where a screen starts one, from
// a `native { }` block or a handler pump() ran. The first one installs DIL's
// frame-task hook, and that is the frame thread's to write.
Handle send(const Request& r, Handler on_done);

Handle get(const std::string& url, Handler on_done);
Handle get(const std::string& url, const Headers& h, Handler on_done);
Handle head(const std::string& url, Handler on_done);
Handle del(const std::string& url, Handler on_done);

Handle post(const std::string& url, std::string body, const std::string& content_type,
            Handler on_done);
Handle put(const std::string& url, std::string body, const std::string& content_type,
           Handler on_done);
Handle patch(const std::string& url, std::string body, const std::string& content_type,
             Handler on_done);

// Straight to a file, with progress: the two things a download needs, without
// the request having to be written out. The file is written as the bytes
// arrive, so a big one never sits in memory, and it is removed again if the
// transfer does not finish.
Handle download(const std::string& url, const std::string& path, Handler on_done,
                ProgressHandler on_progress = ProgressHandler());

// The other way: a file as the body of a POST, read as it is sent.
Handle upload(const std::string& url, const std::string& path, const std::string& content_type,
              Handler on_done, ProgressHandler on_progress = ProgressHandler());

// Synchronous, on the calling thread: the escape hatch for code that is
// already off the frame thread. Calling it on the frame thread stops the app
// -- no frames, no input -- for as long as the server takes.
//
// A synchronous request's chunk and progress callbacks have no frame thread to
// wait for, so they run inline, on the calling thread, as the bytes move.
Response send(const Request& r);

//-----------------------------------------------------------------------------
// A client
//-----------------------------------------------------------------------------
//
// Everything a group of requests to the same place has in common: where they
// go, what they carry, how long they wait, how often they try again. A request
// made through it keeps whatever it said for itself and takes the rest from
// here.
//
// It holds no connections of its own -- the pool is the process's, and is
// shared -- so a Client is cheap to make, to copy and to keep in an app's
// state next to the screen.

class Client
{
public:
    // Every request's URL is resolved against this one, so "users/42" works.
    // An absolute URL in a request is used as it stands.
    std::string base_url;

    // Sent with every request that does not set that header itself.
    Headers headers;

    // Sent as User-Agent when it is not empty and the request has none.
    std::string user_agent;

    std::string proxy;
    std::string proxy_user;                        // see Request; given to one that names none
    std::string proxy_password;
    bool        proxy_system_credentials = false;
    int         connect_timeout_ms = 15000;
    int         read_timeout_ms    = 30000;
    int         first_byte_timeout_ms = 0;   // see Request
    int         stall_timeout_ms      = 0;
    bool        follow_redirects   = true;
    int         max_redirects      = 10;
    bool        use_cookies        = true;
    std::shared_ptr<cookies::Jar> cookie_jar;   // given to a request that names none
    CacheMode   cache_mode         = CacheMode::Default;   // given to a request left at Default
    Retry       retry;
    Tls         tls;

    // Answered on every request that names no Authorization of its own.
    AuthScheme  auth_scheme = AuthScheme::None;
    std::string auth_user;
    std::string auth_password;

    Client() = default;
    explicit Client(std::string base)
        : base_url(std::move(base))
    {
    }

    Client& base(std::string url)
    {
        base_url = std::move(url);
        return *this;
    }
    Client& header(const std::string& name, const std::string& value)
    {
        headers.set(name, value);
        return *this;
    }
    Client& agent(std::string ua)
    {
        user_agent = std::move(ua);
        return *this;
    }
    Client& timeout(int connect_ms, int read_ms)
    {
        connect_timeout_ms = connect_ms;
        read_timeout_ms    = read_ms;
        return *this;
    }
    Client& retries(int attempts)
    {
        retry.attempts = attempts;
        return *this;
    }
    Client& basic(const std::string& user, const std::string& password);
    Client& bearer(const std::string& token);
    Client& digest(const std::string& user, const std::string& password);     // dil_net_digest.cpp
    Client& any_auth(const std::string& user, const std::string& password);   // dil_net_digest.cpp
    Client& phases(int first_byte_ms, int stall_ms);                          // dil_net_watchdog.cpp
    Client& proxy_login(const std::string& user, const std::string& password);  // dil_net_proxyauth.cpp
    Client& pin(const std::string& p)
    {
        tls.pins.push_back(p);
        return *this;
    }

    // What the Client adds to a request, for a caller that wants to see it or
    // to send the result some other way. send() does this itself.
    void apply(Request& r) const;

    Handle   send(Request r, Handler on_done) const;
    Response send(Request r) const;

    Handle get(const std::string& url, Handler on_done) const;
    Handle head(const std::string& url, Handler on_done) const;
    Handle del(const std::string& url, Handler on_done) const;
    Handle post(const std::string& url, std::string body, const std::string& content_type,
                Handler on_done) const;
    Handle put(const std::string& url, std::string body, const std::string& content_type,
               Handler on_done) const;
    Handle patch(const std::string& url, std::string body, const std::string& content_type,
                 Handler on_done) const;
};

//-----------------------------------------------------------------------------
// Bodies
//-----------------------------------------------------------------------------

// "Basic <base64 of user:password>" and "Bearer <token>" -- the header value,
// for code that wants to put it somewhere itself.
std::string basic_auth(const std::string& user, const std::string& password);
std::string bearer_auth(const std::string& token);

// Digest and the two-phase timeout, for generated code that fills a Request's
// fields directly instead of calling digest() / phases(): naming these is what
// links the unit that does the work and installs its hook. Harmless to call
// twice, and to call when the request never uses either.
void enable_digest();
void enable_phase_timeouts();

// Image { source: "https://..." }: installs the runtime's picture fetcher
// (dil.h, set_image_url_fetcher) -- a GET on the decode worker. Naming it links
// the unit (dil_net_image.cpp); an app that shows no web pictures links none.
// A plain http:// picture is fetched only when `allow_cleartext` says so for
// its URL (Request::tls.allow_cleartext): the app's policy, not DIL's.
void enable_image_urls(bool (*allow_cleartext)(const std::string& url) = nullptr);

// What Digest has learnt from servers -- realm, nonce, nc -- is kept per origin
// for the life of the process. This throws it away: a logout, or a test.
void digest_forget_all();
size_t digest_cache_size();

// Lower-case hex, for tests and for anything else that needs the same hashes
// Digest does. (Defined in dil_net_digest.cpp.)
std::string digest_md5_hex(const std::string& bytes);
std::string digest_sha256_hex(const std::string& bytes);

// The `response` value of a Digest Authorization header for those facts: what a
// server checks, and what the RFC examples give a value for. `algorithm` is
// "MD5", "MD5-sess", "SHA-256" or "SHA-256-sess"; without a qop the nc and
// cnonce are not part of it.
std::string digest_response(const std::string& algorithm, const std::string& user,
                            const std::string& realm, const std::string& password,
                            const std::string& method, const std::string& uri,
                            const std::string& nonce, uint32_t nc, const std::string& cnonce,
                            bool with_qop);

// What a file most likely is, from its name -- what Multipart::file() uses
// when it is given no content type, named here because a caller that builds a
// body itself wants the same answer. "application/octet-stream" for anything
// the small table does not cover.
std::string content_type_for_path(const std::string& path);

// multipart/form-data: fields and files in one body, which is what a file
// upload form sends.
//
//     Multipart m;
//     m.field("note", "from DIL").file("photo", path, "image/png");
//     Request r(Method::Post, url);
//     m.apply(r);
//
// A file part is read as it is sent rather than loaded first, so the body may
// be far larger than memory; the length is still known exactly, so a progress
// bar has a total and the server gets a Content-Length.
class Multipart
{
public:
    Multipart();
    explicit Multipart(std::string boundary);

    Multipart& field(const std::string& name, const std::string& value);

    // Bytes already in hand, sent as a file part.
    Multipart& bytes(const std::string& name, const std::string& filename, std::string data,
                     const std::string& content_type = "application/octet-stream");

    // A file on disk, read while the request is being sent. An empty
    // content_type is guessed from the extension.
    Multipart& file(const std::string& name, const std::string& path,
                    const std::string& content_type = std::string());

    const std::string& boundary() const { return boundary_; }
    std::string        content_type() const;

    // The exact number of bytes the body will be, or -1 if a file could not be
    // measured (it is then sent chunked).
    int64_t length() const;

    // Sets the request's Content-Type, its body source and its length.
    void apply(Request& r) const;

private:
    struct Part
    {
        std::string name;
        std::string filename;
        std::string content_type;
        std::string data;    // for a field or bytes()
        std::string path;    // for file()
        bool        is_file = false;
    };

    std::string       boundary_;
    std::vector<Part> parts_;

    std::string header_for(const Part& p) const;
};

//-----------------------------------------------------------------------------
// Cookies
//-----------------------------------------------------------------------------
//
// A jar for the process, as a browser has one, and DIL's own rather than the
// platform's: the same code stores and sends cookies on the phone and in the
// desktop preview, and persisting it is a line in the settings store rather
// than a walk through a Java CookieStore.
//
// That jar is what every request uses unless it names another: the free
// functions below are its, and nothing here happens until enable() is called.
// A Jar made with Jar::make() is one of the app's own -- two accounts signed
// in at once, a request that must not carry the app's session -- and is on
// from the moment it exists. An app that never calls enable() or make() links
// none of this.
//
// A Domain= attribute naming a public suffix is refused, by Mozilla's public
// suffix list compiled into the jar's translation unit (dil_net_psl.cpp,
// regenerated by tests/net-http/gen-psl.py): "co.uk" and "github.io" cannot be
// given a cookie that every site under them would then be sent.

namespace cookies {

struct Cookie
{
    std::string name;
    std::string value;
    std::string domain;        // no leading dot; matches subdomains unless host_only
    std::string path = "/";
    int64_t     expires   = 0; // unix seconds; 0 means it dies with the session
    bool        secure    = false;
    bool        http_only = false;
    bool        host_only = false;   // set when the Set-Cookie named no domain

    bool session() const { return expires == 0; }
};

// Start keeping cookies. With `persist`, the jar is loaded from the settings
// store now and written back whenever it changes, so a login survives the app
// being killed; dil::settings::open() must have happened first, which the host
// does before it builds the screen.
void enable(bool persist = false);
bool enabled();

// What a request to this URL should send, "a=1; b=2", or empty.
std::string header_for(const std::string& url);

// Take in one Set-Cookie line, as it arrived, for that URL.
void set_from(const std::string& url, const std::string& set_cookie);

void set(const Cookie& c);
std::vector<Cookie> all();
size_t              count();

// Everything, or just the ones that were to live only as long as the process.
void clear();
void clear_session();

// Write the jar out now. Only means anything with enable(true); returns true
// when the store is up to date, which includes there being nothing to do.
bool flush();

// A jar of the app's own. Everything the process jar does, for the requests
// (or the Client) that name it in `cookie_jar`, and for nobody else.
class Jar
{
public:
    // A new, empty jar. With `persist_key`, it is loaded from the settings
    // store under that key now and written back whenever it changes, as
    // enable(true) does for the process jar under "dil.net.cookies" -- so give
    // each persisted jar a key of its own. Frame thread: the store is its.
    static std::shared_ptr<Jar> make(const std::string& persist_key = std::string());

    ~Jar();
    Jar(const Jar&)            = delete;
    Jar& operator=(const Jar&) = delete;

    std::string         header_for(const std::string& url);
    void                set_from(const std::string& url, const std::string& set_cookie);
    void                set(const Cookie& c);
    std::vector<Cookie> all();
    size_t              count();
    void                clear();
    void                clear_session();
    bool                flush();

    const std::string& persist_key() const;

    struct Impl;   // dil_net_cookies.cpp's

private:
    Jar();
    std::unique_ptr<Impl> m_;
    friend struct JarAccess;   // dil_net_cookies.cpp's
};

// The process's jar, as a Jar: what a request with no cookie_jar uses. Still
// off until enable().
std::shared_ptr<Jar> process_jar();

// The public suffix list. Hosts are ASCII (an internationalised name in its
// xn-- spelling, which is what a URL carries), compared without case, and a
// trailing dot is ignored.
//
//   public_suffix("www.example.co.uk")      "co.uk"
//   registrable_domain("www.example.co.uk") "example.co.uk"
//   registrable_domain("co.uk")             ""   -- a suffix has none
//   is_public_suffix("github.io")           true
//
// A name no rule covers has its last label as its suffix, which is the list's
// own default ("*"). Empty for something that is not a host name at all.
std::string public_suffix(const std::string& host);
std::string registrable_domain(const std::string& host);
bool        is_public_suffix(const std::string& domain);

} // namespace cookies

//-----------------------------------------------------------------------------
// Proxy credentials
//-----------------------------------------------------------------------------
//
// For a proxy that asks (407), the answer every request gives that carries no
// proxy_user of its own: the one set for its proxy ("host:port", as
// Request::proxy spells it), or else the one set for "" -- any proxy,
// including the system's. Kept in memory for the life of the process; a
// password worth keeping longer belongs in dil::secret.
//
// A 407 that could not be answered -- no credentials, or wrong ones -- is the
// request's answer, status 407 with the proxy's headers, and the handler set
// with on_proxy_auth_required() hears about it on the frame thread: the place
// to ask the person and call set_proxy_credentials(), then send again.
//
// Defined in dil_net_proxyauth.cpp, installed by the first call to either.

struct ProxyChallenge
{
    std::string              proxy;     // "host:port", or "" when it was the system's
    std::string              url;       // the request that was refused
    std::vector<std::string> schemes;   // "Basic", "Digest", "NTLM", "Negotiate", ... as offered
    std::string              realm;     // Basic's or Digest's, when there was one
    bool                     refused = false;   // credentials were given, and not accepted
};

void set_proxy_credentials(const std::string& proxy, const std::string& user,
                           const std::string& password);
void clear_proxy_credentials();
void on_proxy_auth_required(std::function<void(const ProxyChallenge&)> handler);

// On Android, what answers a proxy -- DIL's own HTTP/1.1 client over sockets,
// with NTLM and Digest -- is linked and installed by this, so an app that
// never talks to an authenticating proxy carries none of it. The three calls
// above, and Request/Client::proxy_login(), make it; an app that fills in
// proxy_user or writes credentials into Request::proxy directly calls it once
// itself. Elsewhere it does nothing: WinHTTP answers the proxy there.
void enable_proxy_auth();

//-----------------------------------------------------------------------------
// The HTTP cache
//-----------------------------------------------------------------------------
//
// Off until enable(). Then every GET is looked up and every cacheable answer
// stored, as Request::cache_mode says (see CacheMode above), in a directory of
// one file per URL -- the answer's status, headers and body -- kept under
// `max_bytes` by throwing away what was least recently used.
//
// Freshness is RFC 9111's: Cache-Control max-age (s-maxage is a shared
// cache's and is ignored), else Expires against Date, else -- for a status
// HTTP calls heuristically cacheable with a Last-Modified -- a tenth of the
// document's age, at most a day. no-store is never stored; no-cache is stored
// but always revalidated; Vary is honoured (one variant per URL is kept, the
// last one fetched); a request's own Cache-Control: no-cache, no-store or
// max-age=0 is honoured too. Set-Cookie is not replayed from the cache.
//
// What is stored is the body the app would have seen -- already decompressed
// -- up to `max_entry` bytes; a larger one is fetched but not kept. A request
// that streams (on_chunk, download_to) is served from the cache and stored
// like any other: the body is kept aside as it passes.
//
// Its own translation unit (dil_net_cache.cpp), installed by enable(): an app
// that never calls it links none of it.

namespace cache {

struct Options
{
    // Where the files go. Empty is "dil-http" under the platform's cache
    // directory -- which Android may empty when it is short of space, and
    // that is fine for a cache.
    std::string dir;

    int64_t max_bytes = 50ll << 20;   // the whole cache
    int64_t max_entry = 8ll << 20;    // one answer
};

// A directory that cannot be made or used leaves the cache off -- enabled()
// false -- rather than in whatever directory an earlier enable() named.
void enable(const Options& options = Options());
bool enabled();

// Everything, gone -- files and all.
void clear();

// What the files come to now, in bytes, and how many answers there are.
int64_t size();
size_t  count();

// Forget one URL's answer. True if there was one.
bool remove(const std::string& url);

// Where the cache is, after enable() -- for a settings screen's "clear cache".
std::string directory();

} // namespace cache

//-----------------------------------------------------------------------------
// Reachability
//-----------------------------------------------------------------------------
//
// What the network under the app is doing: whether there is one, whether it
// costs money, and what kind it is. Informational, deliberately: a request is
// never refused because this said offline. It is stale the instant it is read
// -- a network can go away between the answer and the connect -- so it is what
// a screen *says*, not what the code decides on.
//
//     dil::net::watch_status([&](const dil::net::Reachability& n) {
//         screen.set_netStatus(n.summary());    // "offline", "wifi", "cellular, metered"
//     });
//
// Nothing here polls where the platform will say. On Windows
// NotifyIpInterfaceChange wakes a re-read of the Network List Manager. On
// Android the platform says nothing an app may hear: a NetworkCallback needs a
// Java class, and a recent Android will not let an app bind the kernel's
// netlink route socket either (DIL tries, and uses it where it is allowed).
// What is left there is asking every two seconds -- and only while the app is
// on screen, since that is the only time the answer can be shown; off screen
// it stops entirely and catches up on the frame the app comes back.
//
// Either way the answer is compared with the last one, and the watchers hear
// about it on the frame thread only when it actually changed. An app that
// never calls status() or watch_status() starts no thread, opens no socket and
// links none of this.
//
// Android needs the ACCESS_NETWORK_STATE permission for any of it; without it
// the answer is Unknown and online() stays true, so a screen that shows it
// says nothing rather than something wrong.

enum class Transport
{
    Unknown,     // there is a network and the platform did not say what kind
    None,        // there is no network
    Wifi,
    Cellular,
    Ethernet,
    Bluetooth,
    Vpn,
    Other
};

// "wifi", "cellular", ... -- short, lower case, for a screen or a log.
const char* transport_name(Transport t);

struct Reachability
{
    // Something is connected and the platform believes it reaches the
    // internet. True when the platform will not say, so an app that cannot ask
    // -- no ACCESS_NETWORK_STATE, a backend with no answer -- tries anyway.
    bool online = true;

    // The connection is known to cost money or to be capped: a cellular
    // network, or a hotspot marked as metered. False when it is not known.
    bool metered = false;

    Transport transport = Transport::Unknown;

    // What the platform said, rather than what DIL made of it: false when
    // nothing could be asked, which is when `online` is a guess.
    bool known = false;

    // The value came from simulate() rather than from the platform.
    bool simulated = false;

    // "wifi", "cellular, metered", "offline", "unknown".
    std::string summary() const;

    // Only the three facts count: two answers that say the same thing are the
    // same answer, whoever gave it and whenever.
    bool operator==(const Reachability& o) const
    {
        return online == o.online && metered == o.metered && transport == o.transport;
    }
    bool operator!=(const Reachability& o) const { return !(*this == o); }
};

// The network right now. The first call asks the platform and starts watching
// it; every call after that is a read of what the watcher last saw, so it
// costs nothing to put in a `bind`. Call it from the frame thread.
Reachability status();

// The network asked of the platform now rather than the watcher's last answer,
// on any thread and with nothing started: for code off the frame thread -- a
// background job deciding whether to start (an app's "back up on Wi-Fi only").
// A query each call (JNI on Android, COM on Windows). A simulated answer is
// the answer here too; `known` false where nothing could be asked.
Reachability status_now();

// Called on the frame thread, when the answer changed -- never for a change
// that did not change it.
using StatusHandler = std::function<void(const Reachability&)>;

// Hear about it. Returns a number to hand unwatch_status(), and calls the
// handler once straight away with what the network is now, so a screen has
// something to show before anything moves.
int  watch_status(StatusHandler on_change);
void unwatch_status(int watch);

// Say what the network is, whatever the platform thinks: what the preview
// panel's switches do, and what a test does to take the machine out of the
// question. The watchers hear about it exactly as they would a real change.
void simulate_status(const Reachability& r);

// Back to the platform's own answer, and tell the watchers if it differs.
void use_real_status();

//-----------------------------------------------------------------------------
// The host's side
//-----------------------------------------------------------------------------

// Runs the handlers of everything that finished since the last call, on the
// calling thread. dil::Application does this through dil::run_frame_tasks() at
// the top of every frame it draws; nothing in an app has to call it.
void pump();

// Requests queued or running: neither finished nor handed to their handler.
int in_flight();

// How many requests may be on the wire at once. Workers are made as they are
// needed and go away after a while idle. Default 4; at least 1.
void set_max_workers(int n);
int  max_workers();

// Request logging, under the "dilnet" tag: the method and URL going out, the
// status, the size and the time coming back.
//
// On a device it follows `adb shell setprop debug.dil.net 1` on its own; this
// turns it on regardless, and set_logging(false) after a property was set turns
// it off again until the property changes.
void set_logging(bool on);
bool logging();

//-----------------------------------------------------------------------------
// What a backend supplies
//-----------------------------------------------------------------------------
//
// One translation unit per platform: dil_net_android.cpp over
// java.net.HttpURLConnection, dil_net_win32.cpp over WinHTTP. Everything above
// this line is platform-independent and lives in dil_net.cpp -- and
// reachability's platform half is a translation unit again of its own
// (dil_net_status_android.cpp, dil_net_status_win32.cpp), so an app that
// fetches but never asks what the network is links none of it.

namespace backend {

// The bytes of one hop, in and out, and the two things the core has to be able
// to do to a hop that is already moving: watch it, and stop it.
//
// All of it is called on the worker thread that is performing the request. The
// core is what turns any of it into something the frame thread sees.
struct Transfer
{
    void* ctx = nullptr;

    // The body to send. `pull` fills up to `cap` bytes and returns how many, 0
    // at the end; `length` is how many there will be, or -1 when that is not
    // known and the backend should send it chunked. A null `pull` means the
    // body is Request::body, whole, which is the ordinary case.
    size_t (*pull)(void* ctx, uint8_t* buf, size_t cap) = nullptr;
    int64_t length                                      = -1;

    // The answer's bytes, in order, as they arrive. False stops the transfer:
    // the core says so when the request was cancelled or a file could not be
    // written, and the backend should give up quietly -- the core fills in the
    // error.
    bool (*push)(void* ctx, const uint8_t* data, size_t n) = nullptr;

    // How far along. `total` is -1 when the other end did not say.
    void (*sent)(void* ctx, int64_t n, int64_t total)     = nullptr;
    void (*received)(void* ctx, int64_t n, int64_t total) = nullptr;

    // Polled before each block of bytes; true means stop.
    bool (*cancelled)(void* ctx) = nullptr;

    // The status line and headers are in and the body, if there is one, is
    // about to be read. Called once per hop, before the first `received`.
    // What it is for is the two-phase timeout: it is where "waiting for the
    // answer" ends and "the answer is coming" begins. May be null in a test's
    // backend; a backend that never calls it leaves the first-byte clock
    // running for the whole answer.
    void (*answering)(void* ctx) = nullptr;

    // How another thread can break this hop out of a blocking read. The
    // backend registers whatever it can abort -- on Android the connection
    // object -- and must clear it (target and abort both null) before that
    // thing goes away. The core calls abort(target) at most once, from the
    // frame thread, with the registration held.
    void (*abortable)(void* ctx, void* target, void (*abort)(void*)) = nullptr;

    // Start the body again from its first byte, for a backend that has to
    // send it twice -- a proxy that answered the first try with 407 and wants
    // it again with credentials. False when it cannot be: a BodySource the app
    // has drained. The backend then reports the 407 as the answer.
    bool (*rewind)(void* ctx) = nullptr;
};

// One request -- one hop -- on the calling thread. `out` is filled with the
// answer, or with an error and a message; never throws, whatever the platform
// does underneath.
//
// A backend never follows a redirect: it returns the 3xx with its Location
// header, and dil_net.cpp decides. That keeps max_redirects, the POST-to-GET
// rule and the final URL in one place rather than in each platform's idea of
// them. `r.url` is always absolute by here.
void perform(const Request& r, Response& out, Transfer& t);

// Whether the platform says logging is on right now -- the debug.dil.net
// system property on Android, the DIL_NET_LOG environment variable elsewhere.
bool log_enabled();

// One finished line, where the platform puts such things: the "dilnet" logcat
// tag on Android, stderr elsewhere.
void log(const char* text);

//-- reachability -------------------------------------------------------------
//
// The other half of dil_net_status.cpp, in the platform's own translation
// unit. Only an app that asks about the network links any of it.

// What the network is now, on the calling thread -- which is the frame thread:
// it is a JNI call on Android and a COM call on Windows, and both are happier
// somewhere that is not a system callback. False when the platform could not
// be asked at all, and then the core keeps its "assume online" answer.
bool reachability(Reachability& out);

// Start listening for changes. `changed` may be called from any thread and as
// often as the platform likes -- it says only that something moved, not what
// -- and the core turns it into one reachability() on the frame thread and one
// round of handlers if the answer differs. Called once, from the frame thread,
// when the first watcher arrives.
void watch_reachability(void (*changed)());

// Stop, and be finished stopping: no `changed` may run after this returns, and
// whatever thread or socket the watch needed is gone. From the frame thread.
void unwatch_reachability();

// Whether the app is on screen, as `dil::app::state()` says. A backend with a
// real notification ignores this; one that has to poll -- which is what
// Android leaves an app that may not bind a netlink socket -- uses it to poll
// only while there is something to show the answer on, and to park entirely
// while there is not. `true` also means "ask again now", since the network may
// have moved while the app was away. Called on the frame thread, when it
// changed and once when the watch starts.
void reachability_foreground(bool visible);

} // namespace backend

//-----------------------------------------------------------------------------
// Between the core and the parts that are not always linked
//-----------------------------------------------------------------------------

namespace detail {

// The cookie jar's two moments, as function pointers so that the core carries
// no reference to the jar's translation unit: an app that never calls
// cookies::enable() or Jar::make() links no jar at all; either installs them.
// `jar` is the request's own, or null for the process jar.
using CookieApply = void (*)(const std::string& url, Headers& out, cookies::Jar* jar);
using CookieStore = void (*)(const std::string& url, const Headers& in, cookies::Jar* jar);
void set_cookie_hooks(CookieApply apply, CookieStore store);

// Digest and Any authentication, the same way (dil_net_digest.cpp installs
// them). `original` is the request as the caller made it and `hop` the one
// about to go out or that just came back.
//
//   AuthPre     before a hop is sent: put on an Authorization that an earlier
//               challenge from this origin already earned. True if it did.
//   AuthAnswer  after a 401: read the challenge and, if there is something to
//               answer, put the answer in hop.headers and return true, which
//               sends the hop again. `preauthorized` says the hop went out
//               already carrying a cached answer, and `tries` how many
//               answers this hop has had; the core gives up after three.
using AuthPre    = bool (*)(const Request& original, Request& hop);
using AuthAnswer = bool (*)(const Request& original, Request& hop, const Response& out,
                            bool preauthorized, int tries);
void set_auth_hooks(AuthPre pre, AuthAnswer answer);

// The two-phase timeout's clock (dil_net_watchdog.cpp installs it). One watch
// per hop: start() before it, touch() whenever bytes moved, answering() when
// the headers are in, stop() after -- which does not return while a fire() is
// running, so that `ctx` may be destroyed the moment it does. fire() is called
// from the watchdog's thread with the phase that ran out: 0 first byte, 1 stall.
struct Watch;
using WatchFire = void (*)(void* ctx, int phase);
struct WatchHooks
{
    Watch* (*start)(int first_byte_ms, int stall_ms, void* ctx, WatchFire fire);
    void (*touch)(Watch* w);
    void (*answering)(Watch* w);
    void (*stop)(Watch* w);
};
void set_watch_hooks(const WatchHooks* hooks);

// The HTTP cache (dil_net_cache.cpp installs it). All of it runs on the worker
// performing the request.
//
//   lookup      before a GET hop goes out. Fresh (or PreferCache/CacheOnly and
//               anything stored): `stored` is the answer to use instead of the
//               network. Revalidate: `conditional` holds the If-None-Match /
//               If-Modified-Since to add, and `stored` is what a 304 revives.
//               Unavailable: CacheOnly, and nothing stored. Miss: go ahead.
//   refresh     a 304 came back for a revalidation: fold its headers into the
//               stored answer and keep it; `stored` comes back updated.
//   store       an answer from the network, and its body if all of it was
//               kept aside (`complete`); the cache decides whether to keep it.
//   invalidate  an unsafe method succeeded.
enum class CacheVerdict
{
    Miss,
    Fresh,
    Revalidate,
    Unavailable
};
struct CacheHooks
{
    CacheVerdict (*lookup)(const Request& hop, Response& stored, Headers& conditional);
    void (*refresh)(const Request& hop, const Response& not_modified, Response& stored);
    void (*store)(const Request& hop, const Response& answer, const std::string& body, bool complete);
    void (*invalidate)(const Request& hop, const Response& answer);
    size_t max_entry;
};
void set_cache_hooks(const CacheHooks* hooks);

// Files by their UTF-8 path on every platform: on Windows through the wide
// calls, since the ANSI ones read the bytes in the code page and a path under
// a non-ASCII user name (files_dir()) named some other file (review
// 2026-11-04d). path_kind: 0 nothing there, 1 a file, 2 a directory.
FILE* open_file(const std::string& path, const char* mode);
void  remove_file(const std::string& path);
int   path_kind(const std::string& path);
bool  make_dir(const std::string& path);

// Proxy credentials (dil_net_proxyauth.cpp installs them). `fill` gives a hop
// with no proxy_user of its own the credentials stored for its proxy;
// `refused` hears about a 407 that came back as the answer. Worker thread.
struct ProxyHooks
{
    void (*fill)(Request& hop);
    void (*refused)(const Request& hop, const Response& out);
};
void set_proxy_hooks(const ProxyHooks* hooks);

// The same moments for a connection that is not a request -- the WebSocket
// handshake: the jar's cookies (null jar: the process's), what a handshake's
// answer set, and the stored proxy credentials. Each does nothing when the
// part behind it was never installed.
void apply_cookies(const std::string& url, Headers& out, cookies::Jar* jar);
void store_cookies(const std::string& url, const Headers& in, cookies::Jar* jar);
void fill_proxy_credentials(Request& r);

// A name that is an RFC 9110 token, and a value with no control character but
// a tab: what a request refuses to send otherwise, and the WebSocket handshake
// likewise.
bool header_fits(const std::string& name, const std::string& value);
// A space and bytes past ASCII %-escaped, for a request line; the Url form
// escapes its path and query and says whether anything changed.
std::string escape_wire(const std::string& s);
bool        escape_wire(Url& u);

} // namespace detail

} // namespace net
} // namespace dil
