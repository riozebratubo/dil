// qt2dil - the QML transform catalog; see qt2dil_rules.h.
#include "qt2dil_rules.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <regex>

#include "qt2dil_infer.h"

namespace qt2dil {

namespace {

//--- imports -------------------------------------------------------------------
//
// `import QtQuick`, `import QtQuick.Controls.Material 2.15` and the app's own module are dropped
// (DIL has the elements without imports); `pragma ...` lines go too. What an import brought in --
// a directory of components, a JavaScript library -- is found by name (references).

size_t line_end_after(const std::string& s, size_t e)
{
    size_t k = e;
    while (k < s.size() && (s[k] == ' ' || s[k] == '\t' || s[k] == '\r'))
        ++k;
    bool semi = false;
    if (k < s.size() && s[k] == ';')
    {
        semi = true;
        ++k;
        while (k < s.size() && (s[k] == ' ' || s[k] == '\t' || s[k] == '\r'))
            ++k;
    }
    if (k < s.size() && s[k] == '\n')
        return k + 1;
    return semi ? k : e;
}

void rule_imports(RuleCtx& c)
{
    QFile& sf = c.sf();
    for (const QImport& im : sf.imports)
        c.edit(im.b, line_end_after(sf.text, im.e), "", "imports");
    for (const auto& pr : sf.pragmas)
        c.edit(pr.first, line_end_after(sf.text, pr.second), "", "imports");
}

//--- file-as-type --------------------------------------------------------------
//
// A file is a type: `Foo.qml` whose root is `Item { }` is `Foo : Item { }`; a singleton is
// `global Foo { }`.

void rule_file_as_type(RuleCtx& c)
{
    QFile&         sf = c.sf();
    const QmlUnit& q  = *c.u.unit;
    if (!sf.root)
        return;
    QElement& root = *sf.root;
    if (q.singleton)
        c.edit(root.kind_b, root.kind_e, "global " + q.type, "file-as-type");
    else
        c.edit(root.kind_b, root.kind_b, q.type + " : ", "file-as-type");
}

//--- references ----------------------------------------------------------------
//
// Every name that is another converted file's type (or something another stage declared) is
// imported; one that was renamed (it took a built-in's name) is spelled new everywhere.

void rule_references(RuleCtx& c)
{
    QFile&         sf = c.sf();
    const QmlUnit& q  = *c.u.unit;
    // aliases of `import "x.js" as X`
    std::map<std::string, std::string> alias;   // alias -> original type of the unit it names
    for (const QImport& im : sf.imports)
    {
        if (!im.is_path || im.alias.empty())
            continue;
        const fs::path target = (fs::path(q.src).parent_path() / im.module).lexically_normal();
        if (const QmlUnit* u = c.p.unit_by_src(gen(target)))
            alias[im.alias] = u->orig_type;
    }
    // the ids this file declares: a name that is one of them is the element, not a context property
    std::set<std::string> own_ids;
    if (sf.root)
        for_each_element(*sf.root, [&](QElement& e, QElement*, QMember*) {
            const std::string id = element_id(e);
            if (!id.empty())
                own_ids.insert(id);
        });
    // names the import statements themselves hold are not references
    std::set<size_t> skip;
    for (const QImport& im : sf.imports)
        for (const QTok& t : sf.toks)
            if (t.off >= im.b && t.end <= im.e)
                skip.insert(t.off);

    for (size_t i = 0; i < sf.toks.size(); ++i)
    {
        const QTok& t = sf.toks[i];
        if (t.kind != QK::Ident || skip.count(t.off))
            continue;
        if (i > 0 && sf.toks[i - 1].kind == QK::Punct && (sf.toks[i - 1].text == "." || sf.toks[i - 1].text == "?."))
            continue;   // a member
        // `id: Name`-like positions are not references to the type either, but a property named
        // like a type is rare enough to leave to the gate
        // a context property the bridge spelled another way (its name was also an id somewhere)
        {
            const auto rn = c.renames.find(t.text);
            if (rn != c.renames.end() && !own_ids.count(t.text))
            {
                c.edit(t.off, t.end, rn->second, "global-rename");
                c.u.needs.insert(rn->second);
                continue;
            }
        }
        std::string name = t.text;
        const auto  al   = alias.find(name);
        if (al != alias.end())
            name = al->second;
        const auto it = c.by_type.find(name);
        if (it != c.by_type.end())
        {
            if (it->second != c.u.unit)
                c.u.needs.insert(name);
            const std::string now = it->second->type;
            if (now != t.text)
                c.edit(t.off, t.end, now, "builtin-collision");
            continue;
        }
        if (c.extern_types.count(name))
            c.u.needs.insert(name);
    }
}


//--- typing helpers -------------------------------------------------------------

struct Param
{
    std::string name;
    size_t      name_end = 0;       // offset just after the name
    bool        typed    = false;
};

// The parameters of a function member, and the offset of its `)`; the `(` of a function without one is not found.
std::vector<Param> function_params(RuleCtx& c, const QMember& m, size_t& close_off)
{
    std::vector<Param> out;
    const std::vector<QTok>& t = c.sf().toks;
    size_t open = 0;
    bool   have = false;
    for (size_t i = 0; i < t.size(); ++i)
    {
        if (t[i].off < m.name_e)
            continue;
        if (t[i].off >= m.e)
            break;
        if (t[i].kind == QK::Punct && t[i].text == "(")
        {
            open = i;
            have = true;
            break;
        }
    }
    close_off = 0;
    if (!have)
        return out;
    int    d = 0;
    size_t b = open + 1;
    for (size_t k = open; k < t.size(); ++k)
    {
        if (t[k].kind != QK::Punct)
            continue;
        const std::string& s = t[k].text;
        if (s == "(" || s == "[" || s == "{")
            ++d;
        else if (s == ")" || s == "]" || s == "}")
        {
            if (--d == 0)
            {
                close_off = t[k].off;
                if (k > b && t[b].kind == QK::Ident)
                {
                    Param p;
                    p.name     = t[b].text;
                    p.name_end = t[b].end;
                    p.typed    = k > b + 1 && t[b + 1].kind == QK::Punct && t[b + 1].text == ":";
                    out.push_back(p);
                }
                return out;
            }
        }
        else if (s == "," && d == 1)
        {
            if (k > b && t[b].kind == QK::Ident)
            {
                Param p;
                p.name     = t[b].text;
                p.name_end = t[b].end;
                p.typed    = k > b + 1 && t[b + 1].kind == QK::Punct && t[b + 1].text == ":";
                out.push_back(p);
            }
            b = k + 1;
        }
    }
    return out;
}

std::string line_indent(const std::string& s, size_t off)
{
    size_t ls = s.rfind('\n', off == 0 ? 0 : off - 1);
    ls        = ls == std::string::npos ? 0 : ls + 1;
    std::string indent;
    for (size_t i = ls; i < s.size() && (s[i] == ' ' || s[i] == '\t'); ++i)
        indent += s[i];
    return indent;
}

std::string cxx_default_note(const std::string& t)
{
    return t;
}

//--- singleton -----------------------------------------------------------------
//
// A QtObject singleton is a `global`: properties and signals carry over; an `id:` is not allowed in one (and
// `root.x` is `x`); its functions are C++ in DIL ("a global's function must be native"): each becomes a native
// function with the types the call sites and the body say, a neutral body, and a numbered TODO that carries
// the JavaScript it replaces.

void rule_singleton(RuleCtx& c)
{
    QFile&         sf = c.sf();
    const QmlUnit& q  = *c.u.unit;
    if (!q.singleton || !sf.root)
        return;
    QElement&         root    = *sf.root;
    const std::string root_id = element_id(root);
    for (const QMember& m : root.members)
        if (m.kind == QMember::Id)
            c.edit(m.b, line_end_after(sf.text, m.e), "", "singleton-id");
    if (!root_id.empty())
        for (size_t i = 0; i + 2 < sf.toks.size(); ++i)
        {
            const QTok& t = sf.toks[i];
            if (t.kind == QK::Ident && t.text == root_id && sf.toks[i + 1].kind == QK::Punct && sf.toks[i + 1].text == "." &&
                !(i > 0 && sf.toks[i - 1].kind == QK::Punct && (sf.toks[i - 1].text == "." || sf.toks[i - 1].text == "?.")))
                c.edit(t.off, sf.toks[i + 2].off, "", "singleton-id");
        }

    bool has_revision = false;
    for (const QMember& m : root.members)
        has_revision = has_revision || (m.kind == QMember::Property && m.name == "revision");

    for (QMember& m : root.members)
    {
        if (m.kind != QMember::Function)
            continue;
        size_t close_off = 0;
        const std::vector<Param> params = function_params(c, m, close_off);
        std::string plist;
        bool        guessed = false;
        size_t      idx     = 0;
        for (const Param& p : params)
        {
            std::string ty = c.inf.param_type(q.orig_type + "." + m.name, idx);
            if (ty.empty())
            {
                ty      = "string";
                guessed = true;
            }
            if (p.typed)
            {
                // `a: int` already: keep what was written
                const size_t colon = sf.text.find(':', p.name_end);
                const size_t end   = sf.text.find_first_of(",)", colon);
                plist += (plist.empty() ? "" : ", ") + p.name + ": " + trim(sf.text.substr(colon + 1, end - colon - 1));
            }
            else
                plist += (plist.empty() ? "" : ", ") + p.name + ": " + ty;
            ++idx;
        }
        std::string ret = return_type_of(c.u, m, c.inf);
        if (ret.empty())
        {
            ret     = "string";
            guessed = true;
        }
        // the JavaScript the stub replaces, as a comment
        std::string body;
        if (m.has_value)
            body = trim(c.text(m.val_b + 1, m.val_e - 1));
        const std::string indent = line_indent(sf.text, m.b);
        const int         line   = line_of(sf, m.b);
        std::string src_comment;
        for (const std::string& l : split_lines(body))
            src_comment += indent + "    //   " + trim(l) + "\n";
        const std::string msg = "singleton function '" + q.type + "." + m.name + "' is C++ in DIL: its JavaScript body is a comment in the stub" +
                                (guessed ? " (a parameter or return type was guessed: string)" : "");
        const int id = c.rep.todo("B", "singleton-function", c.src(), line, msg, c.text(m.b, m.e));
        std::string out = "function " + m.name + "(" + plist + ")";
        if (ret != "void")
            out += " -> " + ret + (has_revision ? " reads(revision)" : " reads()");
        out += " native\n" + indent + "{\n" + indent + "    // TODO(convert:" + std::to_string(id) + "): write this in C++; the QML's body was:\n" + src_comment;
        if (ret != "void")
            out += indent + "    return {};\n";
        out += indent + "}";
        c.edit(m.b, m.e, out, "singleton-function", 5);
    }
}

//--- var-typing ----------------------------------------------------------------------
//
// `property var x: 0` is an int; `property url` a string; an array of object literals with the same keys is a
// list of a struct made for it (`property list<NavDestination> destinations`).

struct Field { std::string name, type; };

// `{ a: 1, b: "x" }` -> its fields; false when a value's type cannot be told
bool object_fields(RuleCtx& c, size_t b, size_t e, std::vector<Field>& out)
{
    const std::vector<QTok>& t = c.sf().toks;
    // tokens of [b, e): `{` k: v, k: v `}`
    size_t i = 0;
    while (i < t.size() && t[i].off < b)
        ++i;
    if (i >= t.size() || !(t[i].kind == QK::Punct && t[i].text == "{"))
        return false;
    ++i;
    int    d = 0;
    size_t s = i;
    for (; i < t.size() && t[i].end <= e; ++i)
    {
        const bool last = t[i].kind == QK::Punct && t[i].text == "}" && d == 0;
        if (t[i].kind == QK::Punct)
        {
            const std::string& p = t[i].text;
            if (p == "(" || p == "[" || p == "{") ++d;
            else if ((p == ")" || p == "]" || p == "}") && !last) --d;
        }
        if (last || (d == 0 && t[i].kind == QK::Punct && t[i].text == ","))
        {
            if (i > s)
            {
                if (!(t[s].kind == QK::Ident || t[s].kind == QK::String) || !(t[s + 1].kind == QK::Punct && t[s + 1].text == ":") || i < s + 3)
                    return false;
                Field f;
                f.name = t[s].kind == QK::String ? t[s].text.substr(1, t[s].text.size() - 2) : t[s].text;
                const std::string vtext = c.text(t[s + 2].off, t[i - 1].end);
                f.type                  = c.inf.type_of(vtext, c.src());
                if (f.type.empty() || f.type.compare(0, 4, "list") == 0)
                    return false;
                out.push_back(f);
            }
            s = i + 1;
            if (last)
                break;
        }
    }
    return !out.empty();
}

std::string singular(const std::string& n)
{
    std::string s = n;
    if (s.size() > 3 && ends_with(s, "ies"))
        s = s.substr(0, s.size() - 3) + "y";
    else if (s.size() > 3 && ends_with(s, "s") && !ends_with(s, "ss"))
        s.pop_back();
    if (!s.empty())
        s[0] = (char)std::toupper((unsigned char)s[0]);
    return s;
}

void rule_var_typing(RuleCtx& c)
{
    QFile& sf = c.sf();
    if (!sf.root)
        return;
    for_each_member(*sf.root, [&](QMember& m, QElement& owner) {
        (void)owner;
        if (m.kind != QMember::Property)
            return;
        const std::string ty = m.type;
        if (ty == "url" || ty == "double" || ty == "qreal")
        {
            c.edit(m.type_b, m.type_e, ty == "url" ? "string" : "real", "var-typing");
            return;
        }
        if (ty != "var" && ty != "variant")
            return;
        if (!m.has_value)
            return;
        const std::string val = c.text(m.val_b, m.val_e);
        std::string       t   = c.inf.type_of(val, c.src());
        if (!t.empty())
        {
            c.edit(m.type_b, m.type_e, t, "var-typing");
            return;
        }
        // an array of object literals, or one object literal: a struct made for it
        const std::vector<QTok>& toks = sf.toks;
        const bool is_array = trim(val).size() > 1 && trim(val)[0] == '[';
        const bool is_obj   = trim(val).size() > 1 && trim(val)[0] == '{';
        if (!is_array && !is_obj)
            return;
        std::vector<std::pair<size_t, size_t>> objs;   // offsets of each `{...}`
        if (is_obj)
            objs.push_back({ m.val_b, m.val_e });
        else
        {
            int    d = 0;
            size_t start = 0;
            for (const QTok& x : toks)
            {
                if (x.off < m.val_b || x.end > m.val_e)
                    continue;
                if (x.kind != QK::Punct)
                    continue;
                if (x.text == "[" && d == 0) { ++d; continue; }
                if (x.text == "{" || x.text == "(" || x.text == "[")
                {
                    if (x.text == "{" && d == 1)
                        start = x.off;
                    ++d;
                }
                else if (x.text == "}" || x.text == ")" || x.text == "]")
                {
                    --d;
                    if (x.text == "}" && d == 1)
                        objs.push_back({ start, x.end });
                }
            }
        }
        if (objs.empty())
            return;
        std::vector<Field> fields;
        bool               ok = true;
        for (size_t k = 0; k < objs.size() && ok; ++k)
        {
            std::vector<Field> f;
            if (!object_fields(c, objs[k].first, objs[k].second, f))
            {
                ok = false;
                break;
            }
            if (k == 0)
                fields = f;
            else
            {
                if (f.size() != fields.size())
                {
                    ok = false;
                    break;
                }
                for (const Field& x : f)
                {
                    bool found = false;
                    for (Field& y : fields)
                        if (y.name == x.name)
                        {
                            found = true;
                            if (y.type != x.type)
                            {
                                if ((y.type == "int" && x.type == "real") || (y.type == "real" && x.type == "int"))
                                    y.type = "real";
                                else
                                    ok = false;
                            }
                        }
                    ok = ok && found;
                }
            }
        }
        if (!ok)
            return;
        std::string name = c.u.unit->type + singular(m.name);
        while (c.inf.structs.count(name))
            name += "Row";
        c.inf.structs.insert(name);
        std::string decl = "struct " + name + "\n{\n";
        for (const Field& f : fields)
            decl += "    " + f.name + ": " + f.type + "\n";
        decl += "}\n";
        c.u.extra_decls.push_back(decl);
        c.edit(m.type_b, m.type_e, is_array ? "list<" + name + ">" : name, "var-typing");
        c.note("var-typing", line_of(sf, m.b), "property var '" + m.name + "' holds " + std::string(is_array ? "object literals" : "an object literal") +
                                                  ": struct " + name + " made for it");
    });
}

//--- param-typing --------------------------------------------------------------------
//
// dilc types a function's parameters from its first call in the same component; one that file never calls is typed
// from the calls in other files (the function's name unique among the files' functions).

void rule_param_typing(RuleCtx& c)
{
    QFile& sf = c.sf();
    if (!sf.root || c.u.unit->singleton)
        return;
    for_each_member(*sf.root, [&](QMember& m, QElement& owner) {
        if (m.kind != QMember::Function)
            return;
        // the declarations inside delegates and nested elements are dilc's to type; the component's own functions only
        if (&owner != sf.root.get())
            return;
        size_t close_off = 0;
        const std::vector<Param> params = function_params(c, m, close_off);
        bool any_untyped = false;
        for (const Param& p : params)
            any_untyped = any_untyped || !p.typed;
        if (!any_untyped)
            return;
        // called in this file?
        const auto own = c.inf.calls.find(m.name + "@" + c.src());
        if (own != c.inf.calls.end() && !own->second.empty())
            return;
        const auto defs = c.inf.fn_defs.find(m.name);
        if (defs == c.inf.fn_defs.end() || defs->second != 1)
            return;
        size_t idx = 0;
        for (const Param& p : params)
        {
            if (!p.typed)
            {
                const std::string ty = c.inf.param_type("*." + m.name, idx);
                if (!ty.empty())
                    c.edit(p.name_end, p.name_end, ": " + ty, "param-typing");
            }
            ++idx;
        }
    });
}


//--- font-weight -----------------------------------------------------------------
//
// `font.weight: Font.DemiBold`: DIL takes the number (1 to 1000).

void rule_font_weight(RuleCtx& c)
{
    static const std::map<std::string, int> w = { { "Thin", 100 }, { "ExtraLight", 200 }, { "Light", 300 }, { "Normal", 400 },
                                                  { "Medium", 500 }, { "DemiBold", 600 }, { "Bold", 700 }, { "ExtraBold", 800 },
                                                  { "Black", 900 } };
    const std::vector<QTok>& t = c.sf().toks;
    for (size_t i = 0; i + 2 < t.size(); ++i)
        if (t[i].kind == QK::Ident && t[i].text == "Font" && t[i + 1].kind == QK::Punct && t[i + 1].text == "." &&
            t[i + 2].kind == QK::Ident && w.count(t[i + 2].text) && !(i > 0 && t[i - 1].kind == QK::Punct && t[i - 1].text == "."))
            c.edit(t[i].off, t[i + 2].end, std::to_string(w.at(t[i + 2].text)), "font-weight");
}

//--- tap-threshold -----------------------------------------------------------------
//
// TapHandler's `longPressThreshold` is seconds in QML and milliseconds in DIL (as
// a Timer's interval; the user's decision, review 2026-11-02g): a number is
// multiplied out, anything else is scaled where it is written.

void rule_tap_threshold(RuleCtx& c)
{
    QFile& sf = c.sf();
    if (!sf.root)
        return;
    for_each_member(*sf.root, [&](QMember& m, QElement& el) {
        if (el.kind != "TapHandler" || m.kind != QMember::Assign || m.name != "longPressThreshold" || !m.has_value ||
            m.value_is_block)
            return;
        const std::string v = trim(c.text(m.val_b, m.val_e));
        char*             end = nullptr;
        const double      s   = strtod(v.c_str(), &end);
        std::string       ms;
        if (!v.empty() && end && *end == '\0')
        {
            char buf[32];
            snprintf(buf, sizeof buf, "%g", s * 1000.0);
            ms = buf;
        }
        else
            ms = "(" + v + ") * 1000";
        c.edit(m.val_b, m.val_e, ms, "tap-threshold");
    });
}

//--- overlay -----------------------------------------------------------------------
//
// Popups are windows in DIL: `parent: Overlay.overlay` is dropped, and the overlay's size is the screen's.

void rule_overlay(RuleCtx& c)
{
    QFile& sf = c.sf();
    if (!sf.root)
        return;
    for_each_member(*sf.root, [&](QMember& m, QElement&) {
        if (m.kind == QMember::Assign && m.name == "parent" && m.has_value && trim(c.text(m.val_b, m.val_e)) == "Overlay.overlay")
            c.edit(m.b, line_end_after(sf.text, m.e), "", "overlay");
    });
    const std::vector<QTok>& t = sf.toks;
    for (size_t i = 0; i + 2 < t.size(); ++i)
    {
        if (!(t[i].kind == QK::Ident && t[i].text == "Overlay" && t[i + 1].kind == QK::Punct && t[i + 1].text == "." &&
              t[i + 2].kind == QK::Ident && t[i + 2].text == "overlay"))
            continue;
        if (i + 4 < t.size() && t[i + 3].kind == QK::Punct && t[i + 3].text == "." && t[i + 4].kind == QK::Ident &&
            (t[i + 4].text == "width" || t[i + 4].text == "height"))
            c.edit(t[i].off, t[i + 4].end, "Screen." + t[i + 4].text, "overlay");
        else if (i + 3 < t.size() && t[i + 3].kind == QK::Punct && t[i + 3].text == "?")
            c.edit(t[i].off, t[i + 2].end, "true", "overlay");
    }
}

//--- singleton-window ----------------------------------------------------------------
//
// A singleton that holds the window (`property Window window`) only ever asked it for its size: a DIL screen is the whole
// window, whose size is the Screen's.

void rule_singleton_window(RuleCtx& c)
{
    QFile&         sf = c.sf();
    const QmlUnit& q  = *c.u.unit;
    if (!q.singleton || !sf.root)
        return;
    std::string name;
    for (const QMember& m : sf.root->members)
        if (m.kind == QMember::Property && (m.type == "Window" || m.type == "ApplicationWindow") && m.name != "")
        {
            name = m.name;
            c.edit(m.b, line_end_after(sf.text, m.e), "", "singleton-window");
            c.note("singleton-window", line_of(sf, m.b),
                   "'" + q.type + "." + name + "' held the window; a DIL screen is the whole window, so its size is Screen.width/height");
        }
    if (name.empty())
        return;
    const std::vector<QTok>& t = sf.toks;
    for (size_t i = 0; i + 1 < t.size(); ++i)
    {
        if (!(t[i].kind == QK::Ident && t[i].text == name) || (i > 0 && t[i - 1].kind == QK::Punct && t[i - 1].text == "."))
            continue;
        if (i + 2 < t.size() && t[i + 1].kind == QK::Punct && t[i + 1].text == "." && t[i + 2].kind == QK::Ident &&
            (t[i + 2].text == "width" || t[i + 2].text == "height"))
            c.edit(t[i].off, t[i + 2].end, "Screen." + t[i + 2].text, "singleton-window");
        else if (t[i + 1].kind == QK::Punct && t[i + 1].text == "?")
            c.edit(t[i].off, t[i].end, "true", "singleton-window");
    }
}

//--- binding-conversion ---------------------------------------------------------------
//
// `property int fontSize: App.setting("x")`: a string given to a number. QML converts; DIL's implicit conversions do
// not take a string to a number, so the conversion is written.

void rule_binding_conversion(RuleCtx& c)
{
    QFile& sf = c.sf();
    if (!sf.root)
        return;
    for_each_member(*sf.root, [&](QMember& m, QElement&) {
        if (m.kind != QMember::Property || !m.has_value || m.value_is_block || !m.elems.empty())
            return;
        const std::string want = m.type;
        if (want != "int" && want != "real" && want != "double" && want != "bool")
            return;
        const std::string val = trim(c.text(m.val_b, m.val_e));
        if (val.empty() || val[0] == '{' || val[0] == '[')
            return;
        const std::string got = c.inf.type_of(val, c.src());
        if (got != "string")
            return;
        std::string repl;
        if (want == "int")
            repl = "parseInt(" + val + ")";
        else if (want == "bool")
            repl = "(" + val + ") === \"true\"";
        else
            repl = "parseFloat(" + val + ")";
        c.edit(m.val_b, m.val_e, repl, "binding-conversion");
        c.note("binding-conversion", line_of(sf, m.b), "'" + m.name + "' (" + want + ") was given a string: written as " + repl.substr(0, 40));
    });
}


//--- stackview -------------------------------------------------------------------------
//
// DIL's StackView pushes and pops the pages written inside it: `initialItem: Page { }` becomes a child with an id and
// `initialItem: thatId`; `push("X.qml", {})` pushes an instance of X written in the stack; a page that popped the
// stack it does not declare (`mainStackView.pop()`) has a popRequested() signal, which the stack handles.

std::string indent_of_member(RuleCtx& c, const QMember& m)
{
    return line_indent(c.sf().text, m.b);
}

void rule_stackview(RuleCtx& c)
{
    QFile& sf = c.sf();
    if (!sf.root)
        return;
    const QmlUnit& q = *c.u.unit;

    // the page that pops a foreign stack
    {
        const auto pp = c.inf.poppers.find(q.src);
        if (pp != c.inf.poppers.end())
        {
            const std::string stack = pp->second;
            const std::vector<QTok>& t = sf.toks;
            for (size_t i = 0; i + 4 < t.size(); ++i)
                if (t[i].kind == QK::Ident && t[i].text == stack && t[i + 1].text == "." && t[i + 2].text == "pop" && t[i + 3].text == "(" &&
                    t[i + 4].text == ")")
                    c.edit(t[i].off, t[i + 4].end, "popRequested()", "stackview");
            // the signal, at the top of the root's body
            const std::string ind = sf.root->members.empty() ? "    " : line_indent(sf.text, sf.root->members[0].b);
            c.edit(sf.root->brace_b + 1, sf.root->brace_b + 1, "\n" + ind + "signal popRequested()\n", "stackview");
            c.note("stackview", line_of(sf, sf.root->b), "'" + stack + ".pop()' is this page's popRequested() signal; the stack that shows it handles it");
        }
    }

    for_each_element(*sf.root, [&](QElement& stack, QElement*, QMember*) {
        if (stack.kind != "StackView")
            return;
        std::string sid = element_id(stack);
        // a page type that popped this stack: its instance gets the handler
        const auto popper_of = [&](const std::string& page_type) -> bool {
            const QmlUnit* pu = c.p.unit_by_type(page_type);
            if (!pu)
                return false;
            const auto pp = c.inf.poppers.find(pu->src);
            return pp != c.inf.poppers.end() && pp->second == sid;
        };
        const std::string member_ind = stack.members.empty() ? "    " : line_indent(sf.text, stack.members[0].b);

        for (QMember& m : stack.members)
        {
            // initialItem: Page { ... }
            if (m.kind == QMember::Assign && m.name == "initialItem" && m.has_value && m.elems.size() == 1 && !m.elems_in_array)
            {
                QElement&   el = *m.elems[0];
                std::string pid = element_id(el);
                if (pid.empty())
                {
                    pid = (sid.empty() ? "stack" : sid) + "Initial";
                    c.edit(el.brace_b + 1, el.brace_b + 1, "\n" + member_ind + "    id: " + pid, "stackview");
                }
                if (popper_of(el.kind))
                    c.edit(el.brace_b + 1, el.brace_b + 1, "\n" + member_ind + "    onPopRequested: " + sid + ".pop()", "stackview");
                // `initialItem: ` -> `initialItem: pid` and the element, where the value was, is the first child
                c.edit(m.val_b, m.val_b, pid + "\n" + member_ind, "stackview");
                c.note("stackview", line_of(sf, m.b), "initialItem's element is a child of the stack (id " + pid + ")");
            }
        }

        // push("X.qml") and push("X.qml", {}) written in this unit: the instance is written in the stack
        if (sid.empty())
            return;
        const std::vector<QTok>& t = sf.toks;
        std::set<std::string> made;
        for (size_t i = 0; i + 5 < t.size(); ++i)
        {
            if (!(t[i].off >= sf.text.size() ? false : true))
                continue;
            if (!(t[i].kind == QK::Ident && t[i].text == sid && t[i + 1].text == "." && t[i + 2].text == "push" && t[i + 3].text == "(" &&
                  t[i + 4].kind == QK::String))
                continue;
            // inside this stack's file region only: units declare their own
            std::string lit = t[i + 4].text.substr(1, t[i + 4].text.size() - 2);
            if (!ends_with(lit, ".qml"))
                continue;
            const std::string type = fs::path(lit).stem().string();
            const QmlUnit*    pu   = c.p.unit_by_type(type);
            if (!pu)
                continue;
            // the argument list: ("X.qml") or ("X.qml", {})
            size_t j = i + 5;
            bool   empty_props = false;
            if (t[j].kind == QK::Punct && t[j].text == ")")
                empty_props = true;
            else if (t[j].text == "," && j + 3 < t.size() && t[j + 1].text == "{" && t[j + 2].text == "}" && t[j + 3].text == ")")
            {
                empty_props = true;
                j += 3;
            }
            if (!empty_props)
                continue;
            const std::string inst = sid + "_" + pu->orig_type;
            if (made.insert(inst).second)
            {
                std::string text = "\n" + member_ind + pu->orig_type + " {\n" + member_ind + "    id: " + inst;
                if (c.inf.poppers.count(pu->src) && c.inf.poppers.at(pu->src) == sid)
                    text += "\n" + member_ind + "    onPopRequested: " + sid + ".pop()";
                text += "\n" + member_ind + "}\n" + line_indent(sf.text, stack.e - 1);
                c.edit(stack.e - 1, stack.e - 1, text, "stackview");
                c.u.needs.insert(pu->orig_type);
            }
            c.edit(t[i + 3].end, t[j].end, inst + ")", "stackview");
            c.note("stackview", t[i].line, "push(\"" + lit + "\") pushes " + inst + ", an instance of " + pu->type + " written in the stack");
        }
    });
}


//--- global-assigned ----------------------------------------------------------------------
//
// A singleton property with a binding that other files assign (`UI.fontSize = value`) is a plain property in DIL: the
// binding would be replaced at the first assignment in QML too. Its initial value is the type's default here, and the
// TODO says what the binding was, so that C++ (or a handler) can set it.

void rule_global_assigned(RuleCtx& c)
{
    QFile&         sf = c.sf();
    const QmlUnit& q  = *c.u.unit;
    if (!q.singleton || !sf.root)
        return;
    for (QMember& m : sf.root->members)
    {
        if (m.kind != QMember::Property || !m.has_value || m.value_is_block || !m.elems.empty())
            continue;
        if (!c.inf.assigned_globals.count(q.orig_type + "." + m.name))
            continue;
        std::string def;
        const std::string ty = m.type;
        if (ty == "int" || ty == "real" || ty == "double")
            def = "0";
        else if (ty == "bool")
            def = "false";
        else if (ty == "string")
            def = "\"\"";
        else
            continue;
        const std::string val = trim(c.text(m.val_b, m.val_e));
        // a literal is a fine initial value already
        {
            char* end = nullptr;
            std::strtod(val.c_str(), &end);
            if ((end && *end == '\0' && !val.empty()) || val == "true" || val == "false" || (val.size() >= 2 && (val[0] == '"' || val[0] == '\'')))
                continue;
        }
        const int id = c.rep.todo("B", "global-assigned", c.src(), line_of(sf, m.b),
                                  "'" + q.type + "." + m.name + "' is assigned from other files and its binding `" + val.substr(0, 60) +
                                      "` cannot stay: it starts as " + def + "; set it from C++ or a handler",
                                  c.text(m.b, m.e));
        c.edit(m.val_b, m.val_e, def + "   // TODO(convert:" + std::to_string(id) + "): was `" + replace_all(val.substr(0, 80), "\n", " ") + "`", "global-assigned");
    }
}

//--- binding-element ------------------------------------------------------------------------
//
// `Binding { target: x; property: "text"; value: v; when: c }` is DIL's `Binding { on: x.text; value: v; when: c }`.

void rule_binding_element(RuleCtx& c)
{
    QFile& sf = c.sf();
    if (!sf.root)
        return;
    for_each_element(*sf.root, [&](QElement& e, QElement*, QMember*) {
        if (e.kind != "Binding" || !e.on_prop.empty())
            return;
        const QMember *target = nullptr, *prop = nullptr;
        std::vector<const QMember*> other;
        for (const QMember& m : e.members)
        {
            if (m.kind == QMember::Assign && m.name == "target")
                target = &m;
            else if (m.kind == QMember::Assign && m.name == "property")
                prop = &m;
            else if (m.kind == QMember::Assign && (m.name == "restoreMode" || m.name == "delayed"))
                other.push_back(&m);
        }
        if (!target || !prop || !target->has_value || !prop->has_value)
            return;
        const std::string pv = trim(c.text(prop->val_b, prop->val_e));
        if (pv.size() < 3 || (pv[0] != '"' && pv[0] != '\''))
            return;
        const std::string pname = pv.substr(1, pv.size() - 2);
        const std::string tv    = trim(c.text(target->val_b, target->val_e));
        // `on:` takes the property written out
        c.edit(target->b, target->e, "on: " + tv + "." + pname, "binding-element");
        c.edit(prop->b, line_end_after(sf.text, prop->e), "", "binding-element");
        for (const QMember* o : other)
            c.edit(o->b, line_end_after(sf.text, o->e), "", "binding-element");
    });
}

//--- struct-literal --------------------------------------------------------------------------
//
// `model: [ { text: "A", value: 1 }, { text: "B", value: 2 } ]`: DIL wants the literals named; the array's items
// become a struct made for them and each literal is written with its name.

void rule_struct_literal(RuleCtx& c)
{
    QFile& sf = c.sf();
    if (!sf.root)
        return;
    for_each_member(*sf.root, [&](QMember& m, QElement&) {
        if (m.kind != QMember::Assign || !m.has_value || m.value_is_block)
            return;
        const std::string val = trim(c.text(m.val_b, m.val_e));
        if (val.size() < 3 || val[0] != '[')
            return;
        // the object literals at depth 1
        std::vector<std::pair<size_t, size_t>> objs;
        {
            int    d = 0;
            size_t start = 0;
            bool   other_items = false;
            for (const QTok& x : sf.toks)
            {
                if (x.off < m.val_b || x.end > m.val_e)
                    continue;
                if (x.kind == QK::Punct && x.text == "[" && d == 0) { ++d; continue; }
                if (x.kind == QK::Punct && (x.text == "{" || x.text == "(" || x.text == "["))
                {
                    if (x.text == "{" && d == 1)
                        start = x.off;
                    ++d;
                }
                else if (x.kind == QK::Punct && (x.text == "}" || x.text == ")" || x.text == "]"))
                {
                    --d;
                    if (x.text == "}" && d == 1)
                        objs.push_back({ start, x.end });
                }
                else if (d == 1 && x.kind != QK::Punct)
                    other_items = true;   // a non-object item
            }
            if (other_items || objs.empty())
                return;
        }
        std::vector<Field> fields;
        for (size_t k = 0; k < objs.size(); ++k)
        {
            std::vector<Field> f;
            if (!object_fields(c, objs[k].first, objs[k].second, f))
                return;
            if (k == 0)
                fields = f;
            else
            {
                if (f.size() != fields.size())
                    return;
                for (const Field& x : f)
                {
                    bool found = false;
                    for (Field& y : fields)
                        if (y.name == x.name)
                        {
                            found = true;
                            if (y.type != x.type)
                            {
                                if ((y.type == "int" && x.type == "real") || (y.type == "real" && x.type == "int"))
                                    y.type = "real";
                                else
                                    return;
                            }
                        }
                    if (!found)
                        return;
                }
            }
        }
        std::string name = c.u.unit->type + singular(m.name == "model" ? "Entry" : m.name);
        while (c.inf.structs.count(name))
            name += "Row";
        c.inf.structs.insert(name);
        std::string decl = "struct " + name + "\n{\n";
        for (const Field& f : fields)
            decl += "    " + f.name + ": " + f.type + "\n";
        decl += "}\n";
        c.u.extra_decls.push_back(decl);
        for (const auto& o : objs)
            c.edit(o.first, o.first, name + " ", "struct-literal");
        c.note("struct-literal", line_of(sf, m.b), "the object literals of '" + m.name + "' are " + name + " (struct made for them)");
    });
}

//--- create-component ------------------------------------------------------------------------
//
// `Qt.createComponent("X.qml").createObject(parent, {props})` is `X.create(parent, {props})`.

void rule_create_component(RuleCtx& c)
{
    QFile& sf = c.sf();
    const std::vector<QTok>& t = sf.toks;
    for (size_t i = 0; i + 8 < t.size(); ++i)
    {
        if (!(t[i].kind == QK::Ident && t[i].text == "Qt" && t[i + 1].text == "." && t[i + 2].text == "createComponent" && t[i + 3].text == "(" &&
              t[i + 4].kind == QK::String && t[i + 5].text == ")" && t[i + 6].text == "." && t[i + 7].text == "createObject" && t[i + 8].text == "("))
            continue;
        std::string lit = t[i + 4].text.substr(1, t[i + 4].text.size() - 2);
        if (!ends_with(lit, ".qml"))
            continue;
        const std::string type = fs::path(lit).stem().string();
        const QmlUnit*    pu   = c.p.unit_by_type(type);
        if (!pu)
            continue;
        c.edit(t[i].off, t[i + 8].end, pu->type + ".create(", "create-component");
        c.u.needs.insert(pu->orig_type);
        c.note("create-component", t[i].line, "Qt.createComponent(\"" + lit + "\").createObject(...) is " + pu->type + ".create(...)");
    }
}


//--- bridge-install ----------------------------------------------------------------------
//
// The bridge publishes the C++ values into the globals (qt2dil::install_bridge). main() does it on the device; the
// desktop preview never runs main, so the root component does it too, once, from a hidden child.

void rule_bridge_install(RuleCtx& c)
{
    QFile&         sf = c.sf();
    const QmlUnit& q  = *c.u.unit;
    if (!sf.root || q.singleton || q.type != c.p.root_type)
        return;
    bool bridged = false;
    for (const auto& kv : c.extern_types)
        bridged = bridged || kv.second == "ui/globals.dil";
    if (!bridged)
        return;
    const std::string ind = sf.root->members.empty() ? "    " : line_indent(sf.text, sf.root->members[0].b);
    c.u.extra_decls.push_back("native {\n#include \"dil_bridge.h\"\n}\n");
    c.edit(sf.root->brace_b + 1, sf.root->brace_b + 1,
           "\n" + ind + "// convert: publishes the C++ values into the globals (main() does too, on the device; the preview has no main)\n" + ind +
               "Item {\n" + ind + "    visible: false\n" + ind + "    Component.onCompleted: native { dil_compat::install_bridge(); }\n" + ind + "}\n",
           "bridge-install");
}

//--- brace-escape --------------------------------------------------------------
//
// In DIL's string a `{` opens an interpolation hole; QML has none, so a brace in a QML string
// is a plain character and is written `\{`.

void rule_brace_escape(RuleCtx& c)
{
    QFile& sf = c.sf();
    for (const QTok& t : sf.toks)
    {
        if (t.kind != QK::String || t.text.find('{') == std::string::npos)
            continue;
        std::string o;
        for (size_t i = 0; i < t.text.size(); ++i)
        {
            if (t.text[i] == '\\' && i + 1 < t.text.size())
            {
                o += t.text[i];
                o += t.text[i + 1];
                ++i;
                continue;
            }
            if (t.text[i] == '{')
                o += '\\';
            o += t.text[i];
        }
        c.edit(t.off, t.end, o, "brace-escape");
    }
}

//--- assets --------------------------------------------------------------------
//
// A picture or font named by a literal ("qrc:/img/a.png", ":/a.png", "../img/a.png") is copied to
// ui/ and named there; one named by an expression is noted: it cannot be found at build time.

std::string asset_dst(const Project& p, const std::string& file)
{
    for (const QrcEntry& e : p.qrc)
        if (e.file == file && e.exists)
        {
            std::string r = e.res_path;
            if (!r.empty() && r[0] == '/')
                r.erase(0, 1);
            return "ui/" + r;
        }
    return "ui/" + file;
}


//--- icons ---------------------------------------------------------------------
//
// A picture named while running -- "qrc:/icons/" + name + ".svg" -- cannot be found at build time. The directory
// behind the literal prefix is copied to ui/ and handed to ICONS, which compiles every SVG in it and finds them by
// path; other formats are copied beside the .dil.

void note_dynamic_source(RuleCtx& c, const QMember& m, const std::string& expr)
{
    // the first string literal of the expression: the prefix
    const QTok* first = nullptr;
    for (const QTok& t : c.sf().toks)
        if (t.off >= m.val_b && t.end <= m.val_e && t.kind == QK::String)
        {
            first = &t;
            break;
        }
    const int line = line_of(c.sf(), m.b);
    if (!first)
    {
        c.note("assets", line, "'" + m.name + "' is built from an expression with no literal prefix: pictures it names are found only if they sit beside the .dil");
        return;
    }
    std::string prefix = first->text.substr(1, first->text.size() - 2);
    // the directory part of the prefix
    const size_t slash = prefix.find_last_of('/');
    const std::string dir = slash == std::string::npos ? "" : prefix.substr(0, slash + 1);
    std::vector<std::pair<std::string, std::string>> found;   // file -> destination
    {
        std::string ref = dir;
        if (starts_with(ref, "qrc:///")) ref = ref.substr(6);
        else if (starts_with(ref, "qrc:/")) ref = ref.substr(4);
        else if (starts_with(ref, ":/")) ref = ref.substr(1);
        if (!ref.empty() && ref[0] == '/')
        {
            for (const QrcEntry& e : c.p.qrc)
                if (e.exists && starts_with(e.res_path, ref))
                    found.push_back({ e.file, asset_dst(c.p, e.file) });
        }
        else if (!ref.empty())
        {
            const fs::path base = (fs::path(c.src()).parent_path() / ref).lexically_normal();
            std::error_code ec;
            if (fs::is_directory(c.p.in_dir / base, ec))
                for (fs::directory_iterator it(c.p.in_dir / base, ec), end; it != end && !ec; it.increment(ec))
                    if (it->is_regular_file(ec))
                    {
                        const std::string rel = gen(fs::path(rel_to(it->path(), c.p.in_dir)));
                        found.push_back({ rel, "ui/" + rel });
                    }
        }
    }
    if (found.empty())
    {
        c.note("assets", line, "'" + m.name + "' names pictures while running (prefix '" + prefix + "'): copy them beside the .dil; SVGs also need ICONS in CMakeLists.txt");
        return;
    }
    std::string icon_dir;
    for (const auto& f : found)
    {
        c.u.assets.push_back(f);
        const std::string d = fs::path(f.second).parent_path().generic_string();
        if (icon_dir.empty() || d.size() < icon_dir.size())
            icon_dir = d;
    }
    c.u.icon_dirs.insert(icon_dir);
    c.note("assets", line, std::to_string(found.size()) + " pictures under '" + dir + "' copied to " + icon_dir + "/ and listed under ICONS (named while running)");
    // the expression is rewritten so that the literal prefix names the copy: "qrc:/icons/" -> "icons/"
    const std::string rel_prefix = icon_dir.size() > 3 ? icon_dir.substr(3) + "/" : std::string();
    if (!rel_prefix.empty() && !first->text.empty())
        c.edit(first->off, first->end, std::string(1, first->text[0]) + rel_prefix + prefix.substr(slash == std::string::npos ? 0 : slash + 1) + std::string(1, first->text[0]), "assets");
}

//--- fonts and glyphs -----------------------------------------------------------------

void rule_glyphs(RuleCtx& c)
{
    QFile& sf = c.sf();
    int    n  = 0;
    for (const QTok& t : sf.toks)
    {
        if (t.kind != QK::String && t.kind != QK::Template)
            continue;
        bool pua = false;
        for (size_t i = 0; i + 2 < t.text.size() && !pua; ++i)
        {
            const unsigned char b0 = (unsigned char)t.text[i];
            // U+E000..U+F8FF are EE 80 80 .. EF A3 BF in UTF-8
            if (b0 == 0xEE || (b0 == 0xEF && (unsigned char)t.text[i + 1] <= 0xA3))
                pua = true;
            if (t.text[i] == '\\' && t.text[i + 1] == 'u' && i + 5 < t.text.size() &&
                (t.text[i + 2] == 'e' || t.text[i + 2] == 'E' || t.text[i + 2] == 'f' || t.text[i + 2] == 'F') &&
                std::isxdigit((unsigned char)t.text[i + 3]))
                pua = true;
        }
        n += pua ? 1 : 0;
    }
    if (n)
        c.note("fonts", 0, std::to_string(n) + " string(s) hold private-use glyphs (an icon font such as Font Awesome): they are copied as written; "
                           "keep the files UTF-8 and register the font with FONTS (a tool that rewrites the file may drop them)");
}

//--- image-sourcesize -----------------------------------------------------------------
//
// A picture in a delegate without sourceSize is decoded at its full size for every row (the "list thumbnail costs
// seconds" gotcha): said once per file, with the count.

void rule_image_sourcesize(RuleCtx& c)
{
    QFile& sf = c.sf();
    if (!sf.root)
        return;
    int n = 0;
    std::function<void(QElement&, bool)> walk = [&](QElement& e, bool in_delegate) {
        const bool img = e.kind == "Image" || e.kind == "AnimatedImage" || e.kind == "BorderImage";
        if (img && in_delegate)
        {
            bool has = false;
            for (const QMember& m : e.members)
                has = has || starts_with(m.name, "sourceSize");
            for (const QMember& m : e.members)
                if (m.kind == QMember::Group && m.name == "sourceSize")
                    has = true;
            if (!has)
                ++n;
        }
        for (QMember& m : e.members)
            for (auto& sub : m.elems)
                walk(*sub, in_delegate || m.name == "delegate" || e.kind == "Repeater" || e.kind == "ListView" || e.kind == "GridView");
    };
    walk(*sf.root, false);
    if (n)
        c.note("image-sourcesize", 0, std::to_string(n) + " Image(s) in a delegate without sourceSize: set `sourceSize.width`/`height` or each row decodes the full picture");
}

void rule_assets(RuleCtx& c)
{
    QFile& sf = c.sf();
    if (!sf.root)
        return;
    static const std::set<std::string> source_names = { "source", "icon.source", "sourceComponent_never", "fontSource" };
    for_each_member(*sf.root, [&](QMember& m, QElement& owner) {
        if (m.kind != QMember::Assign || !m.has_value)
            return;
        const bool is_src = source_names.count(m.name) || (ends_with(m.name, ".source") && m.name != "Component.source") ||
                            m.name == "source";
        if (!is_src)
            return;
        // not a Loader's source: that is a component, the loader rule's
        const std::string val = trim(c.text(m.val_b, m.val_e));
        if (val.size() >= 2 && (val[0] == '"' || val[0] == '\'') && val.back() == val[0] &&
            val.find(val[0], 1) == val.size() - 1)
        {
            const std::string lit = val.substr(1, val.size() - 2);
            if (ends_with(lower(lit), ".qml"))
                return;
            const std::string file = resolve_resource(c.p, lit, c.src());
            if (file.empty())
            {
                if (starts_with(lit, "qrc:") || starts_with(lit, ":/") ||
                    (lit.find(':') == std::string::npos && lit.find('.') != std::string::npos && !starts_with(lit, "http")))
                    c.note("assets", line_of(sf, m.b), "resource '" + lit + "' was not found in the project; left as written");
                return;
            }
            const std::string dst = asset_dst(c.p, file);
            const std::string rel = dst.substr(3);   // relative to ui/
            c.edit(m.val_b, m.val_e, "\"" + rel + "\"", "assets");
            // the copy itself is made by the driver from this list
            c.u.assets.push_back({ file, dst });
        }
        else if (val.find("+") != std::string::npos || val.find('`') != std::string::npos)
            note_dynamic_source(c, m, val);
        (void)owner;
    });
}

//--- audio-output ---------------------------------------------------------------------
//
// Qt 6 hangs a MediaPlayer's volume on an AudioOutput (`audioOutput: AudioOutput {
// volume: 0.5 }`); DIL's MediaPlayer carries volume and muted itself, so the AudioOutput
// is folded into the player. Anything else it says (a device) has no counterpart: the
// default device is followed, and a note says so.

void rule_audio_output(RuleCtx& c)
{
    QFile&                   sf = c.sf();
    const std::vector<QTok>& t  = sf.toks;
    for (size_t i = 0; i + 3 < t.size(); ++i)
    {
        if (!(t[i].kind == QK::Ident && t[i].text == "audioOutput" && t[i + 1].kind == QK::Punct && t[i + 1].text == ":" &&
              t[i + 2].kind == QK::Ident && t[i + 2].text == "AudioOutput" && t[i + 3].kind == QK::Punct &&
              t[i + 3].text == "{"))
            continue;
        int    depth = 0;
        size_t close = 0;
        for (size_t j = i + 3; j < t.size(); ++j)
        {
            if (t[j].kind != QK::Punct)
                continue;
            if (t[j].text == "{")
                ++depth;
            else if (t[j].text == "}" && --depth == 0)
            {
                close = j;
                break;
            }
        }
        if (!close)
            continue;
        // The body's members, a line or a `;` each.
        const std::string body = c.text(t[i + 3].end, t[close].off);
        std::vector<std::string> kept, dropped;
        std::string cur;
        auto flush = [&] {
            const std::string m = trim(cur);
            cur.clear();
            if (m.empty())
                return;
            if (starts_with(m, "volume:") || starts_with(m, "muted:"))
                kept.push_back(m);
            else if (!starts_with(m, "id:"))
                dropped.push_back(m);
        };
        for (char ch : body)
        {
            if (ch == '\n' || ch == ';')
                flush();
            else
                cur += ch;
        }
        flush();
        std::string repl;
        for (size_t k = 0; k < kept.size(); ++k)
            repl += (k ? "; " : "") + kept[k];
        if (repl.empty())
            repl = "volume: 1.0";
        c.edit(t[i].off, t[close].end, repl, "audio-output");
        if (!dropped.empty())
            c.note("audio-output", line_of(sf, t[i].off),
                   "AudioOutput's '" + dropped[0] + "' has no counterpart: DIL plays to the default device");
        i = close;
    }
}

} // namespace

const std::vector<Rule>& rule_catalog()
{
    static const std::vector<Rule> rules = {
        { "imports", "A", "QtQuick imports and pragmas are dropped", rule_imports },
        { "file-as-type", "A", "Foo.qml's root becomes `Foo : Root` (a singleton `global Foo`)", rule_file_as_type },
        { "references", "A", "other files' types are imported, renamed ones respelled", rule_references },
        { "brace-escape", "A", "a `{` in a string is `\\{`: QML has no interpolation", rule_brace_escape },
        { "assets", "A", "pictures and fonts named by literals are copied beside the .dil", rule_assets },
        { "singleton", "B", "a QtObject singleton's id goes, its functions become native stubs", rule_singleton },
        { "var-typing", "B", "`property var` gets the type its value has; object literals get a struct", rule_var_typing },
        { "param-typing", "B", "a function never called in its file is typed from the calls elsewhere", rule_param_typing },
        { "font-weight", "A", "Font.DemiBold and the other weights are numbers", rule_font_weight },
        { "overlay", "A", "`parent: Overlay.overlay` is dropped; Overlay.overlay.width is Screen.width", rule_overlay },
        { "tap-threshold", "A", "TapHandler.longPressThreshold in seconds becomes DIL's milliseconds", rule_tap_threshold },
        { "singleton-window", "B", "a singleton's Window property is the Screen", rule_singleton_window },
        { "binding-conversion", "B", "a string given to a number is converted, as QML did", rule_binding_conversion },
        { "stackview", "B", "StackView pages: initialItem and push(\"X.qml\") as children; a page's pop is a signal", rule_stackview },
        { "global-assigned", "B", "a singleton property assigned elsewhere loses its binding", rule_global_assigned },
        { "binding-element", "A", "Binding { target; property; value } is Binding { on: target.property; value }", rule_binding_element },
        { "struct-literal", "B", "an array of object literals as a value gets a struct and each literal its name", rule_struct_literal },
        { "create-component", "A", "Qt.createComponent(\"X.qml\").createObject(...) is X.create(...)", rule_create_component },
        { "bridge-install", "A", "the root component installs the bridge too (the preview has no main)", rule_bridge_install },
        { "audio-output", "A", "`audioOutput: AudioOutput { volume; muted }` is folded into the MediaPlayer", rule_audio_output },
        { "glyphs", "A", "private-use glyphs (icon fonts) are noted", rule_glyphs },
        { "image-sourcesize", "A", "an Image in a delegate with no sourceSize is advised", rule_image_sourcesize },
    };
    return rules;
}

std::string renamed_type(const RuleCtx& c, const std::string& name)
{
    const auto it = c.by_type.find(name);
    return it == c.by_type.end() ? "" : it->second->type;
}

} // namespace qt2dil
