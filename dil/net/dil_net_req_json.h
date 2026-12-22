// dil::net::req::map -- what a compiled `result json ...` leans on.
//
// A .req's result clause says what shape an answer is and which class it goes
// into, and dilc turns that into a mapping function per type: one that walks a
// parsed document and writes the members. This header is what those functions
// are written against -- the parse, the JSON Pointer lookup, one reader per
// declared type, and the two macros that decide between a setter and a field.
//
//     // api.req:31 -- GetPerson's result
//     bool map_GetPerson_0(const dil::json::Value& n, ::app::Person& obj, map::Ctx& ctx)
//     {
//         bool found = false;
//         const dil::json::Value& m = map::at(n, "/person/age", found);
//         if (!found) { map::missing(ctx, "app::Person.age at /person/age"); return false; }
//         int64_t v = 0;
//         if (!map::as_int(m, "app::Person.age at /person/age", v, ctx))
//             return false;
//         DIL_REQ_SET(obj, age, v);
//         return true;
//     }
//
// A translation unit of its own, and reached only from generated code: a .req
// whose results are all `string` or `bytearray` links no JSON parser, exactly
// as an app that never mentions dil::json does not.
//
// Where it runs: on the worker that fetched the answer, through dil::net's
// Transform hook, so that parsing a megabyte and walking it into a struct
// costs no frame. The two exceptions are send_into(), which fills an object
// the app already holds, and `into model`, which touches rows a view is built
// from; both of those map on the frame thread, and the worker only parses.
//
// Reading is lenient between scalars, which is the one place this layer is not
// strict: a server that quotes its numbers, or answers 1 for true, should not
// fail a screen. A value that no conversion reaches -- an object where a
// string was declared -- is Failure::BadMember, naming the member and the
// path. JSON null counts as absent, so the member's default applies.
#pragma once

#include <stdint.h>

#include <string>
#include <utility>
#include <vector>

#include "dil/json/dil_json.h"
#include "dil/net/dil_net_req.h"

namespace dil {
namespace net {
namespace req {
namespace map {

//-----------------------------------------------------------------------------
// What went wrong, if anything
//-----------------------------------------------------------------------------
//
// One of these travels with a mapping and comes back with the first thing that
// stopped it. A mapping function returns false the moment it fills one in, so
// the message names the member that actually failed rather than the last one
// looked at.

struct Ctx
{
    Failure     why = Failure::None;
    std::string message;

    bool ok() const { return why == Failure::None; }

    void fail(Failure f, std::string m)
    {
        if (why != Failure::None)
            return;   // the first one is the one worth reporting
        why     = f;
        message = std::move(m);
    }
};

// A declared member with no default that the answer does not hold.
// `where` is "app::Person.age at /person/age" -- the member, and where it was
// looked for.
void missing(Ctx& ctx, const char* where);

// The same, for something that never had a default to fall back on: the array
// a `result json array path "..."` names.
void absent(Ctx& ctx, const char* where);

// The payload of a mapped result, shared between the worker that fills it and
// the frame thread that hands it to the handler. Generated code holds one in a
// shared_ptr; nothing else needs it.
template <class T>
struct Mapped
{
    T   value{};
    Ctx ctx;
};

// The mapping's verdict, folded into the outcome the handler sees: a request
// that arrived but would not map is not a success, and says why.
void apply(Outcome& o, const Ctx& ctx);

//-----------------------------------------------------------------------------
// Reading the document
//-----------------------------------------------------------------------------

// The body, parsed. False fills `ctx` with Failure::BadJson and where the
// parse stopped.
bool parse(const std::string& body, ::dil::json::Value& out, Ctx& ctx);

// The value at a JSON Pointer (RFC 6901), relative to `root`: "/a/b", "/0" for
// an array element, "" for the node itself, with ~1 for a '/' in a name and ~0
// for a '~'. `found` is false when a step is not there and when what it
// reaches is null -- a null and an absent member are the same thing to a
// declared member, so a default covers both.
const ::dil::json::Value& at(const ::dil::json::Value& root, const char* pointer, bool& found);

//-----------------------------------------------------------------------------
// A value, in the declared type
//-----------------------------------------------------------------------------
//
// Lenient between scalars and strict about everything else. False means
// Failure::BadMember, and `ctx` names the member, the path, what was declared
// and what was there.

bool as_string(const ::dil::json::Value& v, const char* where, std::string& out, Ctx& ctx);
bool as_int(const ::dil::json::Value& v, const char* where, int64_t& out, Ctx& ctx);
bool as_real(const ::dil::json::Value& v, const char* where, double& out, Ctx& ctx);
bool as_bool(const ::dil::json::Value& v, const char* where, bool& out, Ctx& ctx);

// An array of them, for a `list<string>` member.
bool as_string_list(const ::dil::json::Value& v, const char* where, std::vector<std::string>& out,
                    Ctx& ctx);

// What a nested object or a list member needs before it walks: that the thing
// it found is the kind of thing it was declared to be.
bool expect_array(const ::dil::json::Value& v, const char* where, Ctx& ctx);
bool expect_object(const ::dil::json::Value& v, const char* where, Ctx& ctx);

//-----------------------------------------------------------------------------
// A setter when there is one, the field when there is not
//-----------------------------------------------------------------------------
//
// dilc does not parse C++, so which of these a class wants is decided here, by
// the compiler, at the point the generated code writes a member:
//
//     struct Person { int64_t age; };                     obj.age = v
//     class  Person { public: void set_age(int64_t); };   obj.set_age(v)
//     // and a DIL-generated screen, whose set_age() ORs the dirty mask
//
// A class that has neither is a C++ error in the generated file, and the line
// above it carries the .req file and line so the error points home.
//
// The trick is a trailing return type on a generic lambda: substituting the
// object's type checks `o.set_age(v)` in the immediate context, so a class
// without that setter is a deduction failure rather than an error, and the
// second overload -- the field -- is the one that remains.

template <class Obj, class V, class WithSetter, class WithField>
auto assign_(Obj& o, V&& v, WithSetter s, WithField, int) -> decltype(s(o, (V &&)v), void())
{
    s(o, (V &&)v);
}

template <class Obj, class V, class WithSetter, class WithField>
void assign_(Obj& o, V&& v, WithSetter, WithField f, long)
{
    f(o, (V &&)v);
}

template <class Obj, class V, class WithSetter, class WithField>
void assign(Obj& o, V&& v, WithSetter s, WithField f)
{
    assign_(o, (V &&)v, s, f, 0);
}

template <class Obj, class WithGetter, class WithField>
auto read_(const Obj& o, WithGetter g, WithField, int) -> decltype(g(o))
{
    return g(o);
}

template <class Obj, class WithGetter, class WithField>
auto read_(const Obj& o, WithGetter, WithField f, long) -> decltype(f(o))
{
    return f(o);
}

template <class Obj, class WithGetter, class WithField>
auto read(const Obj& o, WithGetter g, WithField f) -> decltype(read_(o, g, f, 0))
{
    return read_(o, g, f, 0);
}

} // namespace map
} // namespace req
} // namespace net
} // namespace dil

// obj.set_<name>(value) if that compiles, obj.<name> = value otherwise.
#define DIL_REQ_SET(obj_, name_, value_)                                                      \
    ::dil::net::req::map::assign(                                                             \
        (obj_), (value_),                                                                     \
        [](auto& o__, auto&& v__)                                                             \
            -> decltype(o__.set_##name_(static_cast<decltype(v__)>(v__)), void()) {           \
            o__.set_##name_(static_cast<decltype(v__)>(v__));                                 \
        },                                                                                    \
        [](auto& o__, auto&& v__) { o__.name_ = static_cast<decltype(v__)>(v__); })

// obj.<name>() if that compiles, obj.<name> otherwise: how `key "id"` reads
// the member it merges by.
#define DIL_REQ_GET(obj_, name_)                                                              \
    ::dil::net::req::map::read(                                                               \
        (obj_), [](const auto& o__) -> decltype(o__.name_()) { return o__.name_(); },         \
        [](const auto& o__) -> decltype((o__.name_)) { return o__.name_; })
