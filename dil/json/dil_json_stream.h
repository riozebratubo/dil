// dil::json, streamed -- JSON that arrives in pieces, or is too big to hold.
//
// json::parse() wants the whole text and gives back the whole value. That is
// the right shape for an API's answer and the wrong one for a feed of fifty
// thousand rows, or for a body still coming in over the network. This is the
// other shape, in three forms over one byte-at-a-time engine:
//
//   Parser         push. feed() it the bytes in any pieces at all -- a chunk
//                  handler's, a file's blocks -- and it calls a Handler for
//                  each thing it finds: an object opening, a key, a string, a
//                  number, an array closing. Nothing is built.
//
//   Reader         pull. next() hands back one token at a time; skip() steps
//                  over the whole value a token began. The shape a hand-written
//                  mapper reads best in, and it too may be given its text a
//                  piece at a time: when the text so far runs out, next() says
//                  NeedMore rather than failing.
//
//   ElementStream  each element of one array, whole, as a Value, the moment it
//                  is complete -- and then forgotten. The array is named by a
//                  JSON Pointer ("/data/items"), or is the document itself
//                  (""), or there is no array at all and the text is one value
//                  per line (ndjson()). Memory is one element, whatever the
//                  size of the list.
//
//     auto rows = json::ElementStream("/items", [&](json::Value&& v) {
//         model.append(v["title"].to_string());
//         return true;                  // false stops
//     });
//     rows.feed(chunk, n);              // as often as there are chunks
//     rows.finish();                    // the end: false if it was not whole
//
// The rules are json::parse()'s, exactly: RFC 8259, strict, with the same two
// opt-in relaxations and the same depth limit in Options, a UTF-8 byte order
// mark skipped at the very start, strings checked as UTF-8, int64 kept apart
// from double. A text that json::parse() refuses is refused here at the same
// line, column and offset, with the same message, however it was split.
//
// Nothing throws, and every callback runs on the thread that fed the bytes.
//
// Its own translation unit: an app that parses whole documents links none of
// this, and one that streams links no network for it. The one bridge to
// dil::net -- stream_elements() below -- is a third unit again.
#pragma once

#include "dil/json/dil_json.h"

#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dil {

namespace net {
struct Request;
}

namespace json {

namespace detail {
class Engine;
}

//-----------------------------------------------------------------------------
// Push
//-----------------------------------------------------------------------------
//
// What a Parser finds, in document order. Every callback returns whether to go
// on: false stops the parse there, and feed() and finish() then return false
// with error() saying "stopped". The defaults all go on and do nothing, so a
// handler overrides only what it wants.
//
// A string arrives whole, however many pieces it was split across. A number
// arrives as integer() when it is whole and fits an int64, and as number()
// otherwise, which is the same rule json::parse() applies.

struct Handler
{
    virtual ~Handler() = default;

    virtual bool begin_object() { return true; }
    virtual bool end_object() { return true; }
    virtual bool begin_array() { return true; }
    virtual bool end_array() { return true; }

    // A member's name. The value that follows it is the next callback.
    virtual bool key(const std::string& name) { (void)name; return true; }

    virtual bool string(const std::string& s) { (void)s; return true; }
    virtual bool integer(int64_t i) { (void)i; return true; }
    virtual bool number(double d) { (void)d; return true; }
    virtual bool boolean(bool b) { (void)b; return true; }
    virtual bool null() { return true; }
};

class Parser
{
public:
    // `multiple` accepts one value after another, separated by nothing but
    // space -- which is what newline-delimited JSON is -- where the default is
    // exactly one value and nothing after it.
    explicit Parser(Handler& h, const Options& options = Options(), bool multiple = false);
    ~Parser();

    Parser(const Parser&)            = delete;
    Parser& operator=(const Parser&) = delete;

    // The next bytes. False once the text is known to be wrong -- or the
    // handler said stop -- and from then on: error() says where and why.
    bool feed(const char* data, size_t n);
    bool feed(const std::string& s) { return feed(s.data(), s.size()); }

    // There are no more bytes. True when what came was whole: a value, and
    // nothing unfinished after it. A number at the very end of the text is
    // only known to have ended here, so its callback may come from finish().
    bool finish();

    const Error& error() const;
    bool         failed() const { return !error().ok(); }

    // How many objects and arrays are open right now.
    int depth() const;

    // How many complete top-level values there have been.
    size_t values() const;

    // Where the next byte will be: what error() reports, before there is one.
    size_t offset() const;

private:
    std::unique_ptr<detail::Engine> e_;
};

//-----------------------------------------------------------------------------
// Pull
//-----------------------------------------------------------------------------

enum class TokenKind : uint8_t
{
    BeginObject,
    EndObject,
    BeginArray,
    EndArray,
    Key,          // text
    String,       // text
    Int,          // i
    Double,       // d
    Bool,         // b
    Null,
    End,          // the document is over, and was whole
    NeedMore,     // the text so far is used up and more may come: append() and ask again
    Bad           // the text is wrong -- error() says where
};

// "begin-object", "key", ... -- for a message or a log.
const char* token_name(TokenKind k);

struct Token
{
    TokenKind   kind = TokenKind::NeedMore;
    std::string text;       // Key, String
    int64_t     i = 0;      // Int
    double      d = 0.0;    // Double, and Int's value as a double
    bool        b = false;  // Bool

    bool is_value_start() const
    {
        return kind == TokenKind::BeginObject || kind == TokenKind::BeginArray ||
               kind == TokenKind::String || kind == TokenKind::Int ||
               kind == TokenKind::Double || kind == TokenKind::Bool || kind == TokenKind::Null;
    }
};

class Reader
{
public:
    // Empty, waiting for append(); close() says the text is all there.
    explicit Reader(const Options& options = Options(), bool multiple = false);

    // All of it at once: append() and close() in one.
    Reader(const char* text, size_t n, const Options& options = Options());
    explicit Reader(const std::string& text, const Options& options = Options());

    ~Reader();
    Reader(const Reader&)            = delete;
    Reader& operator=(const Reader&) = delete;

    void append(const char* data, size_t n);
    void append(const std::string& s) { append(s.data(), s.size()); }
    void close();

    // The next token. End once, after the last one, and End again after that;
    // Bad, and Bad again, once the text is wrong. The token is the Reader's
    // until the next call.
    const Token& next();

    // Step over the value the last token began: an object or an array with
    // everything in it, or nothing at all when the last token was a scalar or
    // a key's. The token after it is what next() gives back. Given too little
    // text, the rest of the skipping happens inside the next() calls that
    // follow, which answer NeedMore until it is done. False only for Bad.
    bool skip();

    // A convenience over next(): the whole value the next token begins, built,
    // and the kind of that first token. NeedMore when the text so far does not
    // hold all of it -- what was read is kept, and the next read_value(), after
    // append(), carries on from there -- Bad when it is wrong, End when there
    // is no value left. Called where no value begins (before a key, or at the
    // end of an object or array) it reads that one token, returns its kind and
    // leaves `out` alone.
    TokenKind read_value(Value& out);

    const Error& error() const;
    int          depth() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_;
};

//-----------------------------------------------------------------------------
// Element at a time
//-----------------------------------------------------------------------------

class ElementStream
{
public:
    // Called with each element, moved out; return false to stop -- feed() and
    // finish() then return false and error() says "stopped".
    using Each = std::function<bool(Value&&)>;

    // `pointer` is RFC 6901: "" is the document itself, "/items" a member,
    // "/data/0/rows" through an array's first element, "~1" and "~0" for a
    // '/' and a '~' in a name. What it names must be an array; each of that
    // array's elements is handed over as it completes. Everything outside
    // the array is read, checked and thrown away unbuilt.
    //
    // Nothing named, or something named that is not an array, is not an
    // error: there are simply no elements, and elements() says 0.
    //
    // A name that comes twice -- {"items": [1], "items": [2]} -- is the one
    // place this and json::parse() part: parse() keeps the last member, while
    // a stream has handed the first array's elements over before it can know
    // a second is coming, so each array the pointer names is streamed, 1 then
    // 2.
    ElementStream(std::string pointer, Each each, const Options& options = Options());

    // Newline-delimited JSON: one whole value after another, each handed over
    // as it completes.
    static ElementStream ndjson(Each each, const Options& options = Options());

    ElementStream(ElementStream&&) noexcept;
    ElementStream& operator=(ElementStream&&) noexcept;
    ~ElementStream();

    bool feed(const char* data, size_t n);
    bool feed(const std::string& s) { return feed(s.data(), s.size()); }
    bool finish();

    const Error& error() const;
    bool         failed() const { return !error().ok(); }

    // How many elements have been handed over so far.
    size_t elements() const;

    // Whether the named array has been seen: false at the end means the
    // document had no array there.
    bool found() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_;

    ElementStream();
};

//-----------------------------------------------------------------------------
// From the network
//-----------------------------------------------------------------------------
//
// A request's body, streamed into an ElementStream: sets `r.on_chunk`, so the
// body is never whole in memory and each element reaches `each` on the frame
// thread, in order, as the bytes that complete it arrive. The stream is handed
// back so the request's own handler can call finish() and read error() --
// which it should, since only it knows that the body is over:
//
//     net::Request r(net::Method::Get, url);
//     auto rows = json::stream_elements(r, "/results", [&](json::Value&& v) {
//         model.append(v["name"].to_string());
//         return true;
//     });
//     net::send(r, [rows](const net::Response& resp) {
//         if (resp.ok() && !rows->finish())
//             show(rows->error().summary());
//     });
//
// Defined in dil_json_net_stream.cpp, which is what calling it links.
std::shared_ptr<ElementStream> stream_elements(net::Request& r, const std::string& pointer,
                                               ElementStream::Each each,
                                               const Options& options = Options());

// The same for newline-delimited JSON.
std::shared_ptr<ElementStream> stream_ndjson(net::Request& r, ElementStream::Each each,
                                             const Options& options = Options());

} // namespace json
} // namespace dil
