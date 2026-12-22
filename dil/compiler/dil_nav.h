// dilc - the fourth front end: .nav, the routes an app declares.
//
//     // app.nav
//     routes Nav
//
//     route settings()                     -> SettingsScreen
//     route book(id: int)                  -> BookDetailPage   path "book/{id}"
//     route logs(ids: list<int>)           -> LogsViewerScreen
//
// A .nav is not compiled on its own terms the way a .req or a .qry is: it is
// lowered to an ordinary `global` -- an enum of the routes, a typed function
// per route that emits a signal, the matcher, the link builders -- and that
// text goes through the .dil front end, so a route call is a global function
// call and `Nav.current` is a global property, with everything those already
// are (version counters, C++ setters, signals delivered in the frame).
//
// The other half is the `Navigator` element a component writes: nav_lower()
// rewrites it, before sema, into the generic Navigator control plus the
// dispatch -- one handler per route, native C++ that writes the arguments
// into the target, creates it when nobody wrote one, and pushes it.
#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "dil_ast.h"
#include "dil_lexer.h"

namespace dilc {

struct NavParam
{
    Loc         loc;
    std::string name;
    Type        type;   // Int, Real, Bool, String, Color, list<int>, list<string>,
                        // or Named: an enum or a struct a .dil the .nav imports declares

    // `page: int = 1`: optional, and then in the path's query
    // part; what a call or a link that leaves it out passes, as DIL and as C++.
    bool        has_def = false;
    std::string def_dil;
    std::string def_cxx;
    // A Named default as written, for nav_check_types(): `Sort.ByDate` gives
    // "ByDate", `{}` sets def_braces.
    std::string def_member;
    bool        def_braces = false;
};

// One `key={param}` of a path's query part ("search/{q}?page={page}").
struct NavQuery
{
    std::string key;
    int         param = -1;
};

// One segment of a path: a literal, or a {hole} naming a parameter.
struct NavSeg
{
    bool        hole  = false;
    std::string text;         // the literal, or the hole's name
    int         param = -1;   // the hole's parameter
};

struct NavRoute
{
    Loc                   loc;
    std::string           name;
    std::vector<NavParam> params;
    std::string           target;
    Loc                   target_loc;
    bool                  has_path = false;
    std::string           path;
    Loc                   path_loc;
    std::vector<NavSeg>   segs;
    std::vector<NavQuery> query;       // the path's query part
    int                   value = 0;   // its value in the enum; `none` is 0

    // `-> DeleteDialog popup [over book]`: a Popup or Dialog
    // opened over whatever page is on top; `over` is the route a link opens
    // first, its parameters taken by name from this one's.
    bool                  popup = false;
    std::string           over;
    Loc                   over_loc;

    // `reload` / `keep`: what opening its held page while it is up does --
    // pushed again with the slide, or popped back to. -1 when neither is
    // written: the Navigator's `reload:` decides.
    int                   reload = -1;
    Loc                   reload_loc;
};

struct NavFile
{
    std::string           source;     // the .nav's path, for messages
    std::string           stem;       // "app" for app.nav: the header is app.nav.h
    Loc                   loc;
    std::string           name;       // the table: `routes Nav`
    std::vector<NavRoute> routes;
    // `import "types.dil"`: where the enums and structs the
    // routes' parameters name are declared; copied into the lowered global.
    std::vector<std::string> imports;
    // Per import: a file that calls the table itself (a routed screen that
    // also declares the types) is not imported by the global -- that would be
    // a cycle -- but its enums and structs are copied in as text: a
    // types-only overlay (dilc review 2026-10-19 RN-7, user decision). Empty
    // for an ordinary import.
    std::vector<std::string> import_types;
    std::vector<char>        import_calls;   // 1: the file calls the table

    const NavRoute* find(const std::string& n) const
    {
        for (const NavRoute& r : routes)
            if (r.name == n)
                return &r;
        return nullptr;
    }
    std::string enum_name() const { return name + "Route"; }
};

// The .nav files a .dil is compiled against (--routes).
struct NavCatalog
{
    std::vector<std::shared_ptr<NavFile>> files;

    const NavFile* find(const std::string& table) const
    {
        for (const auto& f : files)
            if (f->name == table)
                return f.get();
        return nullptr;
    }
};

NavFile nav_parse(const std::vector<Token>& toks, Diags& d);

// Everything about the file alone: names, types, paths.
bool nav_check(NavFile& f, Diags& d);

// The global the file stands for, as .dil text. `links` are dil_app(LINKS ...)'s
// words ("myapp:", "https://example.com/app"); the first is what <route>Url()
// builds.
// `map`, when given, collects (overlay line, .nav route line) pairs so a
// diagnostic over the generated text can point at the route it derives from
// (dilc review 2026-10-18).
std::string nav_global_text(const NavFile& f, const std::vector<std::string>& links,
                            std::vector<std::pair<int, int>>* map = nullptr);

// Reads, parses and checks one .nav. Messages go to stderr with the file's name.
bool nav_load(const std::string& path, std::shared_ptr<NavFile>& out);

// What only the loaded types can say (dilc review 2026-10-19 RN-3/RN-4): each
// enum or struct parameter names one the imports declare, an enum default is
// one of its values, a struct default is `{}`, and a struct is not a path
// segment. `file` is the lowered global as loaded, imports and all.
bool nav_check_types(const NavFile& f, const File& file, Diags& d);

// The C++ type a route parameter is passed as, and the DIL spelling of its type.
std::string nav_cxx_param(const Type& t);
std::string nav_dil_type(const Type& t);
// ...and the C++ type it is held in (`std::string`, `std::vector<int>`).
std::string nav_cxx_value(const Type& t);

// Rewrites every `Navigator { routes: X ... }` the file's own components write
// into what the generated code needs. Before sema; errors go to `d`.
// `notes`, when given, collects one line per route saying what serves it
// (held by which page, created on demand, a popup) -- `dilc --nav-notes`.
bool nav_lower(File& file, const NavCatalog& cat, Diags& d,
               std::vector<std::string>* notes = nullptr);

} // namespace dilc
