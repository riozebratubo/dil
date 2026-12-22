// dil::net::req -- the thin runtime under a compiled .req file.
//
// A .req file declares requests the way a .dil declares a screen, and dilc
// turns each block into a class with typed setters plus a static descriptor.
// This header is what that generated code is written against: the descriptor
// types, the values a caller sets, the two ways of sending, and what comes
// back.
//
//     req::GetPerson r;
//     r.set_Number("1224").set_Mode(7);
//     r.send([screen](const req::GetPerson::Result& res) {
//         if (res.success) screen->set_age(res.value.age);
//         else             screen->set_status(res.summary());
//     });
//
// Nothing here speaks HTTP. A descriptor plus the values becomes a
// dil::net::Request and goes through dil::net::send(), so a .req request is
// cancellable, retryable, cookie-aware and previewable exactly as a
// hand-written one is -- and its handler runs on the frame thread like every
// other dil::net completion.
//
// Pay for what you use, as everywhere else in DIL: an app that names no
// request links none of dil_net_req.cpp, and one that only uses the generated
// classes links none of dil_net_req_map.cpp, which is where the string-keyed
// make_request() lives.
//
// One trap, and the only one: dilc generates its classes into a namespace
// called `req` too, so a file that says `using namespace dil::net;` and then
// `req::GetPerson` has two `req`s to choose from and will not compile. Name
// what you need -- `using dil::net::Handle;` -- or take an alias:
//
//     namespace net = dil::net;
//     namespace rq  = dil::net::req;   // Outcome, Failure, make_request
//
// and `req::GetPerson` stays the generated class it looks like.
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

#include "dil/net/dil_net.h"

namespace dil {
namespace net {
namespace req {

//-----------------------------------------------------------------------------
// The descriptor: what the .req said, as static const data
//-----------------------------------------------------------------------------
//
// Emitted per block into the generated .cpp. No strings are owned, nothing is
// constructed at start-up, and a field lookup is a binary search over a sorted
// array rather than a map.

// What a field's value is, and so what a string handed to the map API has to
// parse as.
enum class FieldType : uint8_t
{
    String,
    Int,
    Real,
    Bool,
    StringList,  // list<string>: a query parameter that repeats
    File         // a path on this device, sent as a multipart file part
};

const char* field_type_name(FieldType t);

// Where a field ends up.
enum class Place : uint8_t
{
    Header,   // a request header
    Query,    // ?name=value
    Post,     // the body of a POST/PUT/PATCH
    Interp    // nowhere on the wire: only {Name} in a url, a header or an auth
};

struct FieldDesc
{
    const char* name;       // the wire name, exactly as the .req wrote it
    const char* def;        // the default as text, or null when it has none

    // A list<string>'s default, which is a list and not a piece of text. Null
    // for every other type, and for a list that was given none.
    const char* const* def_list;
    uint16_t           def_count;

    FieldType   type;
    Place       place;
    bool        required;   // no default, and not `: null`
    bool        omit;       // `: null` -- left out when it was never set

    // A File field's `type "image/png"`. "" means the part's content type is
    // guessed from the path's extension when the request is built.
    const char* ctype;

    // `param raw string "Base"`: put into a url exactly as given, not
    // percent-encoded -- a whole address the app has already built and
    // encoded. Only an interpolation-only string can be one.
    bool raw;

    bool has_default() const { return def != nullptr || def_list != nullptr; }
};

// What the body of a request that carries one is made of. Only a method that
// takes a body ever reads this, and dilc refuses the combinations that make
// no sense, so nothing here has to be defended against at run time.
enum class BodyKind : uint8_t
{
    Form,       // application/x-www-form-urlencoded: the default for `param post`
    Json,       // the post params as one JSON object, in their declared types
    Multipart,  // multipart/form-data: a part per post param, a file part per File field
    Raw,        // the text the block wrote, interpolated
    File        // the file the block named, read as it is sent
};

const char* body_kind_name(BodyKind k);

// What the `result` clause asked for. Almost nothing in the runtime switches
// on it -- the generated code carries the whole plan -- so what it is for is a
// log, --dump-req, and a caller that wants to ask what a descriptor promises.
// The one exception is File, which build() reads, because the file is opened
// before the request goes out rather than after it comes back.
enum class ResultKind : uint8_t
{
    None,        // no result clause: the facts, and the raw body
    Text,        // result string
    Bytes,       // result bytearray
    Json,        // result json object, untyped: a dil::json::Value
    JsonObject,  // result json object { ... }: mapped into a class
    JsonArray,   // result json array path "..." { ... }: a std::vector<T>
    JsonModel,   // ...the same, straight into a dil::Model<T>
    File         // result file "<dir>" "<name>": streamed to disk, never held
};

enum class AuthKind : uint8_t
{
    None,
    Basic,
    Bearer,
    Digest,   // needs dil_net_digest.cpp: generated code asks for it once
    Any       // Digest if the server offers it, else Basic
};

struct RequestDesc
{
    const char* id;      // the registry key; `id:` in the block, and mandatory
    const char* name;    // the block's name, which is also the C++ class
    const char* file;    // the .req it came from, for a message
    int         line;

    Method      method;
    const char* base;    // joinable, inherited through `use`; "" when there is none
    const char* url;     // the request's own; "" means the block cannot be sent

    // Sorted by name, so index_of() is a binary search. A generated setter
    // knows its index outright and never looks anything up.
    const FieldDesc* fields;
    uint16_t         field_count;

    int  connect_timeout_ms;
    int  read_timeout_ms;
    int  first_byte_timeout_ms;   // 0 = the read timeout; else needs dil_net_watchdog.cpp
    int  stall_timeout_ms;        // likewise
    int  retry_attempts;
    int  max_redirects;
    bool follow_redirects;
    bool use_cookies;
    bool discard_body;

    const char* proxy;    // "" for whatever the system is configured to use
    const char* agent;    // "" for none

    AuthKind    auth;
    const char* auth_a;   // the user, or the bearer token; interpolated
    const char* auth_b;   // the password; interpolated

    const char* const* tls_pins;
    uint16_t           tls_pin_count;
    const char*        tls_ca_pem;    // the PEM itself, read by dilc; "" for none
    bool               tls_cleartext;

    // What the body is made of, for a method that carries one. `body_text` is
    // the raw body or the file's path, interpolated when the request is built;
    // `body_type` is the Content-Type the block stated, "" for the default.
    BodyKind    body;
    const char* body_text;
    const char* body_type;

    ResultKind result;

    // result file "<dir>" "<name>", both interpolated; "" for every other
    // result form. A substituted value loses its path separators, so a field
    // can name a file and never a directory.
    const char* file_dir;
    const char* file_name;

    bool sendable() const { return url && url[0] != '\0'; }
};

//-----------------------------------------------------------------------------
// What can go wrong
//-----------------------------------------------------------------------------

enum class Failure
{
    None = 0,

    // the transport's own, folded from dil::net::Error
    BadUrl,
    Offline,
    Resolve,
    Connect,
    Timeout,
    Tls,
    Io,
    TooManyRedirects,
    Cancelled,
    Unsupported,
    Internal,

    // this layer's
    HttpStatus,      // an answer, but not a 2xx
    MissingField,    // a declared field with no default was never set
    UnknownField,    // a param the declaration does not name
    BadField,        // a string that is not the declared type
    BadJson,         // the body did not parse
    MissingMember,   // a path with no default was not in the answer
    BadMember,       // a member the answer holds, but not as anything the
                     // declared type can be made from
    FileWrite,       // a file result could not be written
    NotSendable,     // the block declares no url, or no such id is registered
    BadTemplate      // a {Name} that is neither a field nor a builtin
};

// "timeout", "missing field", ... -- short, lower case, for a log or a screen.
const char* failure_name(Failure f);

// dil::net::Error, as this layer calls it.
Failure failure_of(Error e);

//-----------------------------------------------------------------------------
// What comes back
//-----------------------------------------------------------------------------
//
// Every result form carries these same facts, whatever its payload. The typed
// forms add `value`, `rows`, `json`, `text`, `bytes`, or `path` and `filename`
// -- whichever the `result` clause named.

struct Outcome
{
    bool        success = false;             // an answer, a 2xx, and the mapping worked
    int         status  = 0;                 // the HTTP status, whatever happened after it
    Failure     failure = Failure::None;
    std::string message;                     // names the field, the path, or what the platform said

    int64_t total_ms     = 0;                // the whole thing
    int64_t receiving_ms = 0;                // first byte of the answer to the last
    int64_t sent = 0, received = 0;
    int     attempts = 1;

    std::string url;                         // where it ended up, after redirects
    Headers     headers;
    std::string body;                        // as it arrived, unless the block says `discard body`

    std::string summary() const;             // one line for a screen or a log
};

// What the id-keyed API gives back. The raw body is the payload there: only
// the generated class knows a declared shape to map into.
struct Result : Outcome
{
};

//-----------------------------------------------------------------------------
// The values a caller sets
//-----------------------------------------------------------------------------
//
// One slot per declared field. A generated setter writes its own index; the
// map API looks the name up and checks the text against the declared type.

class Bag
{
public:
    Bag() = default;
    explicit Bag(const RequestDesc* d);

    // What a generated setter calls. `i` is a compile-time constant there.
    void put(uint16_t i, std::string v);
    void put_list(uint16_t i, std::vector<std::string> v);

    // What make_request()'s two maps call. `header` says which map it came
    // from, so a name that is declared as a param cannot be set as a header
    // and the other way round.
    bool put_text(const std::string& name, const std::string& value, bool header,
                  Failure& why, std::string& message);

    // -1 when the declaration does not name it.
    int index_of(const std::string& name) const;

    const RequestDesc* desc() const { return desc_; }

    bool                            is_set(uint16_t i) const;
    const std::string&              text(uint16_t i) const;
    const std::vector<std::string>& list(uint16_t i) const;

    // The value to use: what was set, or the declared default. `have` is false
    // for a field that is unset and has no default.
    std::string effective(uint16_t i, bool& have) const;

private:
    struct Slot
    {
        std::string              text;
        std::vector<std::string> list;
        bool                     set = false;
    };

    const RequestDesc* desc_ = nullptr;
    std::vector<Slot>  slots_;
};

//-----------------------------------------------------------------------------
// Interpolation
//-----------------------------------------------------------------------------
//
// `{FieldName}` in a url, a base, a header value or an auth value, plus the
// builtins {id}, {now}, {cache}, {files} and {external}. `{{` is a literal
// brace. A field reference resolves to what was set, or to the field's default
// verbatim -- one level, so there is nothing to recurse into and no cycle to
// find.

// What is done to a substituted value, which depends on where it is going.
enum class Encode : uint8_t
{
    Url,    // percent-escaped, so a value cannot add a path segment or a parameter
    Raw,    // as it stands: a header value, an auth value
    File    // path separators and control characters removed, and no "." or
            // ".." segment made of a value's dots (they become '_')
};

bool interpolate(const RequestDesc& d, const Bag& b, const char* tmpl, Encode enc,
                 std::string& out, Failure& why, std::string& message);

// Where {cache}, {files} and {external} point.
//
// Nothing has to be called: the first template that names one of these asks
// the platform, once. On Android that is the activity's cache directory, its
// internal files directory and its external one; on the desktop it is
// %LOCALAPPDATA%\dil\<app>\{cache,files} and the XDG equivalents, named after
// the running executable so two previews do not share a cache.
//
// The lookup lives in dil_net_req_dirs.cpp, reached only from here, so an app
// that declares no request still links no platform-directory code -- which is
// why this was never done from dil/app/dil_app.cpp.
//
// set_dirs() overrides whatever the platform would have said, and is how a
// test, a tool or an app with its own idea of where things go says so; it has
// to be called before the first request that interpolates one.
struct Dirs
{
    std::string cache;
    std::string files;
    std::string external;
};

void        set_dirs(const Dirs& d);
const Dirs& dirs();

// mkdir -p, which a `result file` does for itself before it writes. Named here
// because an app that uploads wants the same thing for the file it is about to
// write, and there is no reason for two of them.
bool make_directories(const std::string& path);

//-----------------------------------------------------------------------------
// Making the request
//-----------------------------------------------------------------------------

// The dil::net::Request a descriptor and its values come to: the url joined
// and interpolated, the query built, the body formed, the headers set and
// every setting applied. False when something the caller had to supply is
// missing or will not go where it was declared to go, and then nothing has
// gone on the wire.
bool build(const RequestDesc& d, const Bag& b, Request& out, Failure& why, std::string& message);

// The facts of a finished dil::net::Response, as this layer states them.
void fill(Outcome& o, const Response& r, const RequestDesc& d);

// Async, on the pool. The handler runs on the frame thread, exactly once --
// including when the request never went out, which is queued for the next
// frame rather than called inline, so a screen has one path and not two.
//
// The Handle is dil::net's own, so cancel(), status() and progress() are the
// ones that already exist. A request that failed before it was sent gives back
// a Handle that names nothing.
using OutcomeHandler = std::function<void(Outcome&&)>;

// `on_worker`, when a result form has a mapping, is that mapping: it runs on
// the worker that fetched the answer, before the completion is queued, so a
// megabyte of JSON is walked into a struct off the frame thread. It is
// dil::net's own Transform hook, and the generated code keeps whatever it
// produced in state shared with the handler below. Empty for the plain result
// forms, which have nothing to do to the bytes.
//
// `on_progress` is dil::net's own as well: the frame thread, at most once a
// frame, with the latest numbers rather than a queue of every step. It is what
// an upload or a file result needs and what dil_net_req_screen.h turns into a
// DIL screen's properties.
Handle send(const RequestDesc& d, const Bag& b, OutcomeHandler on_done,
            Transform on_worker = Transform(), ProgressHandler on_progress = ProgressHandler());

// Blocking, on the calling thread -- for code that is already off the frame
// thread. Calling it on the frame thread stops the app for as long as the
// server takes. `on_worker` runs there too, inline, in the same place in the
// story, and so does `on_progress`, which has no frame to wait for.
Outcome send_blocking(const RequestDesc& d, const Bag& b, Transform on_worker = Transform(),
                      ProgressHandler on_progress = ProgressHandler());

namespace detail {

// The payload of a plain result. Moves the raw body out, and puts it back
// unless the block said `discard body` -- which is the one way a large answer
// is not held twice while the handler runs. Generated code calls it; nothing
// else should need to.
void take_body(Outcome& o, bool discard, std::string& out);
void take_body(Outcome& o, bool discard, std::vector<uint8_t>& out);

// What a `result file` leaves behind. Filled on the worker, through the same
// Transform hook a mapping uses, because the path is dil::net's own answer to
// where the bytes went and the handler never sees the Response.
struct Fetched
{
    std::string path;       // what was written, whole
    std::string filename;   // the last part of it, which is what a screen shows
    Failure     why = Failure::None;
    std::string message;
};

// The worker step of a file result: reads where the bytes went, and says so
// when nothing was written. A 2xx with no file is Failure::FileWrite; a
// transfer that broke leaves the transport's own failure to speak, with the
// partial file already removed by dil::net.
void take_file(Response& res, Fetched& out);

// ...and the frame-thread half: the outcome carries what the worker found.
void apply_file(Outcome& o, Fetched& f);

// A typed setter's value, as the text a field holds. The declared type is what
// decides the spelling, so that a bool goes on the wire as true/false and a
// real does not lose a digit on the way.
std::string text_of(int64_t v);
std::string text_of(double v);
std::string text_of(bool v);

// A request that never went out, delivered the way every other completion is:
// on the next frame, exactly once, with a Handle that names nothing. The one
// queue for it lives in dil_net_req.cpp, so every path that can fail early
// shares it.
Handle fail_later(Outcome o, OutcomeHandler on_done);

} // namespace detail

//-----------------------------------------------------------------------------
// The registry: the same request, made by its id
//-----------------------------------------------------------------------------
//
// Every block carries an id, so every request can also be made with two maps
// of strings -- which is what a screen driven by configuration, or a preview
// panel, or a test needs. The typing is thrown away there by design:
// Failure::UnknownField and Failure::BadField are what stand in for the
// compiler.
//
// An unknown *header* is sent as it stands; an unknown *param* fails, because
// only the declaration knows whether a param is query, body or
// interpolation-only.

// The generated .cpp registers its file's blocks at start-up: a pointer and a
// string per block. Everything that reads the registry lives in its own
// translation unit, so an app that only uses the generated classes links none
// of it.
void register_requests(const RequestDesc* const* descs, size_t n);

// Null when no .req declared that id.
const RequestDesc* find_request(const char* id);

// The registry walked, in the order the files registered: what a tool that
// lists every request the app declares reads (the preview panel's requests
// section). Null past the end.
size_t             request_count();
const RequestDesc* request_at(size_t i);

// Prepared but not sent: fill it in, keep it, pass it around, send it later.
class Prepared
{
public:
    Prepared() = default;
    explicit Prepared(const RequestDesc* d);

    bool valid() const { return desc_ != nullptr; }

    // Adds to or overrides what the declaration said. The first thing that
    // goes wrong is kept and comes back as the send's failure, so a chain of
    // these needs no checking between the links.
    Prepared& set_header(const std::string& name, const std::string& value);
    Prepared& set_param(const std::string& name, const std::string& value);

    Failure            failure() const { return why_; }
    const std::string& message() const { return msg_; }

    const RequestDesc* desc() const { return desc_; }
    const Bag&         bag() const { return bag_; }
    const Headers&     extra_headers() const { return extra_; }

private:
    const RequestDesc* desc_ = nullptr;
    Bag                bag_;
    Headers            extra_;   // headers the declaration does not name
    Failure            why_ = Failure::None;
    std::string        msg_;
};

using ResultHandler = std::function<void(const Result&)>;

// Adds to or overrides what the declaration said, then sends.
Handle make_request(const char* id, const Fields& headers, const Fields& params,
                    ResultHandler on_done);

Prepared prepare_request(const char* id);
Handle   make_request(Prepared& p, ResultHandler on_done);

// Blocking, on the calling thread.
Result make_request_blocking(const char* id, const Fields& headers, const Fields& params);
Result make_request_blocking(Prepared& p);

//-----------------------------------------------------------------------------
// Logging
//-----------------------------------------------------------------------------
//
// debug.dil.req on Android, DIL_REQ_LOG elsewhere: one line per request naming
// the block, what it resolved to and what came back. Separate from
// debug.dil.net, which says the same about the transport.

void set_logging(bool on);
bool logging();

// Somewhere else the same lines go, beside the platform's log: the preview
// panel's request log. Setting one turns logging on. It is called on whichever
// thread logs -- a worker as often as the frame thread -- so a sink locks what
// it writes. Null takes it away again.
using LogSink = void (*)(const char* line);
void set_log_sink(LogSink sink);

} // namespace req
} // namespace net
} // namespace dil
