// DIL - what a `Navigator` needs at run time.
//
// The routes themselves are compiled: a .nav is lowered to a global whose
// route functions emit a signal, and the component that writes `Navigator`
// gets one handler per route that writes the arguments, creates the page when
// nobody wrote one, and pushes it -- straight-line code, a `switch` and the
// StackView's own functions. What cannot be compiled is here:
//
//   * the back stack: which routed page is up, on which stack, opened when --
//     one small entry per page, ordered by recency across every stack the
//     Navigator manages;
//   * keeping it true when the app moves the stacks itself (`stack.pop()`, a
//     page pushed into another stack): every StackView change is heard, and an
//     entry whose page left every stack is dropped, its page destroyed when
//     the Navigator made it;
//   * Back: the newest entry on a visible stack, its page asked first;
//   * the persisted text, and parsing a link's path.
//
// Reached only from generated code that wrote a Navigator or declared a .nav,
// so an app with neither links none of it.
#pragma once

#include <stdint.h>

#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_pool.h"

namespace dil {

//-----------------------------------------------------------------------------
// Links and persisted lines
//-----------------------------------------------------------------------------

// What is left of `url` once one of the app's link prefixes is taken off --
// "myapp:" (with or without the "//" after it) or "https://example.com/app" --
// with the query and the fragment dropped and no slash at either end. A url
// with no scheme at all is a path already ("book/42"). False when it has a
// scheme none of the prefixes is.
bool nav_strip_link(const std::string& url, const char* const* prefixes, int n, std::string& rest);

// "book/42" -> {"book", "42"}; empty segments are kept, so "a//b" is three.
void nav_split(const std::string& path, char sep, std::vector<std::string>& out);

// A path segment or a persisted field, read strictly: an int is digits with an
// optional '-', and must fit; a bool is true/false/1/0; a color is 6 or 8 hex
// digits (rrggbb, rrggbbaa); a string is percent-decoded and must decode.
bool nav_parse(const std::string& s, int& v);
bool nav_parse(const std::string& s, float& v);
bool nav_parse(const std::string& s, double& v);   // a .dil's real
bool nav_parse(const std::string& s, bool& v);
bool nav_parse(const std::string& s, Color& v);
bool nav_parse(const std::string& s, std::string& v);
bool nav_parse(const std::string& s, std::vector<int>& v);           // a,b,c
bool nav_parse(const std::string& s, std::vector<std::string>& v);   // each encoded

// The other way: what nav_parse() reads back. Strings are percent-encoded, so
// a field never holds '/', ',', a tab or a line break of its own.
std::string nav_text(int v);
std::string nav_text(float v);
std::string nav_text(double v);   // a .dil's real
std::string nav_text(bool v);
std::string nav_text(Color v);
std::string nav_text(const std::string& v);
std::string nav_text(const std::vector<int>& v);
std::string nav_text(const std::vector<std::string>& v);

// `prefix` and a path, as <route>Url() builds it: "myapp:" + "book/42" is
// "myapp://book/42"; an https prefix gets a '/'; no prefix is the path alone.
std::string nav_link(const char* prefix, const std::string& path);

class Popup;

//-----------------------------------------------------------------------------
// Enums, structs and a path's query part
//-----------------------------------------------------------------------------
//
// An enum dilc wrote is written by its value's name (dil_enum_name() and
// dil_enum_from_name(), generated beside it and found by argument-dependent
// lookup). A struct dilc wrote is flattened into query keys, one per field,
// dotted onto the key it is given -- `f.from=2024&f.tags=a,b` -- through the
// dil_visit_fields() generated beside it; in a persisted line it is that text,
// percent-encoded as one field.

using NavQueryItems = std::vector<std::pair<std::string, std::string>>;

// The query part of `url` (after '?', before '#'): keys percent-decoded,
// values as they are (nav_parse decodes what it reads).
void nav_query_of(const std::string& url, NavQueryItems& out);

// A key, percent-encoded for a query.
std::string nav_query_key(const std::string& key);

namespace nav_detail {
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
inline std::string dotted(const std::string& prefix, const char* field)
{
    return prefix.empty() ? std::string(field) : prefix + "." + field;
}
} // namespace nav_detail

template <class E>
auto nav_text(E v) -> std::enable_if_t<std::is_enum<E>::value, std::string>
{
    return dil_enum_name(v);
}
template <class E>
auto nav_parse(const std::string& s, E& v) -> std::enable_if_t<std::is_enum<E>::value, bool>
{
    std::string name;
    return nav_parse(s, name) && dil_enum_from_name(name, v);
}

// key=value for a scalar, a list or an enum; a struct's fields, dotted.
template <class T>
void nav_query_put(std::string& q, const std::string& key, const T& v)
{
    if constexpr (nav_detail::is_struct<T>::value)
    {
        T& s = const_cast<T&>(v);
        dil_visit_fields(s, [&](const char* f, auto& x) { nav_query_put(q, nav_detail::dotted(key, f), x); });
    }
    else
    {
        if (!q.empty())
            q += '&';
        q += nav_query_key(key);
        q += '=';
        q += nav_text(v);
    }
}

// 1 found and read, 0 not there, -1 there and unreadable. A struct is there
// when any of its fields is; a field left out keeps what it had.
template <class T>
int nav_query_get(const NavQueryItems& q, const std::string& key, T& v)
{
    if constexpr (nav_detail::is_struct<T>::value)
    {
        int  any = 0;
        bool bad = false;
        dil_visit_fields(v, [&](const char* f, auto& x) {
            const int r = nav_query_get(q, nav_detail::dotted(key, f), x);
            if (r < 0)
                bad = true;
            else if (r > 0)
                any = 1;
        });
        return bad ? -1 : any;
    }
    else
    {
        for (const auto& kv : q)
            if (kv.first == key)
                return nav_parse(kv.second, v) ? 1 : -1;
        return 0;
    }
}

// A struct as one persisted field, and back.
template <class S>
auto nav_text(const S& s) -> std::enable_if_t<nav_detail::is_struct<S>::value, std::string>
{
    std::string q;
    nav_query_put(q, std::string(), s);
    return nav_text(q);
}
template <class S>
auto nav_parse(const std::string& text, S& s) -> std::enable_if_t<nav_detail::is_struct<S>::value, bool>
{
    std::string q;
    if (!nav_parse(text, q))
        return false;
    NavQueryItems items;
    nav_query_of("?" + q, items);
    return nav_query_get(items, std::string(), s) >= 0;
}

// A path segment: anything a field reads but a struct, which has no place
// between two slashes.
template <class T>
bool nav_parse_segment(const std::string& s, T& v)
{
    static_assert(!nav_detail::is_struct<T>::value,
                  "a route's struct parameter goes in the query part of its path: ?key={param}");
    return nav_parse(s, v);
}

// A string segment that is exactly '%' is an empty value: <route>Url() writes
// one where "" would leave "a//b" or a trailing '/', which the link trimming
// eats. A real "%" travels hex-escaped, so "%25" still reads back as "%"
// (dilc review pass 2, 2026-10-18).
inline bool nav_parse_segment(const std::string& s, std::string& v)
{
    if (s == "%")
    {
        v.clear();
        return true;
    }
    return nav_parse(s, v);
}

//-----------------------------------------------------------------------------
// Windows
//-----------------------------------------------------------------------------

// What `Nav.in(window)` hands the route: a number standing for that Window
// element's window (0 for none: the active window's Navigator serves it).
int nav_window_token(const Item* window);

// Where a Navigator is in the tree, for the window it serves.
void navigator_place(void* nav, const Item* item);

// Whether this Navigator serves a route called with `target`: the one in the
// window `Nav.in(window)` named, else -- when its table has more than one --
// the one in the window last pressed in, else the main window's.
bool navigator_serves(void* nav, int target);

//-----------------------------------------------------------------------------
// Popup routes
//-----------------------------------------------------------------------------

// A popup route was served: `page` (a Popup, Dialog, Drawer or Menu the
// Navigator made) is open over whatever was up.
void navigator_opened_popup(void* nav, int route, Item* page, Popup* popup, HandleRef made);

// Its closed() was said: the entry goes, and the popup with it, in the frame.
void navigator_popup_closed(void* nav);

// A popup control's open(), with the frame's context when the generated
// function takes one.
template <class T>
auto nav_popup_open(T& p, const Ctx& c, int) -> decltype(p.fn_open(c), void())
{
    p.fn_open(c);
}
template <class T>
auto nav_popup_open(T& p, const Ctx&, long) -> decltype(p.fn_open(), void())
{
    p.fn_open();
}

//-----------------------------------------------------------------------------
// The Navigator
//-----------------------------------------------------------------------------

// Everything is keyed by the Navigator element's address, as a StackView's
// stack is keyed by the StackView's.

// The control says how it is told that a stack changed: `poke(nav)` bumps a
// property whose change handler calls navigator_changed() in the frame.
void navigator_watch(void* nav, void (*poke)(void*));
void navigator_drop(void* nav);

// What the generated code says once, before the first route is served: the
// table's name (for Nav.back()), the stacks it manages in the order its
// dispatch numbers them, whether it persists, and how `current` and `depth`
// reach the global. Says false when it was already set up.
bool navigator_setup(void* nav, const char* table, void* const* stacks, int nstacks, bool persist,
                     void (*publish)(int current, int depth));

// Where `page` is among the managed stacks: which one (`k`, the dispatch's
// number) and where on it. False when it is on none.
bool navigator_find(void* nav, const Item* page, int& k, int& index);

// A route was served: `page` is now up on stack `k`. Its entry moves to the
// newest place (a page popped back to is the newest again) or is made. `made`
// is the page's handle when the Navigator created it. `line` is the persisted
// form, empty when the Navigator does not persist.
void navigator_opened(void* nav, int route, Item* page, int k, HandleRef made, std::string line);

// A stack changed under it: entries whose page left every stack go, created
// pages are destroyed once they have finished sliding out, and `current`,
// `depth` and the persisted text follow.
void navigator_changed(void* nav);

// Nav.back(): whether there is an entry Back would pop, and doing it. The
// table's name finds the Navigator, since the global's unit cannot name it.
// The signal reaches every Navigator serving the table -- one per window --
// so navigator_back answers only for the active window's; the rest say false
// (dilc review pass 2, 2026-10-18).
bool navigator_can_back(const char* table);
bool navigator_back(void* nav, const Ctx& c);

// The text persisted last time, one line per entry, oldest first; empty when
// there is none or the Navigator does not persist. Read once, at setup.
std::string navigator_saved(void* nav);

// Created pages come from a pool per type that keeps one spare: the common
// open, back, open again allocates nothing after the first time, and a deep
// chain of one type gives its memory back once it is popped.
template <class T>
void nav_drop_created(Instance* i)
{
    Pool<T>& p = pool_of<T>();
    p.drop(static_cast<T*>(i));
    p.trim(1);
}

// A page made into a stack's box, owned by the component that writes the
// Navigator as anything it created is, and attached to the frame at once.
template <class T>
Handle<T> nav_create(Component& owner, Item& box, const Ctx* c)
{
    T* t = pool_of<T>().make();
    return Handle<T>(owner.dil_created_.add(t, box, -1, &nav_drop_created<T>, c));
}

// A page's `function routed()`, called after the route wrote its arguments:
// with the frame context when the generated function takes one, without when
// it does not -- which dilc decides after the Navigator's code is written.
template <class T>
auto nav_routed(T& page, const Ctx& c, int) -> decltype(page.fn_routed(c), void())
{
    page.fn_routed(c);
}
template <class T>
auto nav_routed(T& page, const Ctx&, long) -> decltype(page.fn_routed(), void())
{
    page.fn_routed();
}

// The stack placeOf chose, by the dispatch's number: the generated
// dilnav_where(), with the frame context or without, as dilc decided.
template <class S, class R>
auto nav_where(S& self, const Ctx& c, R route, int) -> decltype(self.fn_dilnav_where(c, route))
{
    return self.fn_dilnav_where(c, route);
}
template <class S, class R>
auto nav_where(S& self, const Ctx&, R route, long) -> decltype(self.fn_dilnav_where(route))
{
    return self.fn_dilnav_where(route);
}

// For a suite: how many entries the Navigator holds, and each one's route.
int navigator_depth(void* nav);
int navigator_route_at(void* nav, int index);

} // namespace dil
