// dilc - .nav: parsing, checking, and lowering to a global. See dil_nav.h.
#include "dil_nav.h"

#include <fstream>
#include <iostream>
#include <set>
#include <sstream>

#include "dil_cxx_literal.h"
#include "dil_cxx_names.h"
#include "dil_loader.h"
#include "dil_parser.h"

namespace dilc {

namespace {

//-----------------------------------------------------------------------------
// Parsing
//-----------------------------------------------------------------------------

class NavParser
{
public:
    NavParser(const std::vector<Token>& t, Diags& d) : t_(t), d_(d) {}

    NavFile parse()
    {
        NavFile f;
        f.loc = peek().loc;
        if (is_ident("routes"))
        {
            next();
            if (peek().kind != Tok::Ident)
                d_.error(peek().loc, "expected the table's name after 'routes', as in `routes Nav`");
            else
            {
                f.loc  = peek().loc;
                f.name = next().text;
            }
            accept(";");
        }
        else
        {
            d_.error(peek().loc, "a .nav starts with `routes <Name>`: the name every .dil calls the "
                                 "routes by, as in `routes Nav` and then `Nav.book(42)`");
        }

        while (peek().kind != Tok::End)
        {
            if (accept(";"))
                continue;
            if (is_ident("routes"))
            {
                d_.error(peek().loc, "one `routes` line per .nav; a second table is a second file");
                skip_line();
                continue;
            }
            // `import "types.dil"`: where the enums and structs a route's
            // parameters name are declared.
            if (is_ident("import"))
            {
                next();
                if (peek().kind != Tok::String)
                {
                    d_.error(peek().loc, "expected the file as a string: import \"types.dil\"");
                    skip_line();
                    continue;
                }
                // Decoded: the lexer hands escapes raw, and the overlay
                // re-escapes on the way out (dilc review 2026-10-18).
                const Loc         at   = peek().loc;
                const std::string path = unescape(next().text);
                if (valid_utf8(path))
                    f.imports.push_back(path);
                else
                    d_.error(at, "the import path is not valid UTF-8; save the file as UTF-8 "
                                 "or name the file in plain ASCII");
                accept(";");
                continue;
            }
            if (!is_ident("route"))
            {
                d_.error(peek().loc, "expected `route name(params) -> Page`, found '" + peek().text + "'");
                skip_line();
                continue;
            }
            route(f);
        }
        return f;
    }

private:
    const Token& peek(size_t k = 0) const
    {
        const size_t i = at_ + k < t_.size() ? at_ + k : t_.size() - 1;
        return t_[i];
    }
    const Token& next()
    {
        const Token& tk = peek();
        if (at_ < t_.size() - 1)
            ++at_;
        return tk;
    }
    bool is_ident(const char* s) const { return peek().kind == Tok::Ident && peek().text == s; }
    bool is_punct(const char* s) const { return peek().kind == Tok::Punct && peek().text == s; }
    bool accept(const char* s)
    {
        if (!is_punct(s))
            return false;
        next();
        return true;
    }
    bool expect(const char* s, const char* what)
    {
        if (accept(s))
            return true;
        d_.error(peek().loc, std::string("expected '") + s + "' " + what);
        return false;
    }
    // To the start of the next line, after an error.
    void skip_line()
    {
        const int line = peek().loc.line;
        while (peek().kind != Tok::End && peek().loc.line == line)
            next();
    }

    bool type(Type& out)
    {
        if (peek().kind != Tok::Ident)
        {
            d_.error(peek().loc, "expected a parameter's type");
            return false;
        }
        const Loc         at = peek().loc;
        const std::string n  = next().text;
        if (n == "int")    { out = Type::Int;    return true; }
        if (n == "real")   { out = Type::Real;   return true; }
        if (n == "bool")   { out = Type::Bool;   return true; }
        if (n == "string") { out = Type::String; return true; }
        if (n == "color")  { out = Type::Color;  return true; }
        if (n == "list" && accept("<"))
        {
            const std::string e = peek().kind == Tok::Ident ? next().text : std::string();
            expect(">", "after the list's element type");
            if (e == "int")    { out = Type::list_of(Type::Int);    return true; }
            if (e == "string") { out = Type::list_of(Type::String); return true; }
            d_.error(at, "a route's list is list<int> or list<string>");
            return false;
        }
        if (n == "map" || n == "model" || n == "table" || n == "tree" || n == "element" || n == "var")
        {
            d_.error(at, "a route's parameter is bool, int, real, string, color, list<int>, list<string>, "
                         "an enum or a struct -- what a link and a persisted back stack can write "
                         "down; '" + n + "' is not one");
            return false;
        }
        // An enum or a struct a .dil declares: the lowered
        // global imports it, and its own front end says what it is.
        out      = Type(TypeKind::Named);
        out.name = n;
        return true;
    }

    // What a default of this type is written as, for def()'s errors below.
    static std::string def_form(const Type& t)
    {
        switch (t.kind)
        {
        case TypeKind::Int:    return "a whole number";
        case TypeKind::Real:   return "a number";
        case TypeKind::Bool:   return "true or false";
        case TypeKind::String: return "a string in quotes";
        case TypeKind::Color:  return "a color in quotes, as in \"#336699\"";
        case TypeKind::List:   return "nothing a .nav writes; a list is passed in every call";
        default:               return "one of its values, as in " + t.name + ".Calm, or {} for a struct";
        }
    }

    // `= 1`, `= "x"`, `= true`, `= Mood.Calm`, `= {}`: what a call or a link
    // that leaves the parameter out passes. The literal is checked against the
    // parameter's type: unchecked, a mismatch reached the generated C++ --
    // `std::string a0_ = 5;` -- or truncated silently (dilc review pass 2,
    // 2026-10-18).
    bool def(NavParam& p)
    {
        const Loc at = peek().loc;
        bool      neg = false;
        if (is_punct("-"))
        {
            next();
            neg = true;
        }
        const Token& tk = peek();
        if (tk.kind == Tok::Number)
        {
            next();
            const std::string v = (neg ? "-" : "") + tk.text;
            if (p.type.kind != TypeKind::Int && p.type.kind != TypeKind::Real)
            {
                d_.error(at, "'" + p.name + "' is declared " + nav_dil_type(p.type) +
                             "; its default is " + def_form(p.type));
                return false;
            }
            if (p.type.kind == TypeKind::Int)
            {
                if (!tk.is_int)
                {
                    d_.error(at, "'" + p.name + "' is declared int, and " + v +
                                 " is not a whole number");
                    return false;
                }
                const double n = neg ? -tk.num : tk.num;
                if (n < -2147483648.0 || n > 2147483647.0)
                {
                    d_.error(at, "'" + p.name + "' is declared int, and " + v +
                                 " does not fit one (-2147483648 to 2147483647)");
                    return false;
                }
            }
            p.def_dil = v;
            if (p.type.kind == TypeKind::Real)
            {
                // A hex whole number cannot take a suffix as text ("0x10.0f"
                // is not C++): its value is written out instead.
                const size_t d0 = neg ? 1u : 0u;
                if (v.size() > d0 + 1 && v[d0] == '0' && (v[d0 + 1] == 'x' || v[d0 + 1] == 'X'))
                    p.def_cxx = std::to_string(neg ? -tk.num : tk.num) + "f";
                else
                    p.def_cxx = v.find_first_of(".eE") == std::string::npos ? v + ".0f" : v + "f";
            }
            else
                p.def_cxx = v;
            return true;
        }
        if (neg)
        {
            d_.error(at, "a default is a literal: a number, a string, true or false, an enum's value "
                         "or {} for a struct");
            return false;
        }
        if (tk.kind == Tok::String)
        {
            next();
            // The lexer hands the body RAW: decode it first, or `"say \"hi\""`
            // keeps its backslashes through the double re-encode below
            // (dilc review 2026-10-18).
            const std::string text = unescape(tk.text);
            if (p.type.kind != TypeKind::String && p.type.kind != TypeKind::Color)
            {
                d_.error(at, "'" + p.name + "' is declared " + nav_dil_type(p.type) +
                             "; its default is " + def_form(p.type));
                return false;
            }
            if (p.type.kind == TypeKind::Color)
            {
                std::string hex = text;
                if (!hex.empty() && hex[0] == '#')
                    hex.erase(0, 1);
                bool is_color = hex.size() == 6 || hex.size() == 8;
                for (char c : hex)
                    is_color = is_color && ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                                            (c >= 'A' && c <= 'F'));
                if (!is_color)
                {
                    d_.error(at, "'" + p.name + "' is declared color, and \"" + text +
                                 "\" is not one; a color is \"#rrggbb\" or \"#rrggbbaa\"");
                    return false;
                }
            }
            std::string       lit  = "\"";
            for (char c : text)
            {
                if (c == '"' || c == '\\' || c == '{' || c == '}')
                {
                    lit += '\\';
                    lit += c;
                }
                else if (c == '\n')
                    lit += "\\n";
                else if (c == '\t')
                    lit += "\\t";
                else if (c == '\r')
                    lit += "\\r";
                else
                    lit += c;
            }
            p.def_dil = lit + "\"";
            const std::string cx = cxx_string_literal(text);
            if (p.type.kind == TypeKind::Color)
                p.def_cxx = "[]() { dil::Color c_{}; dil::nav_parse(std::string(" + cx +
                            ").substr(std::string(" + cx + ")[0] == '#' ? 1 : 0), c_); return c_; }()";
            else
                p.def_cxx = "std::string(" + cx + ")";
            return true;
        }
        if (tk.kind == Tok::Ident && (tk.text == "true" || tk.text == "false"))
        {
            next();
            if (p.type.kind != TypeKind::Bool)
            {
                d_.error(at, "'" + p.name + "' is declared " + nav_dil_type(p.type) +
                             "; its default is " + def_form(p.type));
                return false;
            }
            p.def_dil = p.def_cxx = tk.text;
            return true;
        }
        if (tk.kind == Tok::Ident && peek(1).kind == Tok::Punct && peek(1).text == "." &&
            peek(2).kind == Tok::Ident)
        {
            if (p.type.kind != TypeKind::Named)
            {
                d_.error(at, "'" + p.name + "' is declared " + nav_dil_type(p.type) +
                             "; its default is " + def_form(p.type));
                return false;
            }
            const std::string en = next().text;
            next();
            const std::string v = next().text;
            if (en != p.type.name)
            {
                d_.error(at, "the default names " + en + ", and '" + p.name + "' is a " +
                             p.type.name + "; an enum's default is one of its own values");
                return false;
            }
            p.def_dil    = en + "." + v;
            p.def_cxx    = en + "::" + v;
            p.def_member = v;   // checked against the enum by nav_check_types()
            return true;
        }
        if (is_punct("{") && peek(1).kind == Tok::Punct && peek(1).text == "}")
        {
            if (p.type.kind != TypeKind::Named)
            {
                d_.error(at, "'" + p.name + "' is declared " + nav_dil_type(p.type) +
                             "; its default is " + def_form(p.type));
                return false;
            }
            next();
            next();
            p.def_dil    = p.type.name + " {}";
            p.def_cxx    = p.type.name + "{}";
            p.def_braces = true;   // a struct's; an enum's is refused by nav_check_types()
            return true;
        }
        d_.error(at, "a default is a literal: a number, a string, true or false, an enum's value "
                     "(Mood.Calm) or {} for a struct");
        return false;
    }

    void route(NavFile& f)
    {
        NavRoute r;
        r.loc = peek().loc;
        next();   // 'route'
        if (peek().kind != Tok::Ident)
        {
            d_.error(peek().loc, "expected the route's name after 'route'");
            skip_line();
            return;
        }
        r.loc  = peek().loc;
        r.name = next().text;
        if (!expect("(", "after the route's name: `route settings()`"))
        {
            skip_line();
            return;
        }
        while (!is_punct(")") && peek().kind != Tok::End)
        {
            NavParam p;
            p.loc = peek().loc;
            if (peek().kind != Tok::Ident)
            {
                d_.error(peek().loc, "expected a parameter, as in `id: int`");
                skip_line();
                return;
            }
            p.name = next().text;
            if (!expect(":", "between a parameter and its type: `id: int`"))
            {
                skip_line();
                return;
            }
            if (!type(p.type))
            {
                skip_line();
                return;
            }
            if (accept("="))
            {
                if (!def(p))
                {
                    skip_line();
                    return;
                }
                p.has_def = true;
            }
            else if (!r.params.empty() && r.params.back().has_def)
                d_.error(p.loc, "'" + p.name + "' comes after a parameter with a default, so it needs one "
                                "too");
            r.params.push_back(p);
            if (!accept(","))
                break;
        }
        if (!expect(")", "after the parameters"))
        {
            skip_line();
            return;
        }
        if (!expect("->", "and the page it shows: `-> SettingsScreen`"))
        {
            skip_line();
            return;
        }
        if (peek().kind != Tok::Ident)
        {
            d_.error(peek().loc, "expected the component the route shows after '->'");
            skip_line();
            return;
        }
        r.target_loc = peek().loc;
        r.target     = next().text;
        // `popup [over <route>]`, `reload` / `keep` and
        // `path "..."`, in any order, each once (dilc review 2026-10-19
        // RN-15: they were read in one order only, and `path ... reload` fell
        // to the top level as "expected `route ...`").
        bool saw_popup = false, saw_path = false;
        for (;;)
        {
            if (is_ident("popup"))
            {
                if (saw_popup)
                    d_.error(peek().loc, "`popup` is said once per route");
                saw_popup = true;
                next();
                r.popup = true;
                if (is_ident("over"))
                {
                    next();
                    if (peek().kind != Tok::Ident)
                    {
                        d_.error(peek().loc, "expected the route a link opens under the popup: `over book`");
                        skip_line();
                        return;
                    }
                    r.over_loc = peek().loc;
                    r.over     = next().text;
                }
                continue;
            }
            // `reload` / `keep`: the Navigator's `reload:`, for this route.
            if (is_ident("reload") || is_ident("keep"))
            {
                if (r.reload >= 0)
                    d_.error(peek().loc, "one of `reload` or `keep` per route");
                r.reload_loc = peek().loc;
                r.reload     = next().text == "reload" ? 1 : 0;
                continue;
            }
            if (is_ident("path"))
            {
                if (saw_path)
                    d_.error(peek().loc, "a route has one path");
                saw_path = true;
                next();
                if (peek().kind != Tok::String)
                {
                    d_.error(peek().loc, "expected the path as a string: path \"book/{id}\"");
                    skip_line();
                    return;
                }
                r.path_loc = peek().loc;
                r.path     = next().text;
                r.has_path = true;
                continue;
            }
            break;
        }
        if (r.popup && r.reload >= 0)
            d_.error(r.reload_loc, "a popup route is opened over the top page each time; `reload` "
                                   "and `keep` are for pages on a stack");
        accept(";");
        f.routes.push_back(std::move(r));
    }

    const std::vector<Token>& t_;
    Diags&                    d_;
    size_t                    at_ = 0;
};

bool path_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
           c == '.' || c == '_' || c == '~';
}

// The one shared list (dil_cxx_names.h): C++'s keywords, and the macros and
// types a name written into C++ as it is would meet (NULL, size_t, linux).
bool cxx_keyword(const std::string& n)
{
    return dil::cxx::why_reserved(n) != nullptr;
}

// What a path segment looks like to the matcher: literals as they are, a hole
// by what it parses. Two routes with one shape could never both be reached.
// Type-aware (dilc review 2026-10-19, user decision): an int hole matches
// only a segment that parses as an int, so `item/{id}` (int) before
// `item/{slug}` (string) leaves the second reachable. Every other hole --
// string, real, bool, color, an enum -- is written as itself, so two routes
// with the same typed holes still collide.
std::string shape(const NavRoute& r)
{
    std::string s;
    for (const NavSeg& g : r.segs)
    {
        if (!g.hole)
            s += g.text;
        else if (g.param >= 0)
            s += "{" + nav_dil_type(r.params[(size_t)g.param].type) + "}";
        else
            s += "{}";
        s += "/";
    }
    return s;
}

} // namespace

NavFile nav_parse(const std::vector<Token>& toks, Diags& d)
{
    return NavParser(toks, d).parse();
}

//-----------------------------------------------------------------------------
// Checking
//-----------------------------------------------------------------------------

bool nav_check(NavFile& f, Diags& d)
{
    if (f.name.empty())
        return false;
    if (cxx_keyword(f.name) || f.name.compare(0, 4, "dil_") == 0 || f.name.compare(0, 6, "dilnav") == 0)
        d.error(f.loc, "'" + f.name + "' cannot be a table's name");

    std::set<std::string> names;
    std::set<std::string> shapes;
    int value = 1;
    for (NavRoute& r : f.routes)
    {
        r.value = value++;
        // `replay` too: the table generates dilnav_replay itself, and a route
        // of that name collided with it in the one global namespace
        // (dilc review 2026-10-18).
        static const char* const kTaken[] = { "current", "depth", "canGoBack", "back", "open",
                                              "Route", "none", "in", "replay" };
        bool taken = false;
        for (const char* t : kTaken)
            taken = taken || r.name == t;
        if (taken)
            d.error(r.loc, "'" + r.name + "' is what the table itself has (" + f.name + ".current, "
                           ".depth, .canGoBack, .back(), .open(url), .in(window), ." + "Route, "
                           "Route.none); call the route something else");
        else if (cxx_keyword(r.name) || r.name.compare(0, 4, "dil_") == 0 ||
                 r.name.compare(0, 6, "dilnav") == 0)
            d.error(r.loc, "'" + r.name + "' cannot be a route's name");
        else if (r.name.size() > 3 && r.name.compare(r.name.size() - 3, 3, "Url") == 0)
            d.error(r.loc, "'" + r.name + "' ends in Url, which is what the link builder of a route "
                           "with a path is called (" + f.name + ".bookUrl(42)); call it something else");
        else if (r.name.size() > 5 && r.name.compare(r.name.size() - 5, 5, "_push") == 0)
            d.error(r.loc, "'" + r.name + "' ends in _push, which is how " + f.name +
                           ".route.push() is compiled; call it something else");
        else if (r.name.size() > 3 && r.name.compare(r.name.size() - 3, 3, "_in") == 0)
            d.error(r.loc, "'" + r.name + "' ends in _in, which is how " + f.name +
                           ".in(window).route() is compiled; call it something else");
        if (!names.insert(r.name).second)
            d.error(r.loc, "two routes are called '" + r.name + "'");

        std::set<std::string> pnames;
        for (const NavParam& p : r.params)
        {
            if (!pnames.insert(p.name).second)
                d.error(p.loc, "route '" + r.name + "' has two parameters called '" + p.name + "'");
            if (cxx_keyword(p.name) || p.name == "mode" || p.name == "url" || p.name == "line" ||
                p.name == "c" || p.name == "self" || p.name == "target" || p.name == "win" ||
                p.name.compare(0, 4, "dil_") == 0 || (!p.name.empty() && p.name.back() == '_'))
                d.error(p.loc, "'" + p.name + "' cannot be a parameter's name");
        }

        if (!r.has_path)
        {
            for (const NavParam& p : r.params)
                (void)p;   // a route with no path takes defaults for its calls alone
            continue;
        }

        // The path: segments split on '/', each a literal or a whole {hole};
        // then, after a '?', `key={param}` items joined by '&'.
        std::string body = r.path;
        std::string query;
        const size_t qmark = body.find('?');
        if (qmark != std::string::npos)
        {
            query = body.substr(qmark + 1);
            body  = body.substr(0, qmark);
        }
        while (!body.empty() && body.front() == '/')
            body.erase(body.begin());
        while (!body.empty() && body.back() == '/')
            body.pop_back();
        if (body.empty())
        {
            d.error(r.path_loc, "route '" + r.name + "' has an empty path");
            continue;
        }
        std::vector<char> used(r.params.size(), 0);
        size_t at = 0;
        bool   bad = false;
        while (at <= body.size())
        {
            size_t next = body.find('/', at);
            if (next == std::string::npos)
                next = body.size();
            const std::string seg = body.substr(at, next - at);
            NavSeg g;
            if (seg.empty())
            {
                d.error(r.path_loc, "route '" + r.name + "': a path has no empty segment ('//')");
                bad = true;
            }
            else if (seg.front() == '{')
            {
                if (seg.size() < 3 || seg.back() != '}')
                {
                    d.error(r.path_loc, "route '" + r.name + "': a hole is a whole segment, `{name}`");
                    bad = true;
                }
                else
                {
                    g.hole = true;
                    g.text = seg.substr(1, seg.size() - 2);
                    for (size_t i = 0; i < r.params.size(); ++i)
                        if (r.params[i].name == g.text)
                            g.param = (int)i;
                    if (g.param < 0)
                    {
                        d.error(r.path_loc, "route '" + r.name + "': the path's {" + g.text +
                                            "} names no parameter of the route");
                        bad = true;
                    }
                    else if (used[(size_t)g.param]++)
                    {
                        d.error(r.path_loc, "route '" + r.name + "': {" + g.text +
                                            "} is in the path twice");
                        bad = true;
                    }
                    else if (r.params[(size_t)g.param].type.kind == TypeKind::List)
                    {
                        d.error(r.path_loc, "route '" + r.name + "': {" + g.text +
                                            "} is a list, and a list has no place in a path's "
                                            "segments; put it in the query part: ?" + g.text + "={" +
                                            g.text + "}");
                        bad = true;
                    }
                    else if (r.params[(size_t)g.param].has_def)
                    {
                        d.error(r.path_loc, "route '" + r.name + "': {" + g.text + "} has a default, "
                                            "so a link may leave it out; it goes in the query part: ?" +
                                            g.text + "={" + g.text + "}");
                        bad = true;
                    }
                }
            }
            else
            {
                for (char c : seg)
                    if (!path_char(c))
                    {
                        d.error(r.path_loc, "route '" + r.name + "': the path's '" + seg +
                                            "' has a character a path segment cannot carry as it is; "
                                            "literals are letters, digits and - . _ ~");
                        bad = true;
                        break;
                    }
                g.text = seg;
            }
            r.segs.push_back(g);
            at = next + 1;
            if (next == body.size())
                break;
        }

        // The query part.
        std::set<std::string> keys;
        size_t qa = 0;
        while (!query.empty() && qa <= query.size() && !bad)
        {
            size_t amp = query.find('&', qa);
            if (amp == std::string::npos)
                amp = query.size();
            const std::string item = query.substr(qa, amp - qa);
            const size_t      eq   = item.find('=');
            const std::string key  = eq == std::string::npos ? std::string() : item.substr(0, eq);
            const std::string val  = eq == std::string::npos ? std::string() : item.substr(eq + 1);
            if (key.empty() || val.size() < 3 || val.front() != '{' || val.back() != '}')
            {
                d.error(r.path_loc, "route '" + r.name + "': a query item is `key={param}`, not '" + item + "'");
                bad = true;
                break;
            }
            for (char c : key)
                if (!path_char(c) || c == '.')
                {
                    d.error(r.path_loc, "route '" + r.name + "': the query key '" + key + "' is letters, "
                                        "digits and - _ ~ (a struct's fields are dotted onto it)");
                    bad = true;
                    break;
                }
            if (!keys.insert(key).second)
            {
                d.error(r.path_loc, "route '" + r.name + "': the query key '" + key + "' is there twice");
                bad = true;
            }
            NavQuery q;
            q.key = key;
            const std::string pn = val.substr(1, val.size() - 2);
            for (size_t i = 0; i < r.params.size(); ++i)
                if (r.params[i].name == pn)
                    q.param = (int)i;
            if (q.param < 0)
            {
                d.error(r.path_loc, "route '" + r.name + "': the query's {" + pn + "} names no parameter");
                bad = true;
            }
            else if (used[(size_t)q.param]++)
            {
                d.error(r.path_loc, "route '" + r.name + "': {" + pn + "} is in the path twice");
                bad = true;
            }
            r.query.push_back(q);
            qa = amp + 1;
            if (amp == query.size())
                break;
        }

        for (size_t i = 0; i < r.params.size() && !bad; ++i)
            if (!used[i])
            {
                d.error(r.path_loc, "route '" + r.name + "': parameter '" + r.params[i].name +
                                    "' is not in the path; a link opens the route whole, so every "
                                    "parameter is a {hole} in it, or a `key={" + r.params[i].name +
                                    "}` in its query part");
                bad = true;
            }
        // A route with a required query key is fallible -- a link without the
        // key falls through -- so only a route that matches on its segments
        // alone claims the shape (dilc review pass 2, 2026-10-18).
        bool r_sure = !bad;
        for (const NavQuery& q : r.query)
            r_sure = r_sure && q.param >= 0 && r.params[(size_t)q.param].has_def;
        if (!bad && shapes.count(shape(r)))
            d.error(r.path_loc, "route '" + r.name + "' has the same path shape as an earlier route, "
                                "which would always be matched first");
        else if (r_sure)
            shapes.insert(shape(r));
    }

    // A route whose every segment swallows what a later route's would match
    // makes that one unreachable -- first match wins, and a string hole parses
    // anything (dilc review 2026-10-18). Only the provable case is refused:
    // string holes and equal literals in every position.
    for (size_t a = 0; a < f.routes.size(); ++a)
    {
        const NavRoute& ra = f.routes[a];
        if (!ra.has_path || ra.segs.empty())
            continue;
        // A required query key makes the route fallible: a link without the
        // key fails its match and falls through, so a later route with the
        // same segments IS reachable (dilc review pass 2, 2026-10-18).
        bool sure = true;
        for (const NavQuery& q : ra.query)
            sure = sure && q.param >= 0 && ra.params[(size_t)q.param].has_def;
        if (!sure)
            continue;
        for (size_t b = a + 1; b < f.routes.size(); ++b)
        {
            const NavRoute& rb = f.routes[b];
            if (!rb.has_path || rb.segs.size() != ra.segs.size())
                continue;
            bool all = true;
            for (size_t k = 0; all && k < ra.segs.size(); ++k)
            {
                const auto& sa = ra.segs[k];
                const auto& sb = rb.segs[k];
                if (sa.hole)
                    // A string hole takes any segment; a real hole every one
                    // an int hole would (the same-shape check above settles
                    // two holes of one type).
                    all = sa.param >= 0 &&
                          (ra.params[(size_t)sa.param].type.kind == TypeKind::String ||
                           (ra.params[(size_t)sa.param].type.kind == TypeKind::Real && sb.hole &&
                            sb.param >= 0 &&
                            rb.params[(size_t)sb.param].type.kind == TypeKind::Int));
                else
                    all = !sb.hole && sa.text == sb.text;
            }
            if (all)
                d.error(rb.path_loc, "route '" + rb.name + "' can never be reached: '" + ra.name +
                                     "' is matched first, and its path takes everything this one's "
                                     "would");
        }
    }

    // A popup's `over`: a route of this table, with no popup of its own, whose
    // parameters this one has by name.
    for (NavRoute& r : f.routes)
    {
        if (r.over.empty())
            continue;
        const NavRoute* o = f.find(r.over);
        if (!o)
        {
            d.error(r.over_loc, "route '" + r.name + "' opens over '" + r.over + "', which is no route of " +
                                    f.name);
            continue;
        }
        if (o->popup)
            d.error(r.over_loc, "route '" + r.name + "' opens over '" + r.over + "', which is a popup "
                                    "too; `over` names the page underneath");
        for (const NavParam& op : o->params)
        {
            // By name AND type, exactly as splice_open() passes them on: a
            // same-name parameter of another type used to pass the check
            // through the base's default, and the generated call then handed
            // the wrong type to the signal -- C++ that did not compile
            // (dilc review 2026-10-18).
            const NavParam* same = nullptr;
            for (const NavParam& p : r.params)
                if (p.name == op.name)
                    same = &p;
            if (same && !(same->type == op.type))
                d.error(r.over_loc, "route '" + r.name + "' opens over '" + r.over + "', and both take '" +
                                        op.name + "' but of different types; a link passes it on by "
                                        "name, so the types have to agree");
            else if (!same && !op.has_def)
                d.error(r.over_loc, "route '" + r.name + "' opens over '" + r.over + "', which takes '" +
                                        op.name + "'; give '" + r.name + "' a parameter of that name and "
                                        "type, which a link passes on");
        }
    }
    return !d.failed();
}

//-----------------------------------------------------------------------------
// Lowering
//-----------------------------------------------------------------------------

std::string nav_cxx_param(const Type& t)
{
    switch (t.kind)
    {
    case TypeKind::Int:    return "int";
    case TypeKind::Real:   return "double";
    case TypeKind::Bool:   return "bool";
    case TypeKind::Color:  return "dil::Color";
    case TypeKind::String: return "const std::string&";
    case TypeKind::List:
        return t.elem && t.elem->kind == TypeKind::Int ? "const std::vector<int>&"
                                                       : "const std::vector<std::string>&";
    case TypeKind::Named:
    case TypeKind::Enum:
    case TypeKind::Struct:
        return "const " + t.name + "&";
    default:
        return "int";
    }
}

std::string nav_dil_type(const Type& t)
{
    switch (t.kind)
    {
    case TypeKind::Int:    return "int";
    case TypeKind::Real:   return "real";
    case TypeKind::Bool:   return "bool";
    case TypeKind::Color:  return "color";
    case TypeKind::String: return "string";
    case TypeKind::List:
        return t.elem && t.elem->kind == TypeKind::Int ? "list<int>" : "list<string>";
    case TypeKind::Named:
    case TypeKind::Enum:
    case TypeKind::Struct:
        return t.name;
    default:
        return "int";
    }
}

namespace {

// A value C++ holds while a segment or a field is read into it.
std::string cxx_local(const Type& t)
{
    switch (t.kind)
    {
    case TypeKind::Int:    return "int";
    case TypeKind::Real:   return "double";
    case TypeKind::Bool:   return "bool";
    case TypeKind::Color:  return "dil::Color";
    case TypeKind::String: return "std::string";
    case TypeKind::List:
        return t.elem && t.elem->kind == TypeKind::Int ? "std::vector<int>" : "std::vector<std::string>";
    case TypeKind::Named:
    case TypeKind::Enum:
    case TypeKind::Struct:
        return t.name;
    default:
        return "int";
    }
}

std::string cxx_string(const std::string& s)
{
    std::string o = "\"";
    for (char c : s)
    {
        if (c == '"' || c == '\\')
            o += '\\';
        o += c;
    }
    return o + "\"";
}

std::string params_decl(const NavRoute& r)
{
    std::string s;
    for (size_t i = 0; i < r.params.size(); ++i)
    {
        s += (i ? ", " : "") + r.params[i].name + ": " + nav_dil_type(r.params[i].type);
        if (r.params[i].has_def)
            s += " = " + r.params[i].def_dil;
    }
    return s;
}

std::string params_args(const NavRoute& r)
{
    std::string s;
    for (size_t i = 0; i < r.params.size(); ++i)
        s += r.params[i].name + ", ";
    return s;
}

// The locals a matched link or a persisted line is read into, a defaulted
// one starting at its default.
void locals(std::ostringstream& o, const NavRoute& r, const char* pad)
{
    for (size_t i = 0; i < r.params.size(); ++i)
    {
        o << pad << cxx_local(r.params[i].type) << " a" << i << "_";
        if (r.params[i].has_def)
            o << " = " << r.params[i].def_cxx;
        else
            o << "{}";
        o << ";\n";
    }
}

} // namespace

std::string nav_cxx_value(const Type& t)
{
    return cxx_local(t);
}

std::string nav_global_text(const NavFile& f, const std::vector<std::string>& links,
                            std::vector<std::pair<int, int>>* map)
{
    const std::string& G = f.name;
    const std::string  E = f.enum_name();
    std::ostringstream o;
    // Which overlay line derives from which route, so a diagnostic over the
    // generated text can point at the route's own line in the .nav instead of
    // a line that exists nowhere the user can look (dilc review 2026-10-18).
    auto mark = [&](const NavRoute& r) {
        if (!map)
            return;
        int               line = 1;
        const std::string s    = o.str();
        for (const char c : s)
            line += c == '\n';
        map->push_back({ line, r.loc.line });
    };
    // ...and where the text stops belonging to a route: the table's own
    // back(), the preambles of open() and the replay (dilc review 2026-10-19:
    // "last mark <= line" pinned those on the route before them).
    auto unmark = [&]() {
        if (!map)
            return;
        int               line = 1;
        const std::string s    = o.str();
        for (const char c : s)
            line += c == '\n';
        map->push_back({ line, 0 });
    };
    o << "// Generated by dilc from " << f.source << ". Do not edit.\n";
    unmark();
    for (size_t i = 0; i < f.imports.size(); ++i)
    {
        if (i < f.import_calls.size() && f.import_calls[i])
            o << "// " << f.imports[i] << " calls " << f.name << " itself (a routed screen), so it\n"
                 "// is not imported here -- that would be a cycle -- and its enums and structs\n"
                 "// are copied in instead: this unit declares them for both.\n"
              << (i < f.import_types.size() ? f.import_types[i] : std::string()) << "\n";
        else
            o << "import " << cxx_string(f.imports[i]) << "\n";
    }
    o << "native {\n#include \"dil/runtime/dil_navigator.h\"\n}\n\n";

    // The enum and the global are the `routes` line's.
    if (map)
    {
        int               line = 1;
        const std::string s    = o.str();
        for (const char c : s)
            line += c == '\n';
        map->push_back({ line, f.loc.line });
    }
    o << "enum " << E << " { none";
    for (const NavRoute& r : f.routes)
        o << ", " << r.name;
    o << " }\n\n";

    o << "global " << G << " {\n"
         "    // The newest routed page on a shown stack, `none` while only the stacks'\n"
         "    // own first pages show; how many routed pages are up, across every stack.\n"
         "    readonly property " << E << " current: " << E << ".none\n"
         "    readonly property int depth: 0\n"
         "    readonly property bool canGoBack: depth > 0\n\n";

    // A signal per route: what the Navigator's component listens to. mode is
    // 0 open, 1 a fresh instance (`.push()`), 2 replayed (no transition);
    // target is 0 for the active window's Navigator, else the token of the
    // window `Nav.in(window)` named.
    for (const NavRoute& r : f.routes)
    {
        mark(r);
        o << "    signal dilnav_" << r.name << "(";
        for (size_t i = 0; i < r.params.size(); ++i)
            o << "a" << i << ": " << nav_dil_type(r.params[i].type) << ", ";
        o << "mode: int, target: int)\n";
    }
    unmark();
    o << "    signal dilnav_back()\n\n";

    for (const NavRoute& r : f.routes)
    {
        mark(r);
        const std::string args = params_args(r);
        o << "    function " << r.name << "(" << params_decl(r) << ") native { " << G << "::dilnav_"
          << r.name << "(" << args << "0, 0); }\n";
        o << "    function " << r.name << "_push(" << params_decl(r) << ") native { " << G
          << "::dilnav_" << r.name << "(" << args << "1, 0); }\n";
        // Nav.in(window).book(42): the Navigator in that window, whichever is active.
        o << "    function " << r.name << "_in(win: element" << (r.params.empty() ? "" : ", ")
          << params_decl(r) << ") native { " << G << "::dilnav_" << r.name << "(" << args
          << "0, dil::nav_window_token(win)); }\n";
    }

    unmark();
    o << "\n    function back() -> bool native {\n"
         "        const bool can_ = dil::navigator_can_back(" << cxx_string(G) << ");\n"
         "        if (can_)\n"
         "            " << G << "::dilnav_back();\n"
         "        return can_;\n"
         "    }\n";

    // The prefixes the app links by, dil_app(LINKS ...).
    std::string table = "static const char* const kLinks_[] = { ";
    for (size_t i = 0; i < links.size(); ++i)
        table += (i ? ", " : "") + cxx_string(links[i]);
    table += " };";
    const std::string first = links.empty() ? std::string("\"\"") : cxx_string(links[0]);

    // open(url): straight-line, one block per route with a path, in the
    // order they are declared.
    unmark();
    o << "\n    function open(url: string) -> bool native {\n";
    if (links.empty())
        o << "        std::string rest_;\n"
             "        if (!dil::nav_strip_link(url, nullptr, 0, rest_))\n"
             "            return false;\n";
    else
        o << "        " << table << "\n"
             "        std::string rest_;\n"
             "        if (!dil::nav_strip_link(url, kLinks_, " << links.size() << ", rest_))\n"
             "            return false;\n";
    o << "        std::vector<std::string> seg_;\n"
         // An empty hole value travels as a bare '%' (see <route>Url below),
         // so a plain trailing '/' stays what it always was: trimmed, the
         // same route with and without it (dilc review pass 2, 2026-10-18).
         "        dil::nav_split(rest_, '/', seg_);\n"
         // A bare "myapp://" is no segments, not one empty one: it used to
         // open a `path \"{x}\"` route with x = \"\" (dilc review 2026-10-19
         // RN-20).
         "        if (rest_.empty())\n"
         "            seg_.clear();\n"
         "        dil::NavQueryItems q_;\n"
         "        dil::nav_query_of(url, q_);\n"
         "        (void)q_;\n";
    for (const NavRoute& r : f.routes)
    {
        if (!r.has_path || r.segs.empty())
            continue;
        mark(r);
        o << "        // " << r.name << ": \"" << r.path << "\"\n"
             "        if (seg_.size() == " << r.segs.size();
        for (size_t i = 0; i < r.segs.size(); ++i)
            if (!r.segs[i].hole)
                o << " && seg_[" << i << "] == " << cxx_string(r.segs[i].text);
        o << ")\n        {\n";
        locals(o, r, "            ");
        o << "            bool ok_ = true;\n";
        for (size_t i = 0; i < r.segs.size(); ++i)
            if (r.segs[i].hole)
                o << "            ok_ = ok_ && dil::nav_parse_segment(seg_[" << i << "], a" << r.segs[i].param
                  << "_);\n";
        for (const NavQuery& q : r.query)
        {
            const bool opt = r.params[(size_t)q.param].has_def;
            o << "            {\n"
                 "                const int got_ = dil::nav_query_get(q_, " << cxx_string(q.key) << ", a" << q.param
              << "_);\n"
                 "                ok_ = ok_ && got_ >= " << (opt ? 0 : 1) << ";\n"
                 "            }\n";
        }
        o << "            if (ok_)\n            {\n";
        // A popup over a page: the page first, its parameters taken by name.
        if (const NavRoute* over = r.over.empty() ? nullptr : f.find(r.over))
        {
            o << "                " << G << "::dilnav_" << over->name << "(";
            for (const NavParam& op : over->params)
            {
                // Name AND type, as nav_check demands (dilc review 2026-10-18).
                int at = -1;
                for (size_t i = 0; i < r.params.size(); ++i)
                    if (r.params[i].name == op.name && r.params[i].type == op.type)
                        at = (int)i;
                o << (at >= 0 ? "a" + std::to_string(at) + "_" : op.def_cxx) << ", ";
            }
            o << "0, 0);\n";
        }
        o << "                " << G << "::dilnav_" << r.name << "(";
        for (size_t i = 0; i < r.params.size(); ++i)
            o << "a" << i << "_, ";
        o << "0, 0);\n"
             "                return true;\n"
             "            }\n"
             "        }\n";
    }
    unmark();
    o << "        return false;\n"
         "    }\n";

    // <route>Url(...): the first LINKS form of a route's path.
    for (const NavRoute& r : f.routes)
    {
        if (!r.has_path || r.segs.empty())
            continue;
        mark(r);
        // Pure: a binding may build a link (`text: Nav.bookUrl(id)`).
        o << "\n    function " << r.name << "Url(" << params_decl(r) << ") -> string reads() native {\n"
             "        std::string p_;\n";
        for (size_t i = 0; i < r.segs.size(); ++i)
        {
            if (i)
                o << "        p_ += '/';\n";
            if (r.segs[i].hole)
                // An empty value is a bare '%', the way a persisted list
                // writes an empty element: written as nothing, the segment
                // vanished when the link was read back -- "a//b" collapsed
                // and a trailing '/' was trimmed. nav_parse_segment reads
                // '%' back as "", and a real "%" travels as "%25"
                // (dilc review pass 2, 2026-10-18).
                o << "        {\n"
                     "            const std::string s_ = dil::nav_text("
                  << r.params[(size_t)r.segs[i].param].name << ");\n"
                     "            p_ += s_.empty() ? std::string(\"%\") : s_;\n"
                     "        }\n";
            else
                o << "        p_ += " << cxx_string(r.segs[i].text) << ";\n";
        }
        if (!r.query.empty())
        {
            o << "        std::string q_;\n";
            for (const NavQuery& q : r.query)
                o << "        dil::nav_query_put(q_, " << cxx_string(q.key) << ", "
                  << r.params[(size_t)q.param].name << ");\n";
            o << "        if (!q_.empty())\n            p_ += '?' + q_;\n";
        }
        o << "        return dil::nav_link(" << first << ", p_);\n"
             "    }\n";
    }

    // One persisted line back into its route, replayed: what a Navigator with
    // `persist` does with each line it wrote, at start.
    unmark();
    o << "\n    function dilnav_replay(line: string) -> bool native {\n"
         "        std::vector<std::string> f_;\n"
         "        dil::nav_split(line, '\\t', f_);\n";
    for (const NavRoute& r : f.routes)
    {
        mark(r);
        if (r.popup)
            continue;   // a popup is not persisted: a dialog does not come back after a kill
        // `name+` is a fresh copy (`.push()`) of a held page: replayed as one,
        // mode 3, rather than onto the held page (dilc review 2026-10-19 RN-19).
        o << "        if ((f_[0] == " << cxx_string(r.name) << " || f_[0] == " << cxx_string(r.name + "+")
          << ") && f_.size() == " << r.params.size() + 1 << ")\n        {\n";
        locals(o, r, "            ");
        o << "            if (true";
        for (size_t i = 0; i < r.params.size(); ++i)
            o << " && dil::nav_parse(f_[" << i + 1 << "], a" << i << "_)";
        o << ")\n            {\n"
             "                " << G << "::dilnav_" << r.name << "(";
        for (size_t i = 0; i < r.params.size(); ++i)
            o << "a" << i << "_, ";
        o << "f_[0].size() > " << r.name.size() << " ? 3 : 2, 0);\n"
             "                return true;\n"
             "            }\n"
             "            return false;\n"
             "        }\n";
    }
    unmark();
    o << "        return false;\n"
         "    }\n"
         "}\n";
    return o.str();
}

namespace {

// An imported .dil, looked at for the types-only overlay (RN-7): whether it
// calls the table (`Nav.` anywhere), and the source text of its top-level
// enums and structs (`native struct` too), each copied whole.
void scan_import(const std::string& path, const std::string& table, char& calls, std::string& text)
{
    calls = 0;
    text.clear();
    std::string src;
    if (!ld::read_file(path, src))
        return;   // the overlay's own import says it cannot be read
    Diags                    d(path);
    const std::vector<Token> t = lex(src, d);
    for (size_t i = 0; i + 1 < t.size(); ++i)
        if (t[i].kind == Tok::Ident && t[i].text == table && t[i + 1].kind == Tok::Punct &&
            t[i + 1].text == "." && !(i > 0 && t[i - 1].kind == Tok::Punct && t[i - 1].text == "."))
            calls = 1;
    if (!calls)
        return;
    int depth = 0;
    for (size_t i = 0; i < t.size(); ++i)
    {
        const Token& k = t[i];
        if (k.kind == Tok::Punct && k.text == "{")
            ++depth;
        else if (k.kind == Tok::Punct && k.text == "}")
            --depth;
        if (depth != 0 || k.kind != Tok::Ident)
            continue;
        const bool native = k.text == "native" && i + 1 < t.size() && t[i + 1].kind == Tok::Ident &&
                            t[i + 1].text == "struct";
        if (!native && k.text != "enum" && k.text != "struct")
            continue;
        if (!native && (i + 2 >= t.size() || t[i + 1].kind != Tok::Ident ||
                        t[i + 2].kind != Tok::Punct || t[i + 2].text != "{"))
            continue;
        // To the brace that closes the declaration's first one.
        size_t j = i, open = 0;
        int    dd = 0;
        for (; j < t.size(); ++j)
        {
            if (t[j].kind == Tok::Punct && t[j].text == "{")
            {
                if (!dd)
                    open = j;
                ++dd;
            }
            else if (t[j].kind == Tok::Punct && t[j].text == "}" && dd && --dd == 0)
                break;
        }
        if (j >= t.size() || !open)
            break;
        text += src.substr(k.begin, t[j].end - k.begin) + "\n";
        i = j;   // depth is back to 0 after the closing brace
    }
}

} // namespace

bool nav_check_types(const NavFile& f, const File& file, Diags& d)
{
    for (const NavRoute& r : f.routes)
    {
        for (size_t pi = 0; pi < r.params.size(); ++pi)
        {
            const NavParam& p = r.params[pi];
            if (p.type.kind != TypeKind::Named)
                continue;
            const EnumDecl*   en = nullptr;
            const StructDecl* st = nullptr;
            for (const EnumDecl& e : file.enums)
                if (e.name == p.type.name)
                    en = &e;
            for (const StructDecl& s : file.structs)
                if (s.name == p.type.name)
                    st = &s;
            if (!en && !st)
            {
                d.error(p.loc, "'" + p.name + "' is declared " + p.type.name +
                                   ", which is no enum or struct the .nav's imports declare; "
                                   "`import` the .dil that declares it");
                continue;
            }
            if (en)
            {
                if (p.has_def && p.def_braces)
                    d.error(p.loc, "'" + p.name + "' is the enum " + en->name +
                                       ", whose default is one of its values, as in " + en->name +
                                       "." + (en->items.empty() ? std::string("X") : en->items[0].name) +
                                       "; {} is a struct's");
                else if (p.has_def && !p.def_member.empty())
                {
                    bool        found = false;
                    std::string all;
                    for (const EnumItem& it : en->items)
                    {
                        found = found || it.name == p.def_member;
                        all += (all.empty() ? "" : ", ") + it.name;
                    }
                    if (!found)
                        d.error(p.loc, en->name + " has no value '" + p.def_member +
                                           "' (it has " + all + "), so '" + p.name +
                                           "' cannot default to it");
                }
                continue;
            }
            if (p.has_def && !p.def_braces)
                d.error(p.loc, "'" + p.name + "' is the struct " + st->name +
                                   ", and a struct's default is {}");
            for (const NavSeg& g : r.segs)
                if (g.hole && g.param == (int)pi)
                    d.error(r.path_loc, "route '" + r.name + "': {" + p.name + "} is the struct " +
                                            st->name + ", and a route's struct parameter goes in "
                                            "the query part of its path: ?" + p.name + "={" + p.name +
                                            "} (its fields are dotted onto the key)");
        }
    }
    return !d.failed();
}

bool nav_load(const std::string& path, std::shared_ptr<NavFile>& out)
{
    std::string src;
    if (!ld::read_file(path, src))
    {
        std::cerr << "dilc: cannot read " << path << "\n";
        return false;
    }
    Diags                    d(path);
    const std::vector<Token> toks = lex(src, d);
    std::shared_ptr<NavFile> f(new NavFile(nav_parse(toks, d)));
    f->source = std::filesystem::path(path).generic_string();
    f->stem   = std::filesystem::path(path).stem().string();
    if (!d.failed())
        nav_check(*f, d);
    if (!d.failed())
    {
        const std::filesystem::path dir = std::filesystem::path(path).parent_path();
        f->import_calls.assign(f->imports.size(), 0);
        f->import_types.assign(f->imports.size(), std::string());
        for (size_t i = 0; i < f->imports.size(); ++i)
            scan_import((dir / f->imports[i]).generic_string(), f->name, f->import_calls[i],
                        f->import_types[i]);
    }
    if (d.failed())
    {
        for (const Diag& it : d.items())
            std::cerr << path << ":" << it.loc.line << ":" << it.loc.col << ": error: " << it.msg << "\n";
        return false;
    }
    out = f;
    return true;
}

} // namespace dilc
