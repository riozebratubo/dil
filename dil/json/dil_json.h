// dil::json -- JSON, for a DIL app.
//
// Enough of it to talk to an API and no more: parse text into a value, read
// what is in it, build one, print it back.
//
//     dil::net::get(url, [](const dil::net::Response& r) {
//         const dil::json::Value v = r.json();
//         title = v["slideshow"]["title"].to_string();
//         for (const auto& slide : v["slideshow"]["slides"])
//             rows.push_back(slide["title"].to_string());
//     });
//
// One value type does everything. A Value is null, a bool, a number, a string,
// an array or an object; it owns what is under it, it copies and moves like any
// other value, and the same type that comes out of parse() goes into dump():
//
//     dil::json::Value body = dil::json::object();
//     body["from"]    = "DIL";
//     body["version"] = 13;
//     dil::net::post(url, body.dump(), "application/json", handler);
//
// Numbers keep their kind. An integer literal that fits in an int64 stays an
// int64, so a nineteen-digit id survives a round trip unchanged; anything with
// a fraction or an exponent is a double, printed back with the shortest text
// that reads as the same number. to_int() and to_double() convert either way,
// so a screen never has to know which the server sent.
//
// Reading never fails. A key that is not there, or one holding the wrong kind
// of thing, reads as the default: v["a"]["b"].to_int(-1) is -1 whether "a" is
// missing, is a string or is an object without a "b", and nothing has to be
// checked in between. has(), is_*() and type() say what is really there when
// that matters.
//
// Parsing is strict -- RFC 8259, no comments, no trailing commas, no NaN --
// and says where it stopped: Error carries a line, a column and a message.
// Options turns on the two relaxations a hand-written file wants, and caps how
// deep a document may nest, so a hostile payload comes back as an error rather
// than as a blown stack. Nothing here throws; the runtime is built
// -fno-exceptions.
//
// Pay for what you use: this is one translation unit, and Response::json() is
// another, so an app that fetches without parsing links no JSON at all and an
// app that never mentions dil::json links neither.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace dil {
namespace json {

//-----------------------------------------------------------------------------
// What a value is
//-----------------------------------------------------------------------------

enum class Type : uint8_t
{
    Null,
    Bool,
    Int,        // a whole number that fits in an int64
    Double,     // anything else numeric
    String,
    Array,
    Object
};

// "null", "bool", "int", ... -- for a message or a log.
const char* type_name(Type t);

//-----------------------------------------------------------------------------
// Why a parse stopped
//-----------------------------------------------------------------------------

struct Error
{
    int         line   = 0;    // 1-based, counting '\n'
    int         column = 0;    // 1-based, in bytes
    size_t      offset = 0;    // from the start of the text
    std::string message;       // lower case, no trailing stop

    bool ok() const { return message.empty(); }

    // "3:17: expected ',' or '}'", or empty when there was no error.
    std::string summary() const;
};

//-----------------------------------------------------------------------------
// What a parse will put up with
//-----------------------------------------------------------------------------
//
// The defaults are plain JSON. The two relaxations are for text a person
// wrote -- a config file kept beside an app -- and are off for anything that
// came off the network, which is what a server is entitled to be held to.

struct Options
{
    bool comments       = false;   // // to end of line, and /* ... */
    bool trailing_commas = false;  // [1, 2, 3,] and {"a": 1,}

    // How deep arrays and objects may nest before the parse gives up. The
    // parser is recursive, so this is what stands between a document and the
    // stack.
    int max_depth = 128;
};

//-----------------------------------------------------------------------------
// A value
//-----------------------------------------------------------------------------

class Value
{
public:
    using Member  = std::pair<std::string, Value>;
    using Members = std::vector<Member>;
    using Array   = std::vector<Value>;

    Value() = default;
    Value(const Value& o)
        : t_(o.t_), u_(o.u_), s_(o.s_), a_(o.a_), o_(o.o_), idx_(o.idx_ ? new KeyIndex(*o.idx_) : nullptr)
    {
    }
    Value(Value&&) noexcept = default;

    // Through a temporary, so that "v = v["data"]" -- assigning a value one of
    // its own children -- reads the child before the members holding it are
    // replaced. Member-wise, the child is destroyed half way through its own
    // copy, and a move frees it before stealing from it.
    Value& operator=(const Value& o)
    {
        if (this != &o)
        {
            Value tmp(o);
            swap(tmp);
        }
        return *this;
    }
    Value& operator=(Value&& o) noexcept
    {
        if (this != &o)
        {
            Value tmp(std::move(o));
            swap(tmp);
        }
        return *this;
    }
    void swap(Value& o) noexcept
    {
        std::swap(t_, o.t_);
        std::swap(u_, o.u_);
        s_.swap(o.s_);
        a_.swap(o.a_);
        o_.swap(o.o_);
        idx_.swap(o.idx_);
    }

    Value(decltype(nullptr)) {}
    Value(bool b) : t_(Type::Bool) { u_.b = b; }
    Value(int i) : t_(Type::Int) { u_.i = i; }
    // long and unsigned long too: they are what int64_t and size_t are on
    // Android, Linux and macOS, where without them Value(id) or v.size() was
    // ambiguous -- code that built on Windows (long long there) did not build.
    Value(long i) : t_(Type::Int) { u_.i = (int64_t)i; }
    Value(long long i) : t_(Type::Int) { u_.i = (int64_t)i; }
    Value(unsigned u) : t_(Type::Int) { u_.i = (int64_t)u; }
    Value(unsigned long u) : Value((unsigned long long)u) {}
    // Past INT64_MAX a double, as the parser makes of such a number, rather
    // than a negative int that was never sent.
    Value(unsigned long long u) : t_(u > 9223372036854775807ull ? Type::Double : Type::Int)
    {
        if (t_ == Type::Int)
            u_.i = (int64_t)u;
        else
            u_.d = (double)u;
    }
    Value(double d) : t_(Type::Double) { u_.d = d; }
    Value(float f) : t_(Type::Double) { u_.d = (double)f; }
    Value(const char* s) : t_(Type::String), s_(s ? s : "") {}
    Value(std::string s) : t_(Type::String), s_(std::move(s)) {}

    //-- what it is -----------------------------------------------------------

    Type type() const { return t_; }

    bool is_null() const { return t_ == Type::Null; }
    bool is_bool() const { return t_ == Type::Bool; }
    bool is_int() const { return t_ == Type::Int; }
    bool is_double() const { return t_ == Type::Double; }
    bool is_number() const { return t_ == Type::Int || t_ == Type::Double; }
    bool is_string() const { return t_ == Type::String; }
    bool is_array() const { return t_ == Type::Array; }
    bool is_object() const { return t_ == Type::Object; }

    // Anything but null. `if (v["name"])` reads as "is there a name".
    explicit operator bool() const { return t_ != Type::Null; }

    //-- reading it -----------------------------------------------------------
    //
    // Never fails, never throws: the wrong kind of thing, or nothing at all,
    // is the default. A number reads as a number whichever kind it is, and a
    // bool counts as 1 and 0, because an API that answers 1 for true is a
    // thing that happens. A string is not turned into a number, nor a number
    // into a string -- dump() is how a value becomes text.

    bool        to_bool(bool def = false) const;
    int64_t     to_int(int64_t def = 0) const;
    double      to_double(double def = 0.0) const;
    std::string to_string(const std::string& def = std::string()) const;

    // The string itself, without a copy; empty for anything that is not one.
    const std::string& str() const;

    //-- arrays and objects ---------------------------------------------------

    // Elements, or members. 0 for anything else -- a string's length is
    // str().size(), not this.
    size_t size() const;
    bool   empty() const { return size() == 0; }

    // A member by name, or an element by index, or the shared null when there
    // is no such thing. Reading never creates anything: this is the const
    // overload, and it is the one a parsed document should be read through.
    const Value& operator[](const char* key) const;
    const Value& operator[](const std::string& key) const { return (*this)[key.c_str()]; }
    const Value& operator[](size_t index) const;
    const Value& operator[](int index) const { return (*this)[(size_t)index]; }

    // The same, for building: a value reached this way is created if it was
    // not there, and a null becomes the object or the array it is being used
    // as. So `body["user"]["name"] = "Ada"` makes both.
    //
    // Which is why a document being *read* should be held as a `const Value&`
    // -- as parse() and Response::json() hand it over -- so that a key that is
    // not there stays not there.
    Value& operator[](const char* key);
    Value& operator[](const std::string& key) { return (*this)[key.c_str()]; }
    Value& operator[](size_t index);
    Value& operator[](int index) { return (*this)[(size_t)index]; }

    // Is there a member of this name, whatever it holds.
    bool has(const std::string& key) const;

    // The member, or null. What operator[] does, spelled out for a call that
    // reads better.
    const Value& get(const std::string& key) const { return (*this)[key.c_str()]; }
    const Value& at(size_t index) const { return (*this)[index]; }

    // The members of an object, in the order they were parsed or set. An
    // array's elements are reached with operator[] and the iterators below.
    const Members& members() const;

    // Iterating a Value iterates an array's elements -- `for (auto& e : v)` --
    // and an object or a scalar is an empty range. An object is walked with
    // members(), since a member without its name is half of it.
    const Value* begin() const;
    const Value* end() const;

    //-- building one ---------------------------------------------------------

    // Becomes an object or an array, dropping whatever it was.
    Value& make_object();
    Value& make_array();

    // Set a member, replacing one of the same name. Chainable, and it makes
    // this an object if it was not one.
    Value& set(const std::string& key, Value v);

    // Append an element, making this an array if it was not one.
    Value& push_back(Value v);

    // Remove a member. True if there was one.
    bool remove(const std::string& key);

    // Back to null, keeping nothing.
    void clear();

    // Room for `n` members or elements, for a loop that knows how many.
    void reserve(size_t n);

    //-- printing it ----------------------------------------------------------

    // JSON text. `indent` of 0 is one line with no spaces -- what a request
    // body wants; anything more pretty-prints with that many spaces a level,
    // which is what a log or a screen wants.
    //
    // A double that is not finite has no JSON spelling and is printed as null.
    std::string dump(int indent = 0) const;
    void        dump_to(std::string& out, int indent = 0) const;

    // The null every missing key reads as. Shared, and never written: the
    // mutable operator[] creates a real one rather than handing this back.
    static const Value& null();

private:
    // Which of the three carries the value depends on t_, and the other two
    // are empty. Keeping them side by side rather than in a union of pointers
    // costs a few bytes a node and saves an allocation, a destructor switch
    // and the code that goes with them -- which is the trade this module is
    // meant to make.
    union Scalar
    {
        bool    b;
        int64_t i;
        double  d;
    };

    Type    t_ = Type::Null;
    Scalar  u_ = {};
    std::string s_;      // String
    Array       a_;      // Array
    Members     o_;      // Object

    // An object's names to their place in o_, once it has kIndexFrom members:
    // a lookup by name was a scan, so building a map of n keys with set() or
    // operator[] was quadratic, and so was reading every key of a big parsed
    // one (review 2026-11-20c). Kept up by every change made through Value and
    // handed over by the parsers; only ever made by a change, never by a
    // lookup, so a const Value read from several threads is not written. Taken
    // as stale (and not used) when its size is not o_'s.
    using KeyIndex = std::unordered_map<std::string, size_t>;
    static constexpr size_t   kIndexFrom = 16;
    std::unique_ptr<KeyIndex> idx_;

    // The last member of this name, or null. Backwards, so that a duplicate
    // key behaves the way a browser's JSON.parse() does: the last one wins,
    // and set() replaces that one rather than adding another.
    const Value* find_(const char* key) const;

    // The parser, which fills an object's members directly: set() looks each
    // name up, which over a big object is quadratic.
    friend struct ParseAccess;
};

//-----------------------------------------------------------------------------
// Making one
//-----------------------------------------------------------------------------

// An empty object, and an empty array, to start building from.
Value object();
Value array();

//-----------------------------------------------------------------------------
// Parsing
//-----------------------------------------------------------------------------
//
// True when the whole text was one JSON value and nothing followed it but
// space. False leaves `out` null and fills `err`, which may be omitted.
//
// The text is UTF-8 and is checked: an unpaired surrogate in a \u escape, or a
// byte sequence that is not UTF-8, is an error rather than something passed
// through to bite a renderer later. A UTF-8 byte order mark at the start is
// skipped, since a file written on Windows may well have one.

bool parse(const char* text, size_t length, Value& out, Error* err = nullptr,
           const Options& options = Options());

bool parse(const std::string& text, Value& out, Error* err = nullptr,
           const Options& options = Options());

//-----------------------------------------------------------------------------
// Escaping, on its own
//-----------------------------------------------------------------------------

// A JSON string literal, quotes and all, for code that is assembling text by
// hand rather than building a Value.
std::string quote(const std::string& utf8);

} // namespace json
} // namespace dil
