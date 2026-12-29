// dil::json::write and dil::json::read -- a struct to JSON and back, by its
// fields' names, with nothing written per struct.
//
//     struct Contact { name: string, phone: string, tags: list<string>, kind: Kind }   // in a .dil
//
//     ui::Contact c = ...;
//     std::string text = dil::json::write(c).dump();     // {"name":"Ada","phone":"555","tags":["a"],"kind":"Friend"}
//
//     dil::json::Value j;
//     ui::Contact back;
//     if (dil::json::parse(text, j) && dil::json::read(j, back)) { ... }
//
//     std::vector<ui::Contact> all;                       // a list of them is an array
//     dil::json::read(j["contacts"], all);
//
// In place of a `j["name"].to_string()` and a `o.set("name", c.name)` per
// field, in two functions that must be kept in step with the struct.
//
// What is written:
//
//     int, real, bool, string     a number, true/false, a string
//     an enum of a .dil           its value's name ("Friend"); another enum, its number
//     color                       "#aarrggbb"
//     list<T>                     an array
//     map<string, T>              an object
//     a struct                    an object, a member per field, in the struct's order
//
// Reading is lenient about what is missing and strict about what is wrong: a
// member that is not there (or is null) leaves its field as it is -- so read
// into a fresh struct for the defaults, or into a loaded one to lay new
// values over it -- and a member of the wrong kind (a string where a number
// goes, an unknown enum name) leaves its field too, and read() answers false
// once everything else has been read. A list is replaced, not added to.
// Members the struct has no field for are ignored.
//
// Every struct a .dil declares takes part as it is, and an enum too: dilc
// writes a dil_visit_fields() beside each struct, which is all this needs. A
// struct of the app's own C++ joins with the same function, beside it in its
// namespace:
//
//     struct Server { std::string host; int port = 0; };
//     template <class V> void dil_visit_fields(Server& s, V&& v) { v("host", s.host); v("port", s.port); }
//
// The cost: templates, made for the structs an app reads or writes and for no
// others; an app that includes this and calls neither links nothing of it.
// point, size, rect, font and image are not written (say which fields with a
// struct of their own).
#pragma once

#include "dil/json/dil_json.h"
#include "dil/runtime/dil_color.h"

#include <cstdio>
#include <map>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace dil {
namespace json {

namespace struct_detail {

struct Probe
{
    template <class T>
    void operator()(const char*, T&) const {}
};

template <class S, class = void>
struct is_struct : std::false_type {};
template <class S>
struct is_struct<S, std::void_t<decltype(dil_visit_fields(std::declval<S&>(), std::declval<Probe&>()))>>
    : std::true_type {};

template <class T>
struct is_list : std::false_type {};
template <class T, class A>
struct is_list<std::vector<T, A>> : std::true_type {};

template <class T>
struct is_text_map : std::false_type {};
template <class V, class C, class A>
struct is_text_map<std::map<std::string, V, C, A>> : std::true_type {};

// An enum a .dil declared: dilc wrote its names beside it.
template <class E, class = void>
struct has_names : std::false_type {};
template <class E>
struct has_names<E, std::void_t<decltype(dil_enum_name(std::declval<E>()))>> : std::true_type {};

template <class T>
struct unsupported : std::false_type {};

} // namespace struct_detail

// `v` as a JSON value: see the top of this file for what each type becomes.
template <class T>
Value write(const T& v)
{
    using namespace struct_detail;
    if constexpr (is_struct<T>::value)
    {
        Value o = object();
        dil_visit_fields(const_cast<T&>(v), [&o](const char* name, auto& field) { o.set(name, write(field)); });
        return o;
    }
    else if constexpr (is_list<T>::value)
    {
        Value a = array();
        a.reserve(v.size());
        for (size_t i = 0; i < v.size(); ++i)
        {
            const typename T::value_type e = v[i];   // by value: a list<bool>'s element is no reference
            a.push_back(write(e));
        }
        return a;
    }
    else if constexpr (is_text_map<T>::value)
    {
        Value o = object();
        for (const auto& kv : v)
            o.set(kv.first, write(kv.second));
        return o;
    }
    else if constexpr (std::is_enum<T>::value)
    {
        if constexpr (has_names<T>::value)
            return Value(std::string(dil_enum_name(v)));
        else
            return Value((long long)v);
    }
    else if constexpr (std::is_same<T, bool>::value)
        return Value(v);
    else if constexpr (std::is_integral<T>::value)
    {
        if constexpr (std::is_unsigned<T>::value)
            return Value((unsigned long long)v);
        else
            return Value((long long)v);
    }
    else if constexpr (std::is_floating_point<T>::value)
        return Value((double)v);
    else if constexpr (std::is_same<T, Color>::value)
    {
        // Color is packed 0xAABBGGRR; written as a .dil writes one, alpha first.
        char buf[12];
        snprintf(buf, sizeof buf, "#%02x%02x%02x%02x", (unsigned)(v.v >> 24), (unsigned)(v.v & 0xFF),
                 (unsigned)((v.v >> 8) & 0xFF), (unsigned)((v.v >> 16) & 0xFF));
        return Value(std::string(buf));
    }
    else if constexpr (std::is_convertible<const T&, std::string>::value)
        return Value(std::string(v));
    else
    {
        static_assert(unsupported<T>::value,
                      "dil::json::write: this type is not written as JSON. A struct takes part through a "
                      "dil_visit_fields(S&, V&&) beside it (dilc writes one for every .dil struct); point, "
                      "size, rect, font and image fields are not written.");
        return Value();
    }
}

// `out` from the JSON value `j`. False when `j` is not the kind of value
// `out` is read from, or something inside it was not: what did fit has been
// read all the same.
template <class T>
bool read(const Value& j, T& out)
{
    using namespace struct_detail;
    if constexpr (is_struct<T>::value)
    {
        if (!j.is_object())
            return false;
        bool ok = true;
        dil_visit_fields(out, [&j, &ok](const char* name, auto& field) {
            const Value& member = j[name];
            if (!member.is_null())
                ok = read(member, field) && ok;
        });
        return ok;
    }
    else if constexpr (is_list<T>::value)
    {
        if (!j.is_array())
            return false;
        bool ok = true;
        out.clear();
        out.reserve(j.size());
        for (const Value& e : j)
        {
            typename T::value_type item{};
            ok = read(e, item) && ok;
            out.push_back(std::move(item));
        }
        return ok;
    }
    else if constexpr (is_text_map<T>::value)
    {
        if (!j.is_object())
            return false;
        bool ok = true;
        out.clear();
        for (const Value::Member& m : j.members())
        {
            typename T::mapped_type item{};
            ok = read(m.second, item) && ok;
            out[m.first] = std::move(item);
        }
        return ok;
    }
    else if constexpr (std::is_enum<T>::value)
    {
        if constexpr (has_names<T>::value)
        {
            if (j.is_string())
                return dil_enum_from_name(j.str(), out);
        }
        if (!j.is_int())
            return false;
        out = (T)j.to_int();
        return true;
    }
    else if constexpr (std::is_same<T, bool>::value)
    {
        if (!j.is_bool() && !j.is_number())
            return false;
        out = j.to_bool();
        return true;
    }
    else if constexpr (std::is_integral<T>::value)
    {
        if (!j.is_number())
            return false;
        out = (T)j.to_int();
        return true;
    }
    else if constexpr (std::is_floating_point<T>::value)
    {
        if (!j.is_number())
            return false;
        out = (T)j.to_double();
        return true;
    }
    else if constexpr (std::is_same<T, Color>::value)
    {
        return j.is_string() && color_from_string(j.str(), out);
    }
    else if constexpr (std::is_assignable<T&, const std::string&>::value)
    {
        if (!j.is_string())
            return false;
        out = j.str();
        return true;
    }
    else
    {
        static_assert(unsupported<T>::value,
                      "dil::json::read: this type is not read from JSON. A struct takes part through a "
                      "dil_visit_fields(S&, V&&) beside it (dilc writes one for every .dil struct); point, "
                      "size, rect, font and image fields are not read.");
        return false;
    }
}

} // namespace json
} // namespace dil
