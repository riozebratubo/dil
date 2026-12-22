// qt2dil - expression typing; see qt2dil_infer.h.
#include "qt2dil_infer.h"

#include <algorithm>
#include <cctype>

namespace qt2dil {

namespace {

std::string join_types(const std::string& a, const std::string& b)
{
    if (a.empty() || b.empty())
        return a.empty() ? b : a;
    if (a == b)
        return a;
    if ((a == "int" && b == "real") || (a == "real" && b == "int"))
        return "real";
    return "";   // they disagree
}

bool numeric(const std::string& t)
{
    return t == "int" || t == "real";
}

std::string simple_type(const std::string& declared)
{
    if (declared == "int" || declared == "bool" || declared == "string" || declared == "real")
        return declared;
    if (declared == "double" || declared == "qreal" || declared == "float")
        return "real";
    if (declared == "url")
        return "string";
    if (declared == "color")
        return "color";
    return "";
}

struct Typer
{
    const Inference&  inf;
    const std::string& unit;
    const std::vector<QTok>& t;

    const QTok& at(size_t i) const { return t[std::min(i, t.size() - 1)]; }
    bool        punct(size_t i, const char* p) const { return at(i).kind == QK::Punct && at(i).text == p; }
    bool        ident(size_t i) const { return at(i).kind == QK::Ident; }

    size_t match(size_t i) const   // index after the group opened at i
    {
        const std::string open  = at(i).text;
        const std::string close = open == "(" ? ")" : open == "[" ? "]" : "}";
        int               d     = 0;
        for (size_t k = i; k < t.size(); ++k)
        {
            if (at(k).kind != QK::Punct)
                continue;
            if (at(k).text == open)
                ++d;
            else if (at(k).text == close && --d == 0)
                return k + 1;
        }
        return t.size() - 1;
    }

    // the lowest-precedence operator of `ops` at depth 0 in [b, e), last occurrence (left-assoc): its index or npos
    size_t find_op(size_t b, size_t e, const std::vector<std::string>& ops, bool binary) const
    {
        size_t found = std::string::npos;
        for (size_t i = b; i < e; ++i)
        {
            if (punct(i, "(") || punct(i, "[") || punct(i, "{"))
            {
                i = match(i) - 1;
                continue;
            }
            if (at(i).kind != QK::Punct)
                continue;
            for (const std::string& op : ops)
                if (at(i).text == op)
                {
                    if (binary && i == b)
                        break;   // a unary sign
                    if (binary && at(i - 1).kind == QK::Punct && at(i - 1).text != ")" && at(i - 1).text != "]")
                        break;   // after another operator: unary
                    found = i;
                }
        }
        return found;
    }

    std::string ty(size_t b, size_t e) const
    {
        if (b >= e)
            return "";
        // parenthesized
        if (punct(b, "(") && match(b) == e)
            return ty(b + 1, e - 1);
        // ternary
        {
            size_t q = std::string::npos;
            for (size_t i = b; i < e; ++i)
            {
                if (punct(i, "(") || punct(i, "[") || punct(i, "{"))
                {
                    i = match(i) - 1;
                    continue;
                }
                if (punct(i, "?"))
                {
                    q = i;
                    break;
                }
            }
            if (q != std::string::npos)
            {
                size_t colon = std::string::npos;
                int    nest  = 0;
                for (size_t i = q + 1; i < e; ++i)
                {
                    if (punct(i, "(") || punct(i, "[") || punct(i, "{"))
                    {
                        i = match(i) - 1;
                        continue;
                    }
                    if (punct(i, "?")) ++nest;
                    else if (punct(i, ":") && nest-- == 0)
                    {
                        colon = i;
                        break;
                    }
                }
                if (colon != std::string::npos)
                {
                    const std::string a = ty(q + 1, colon);
                    return a.empty() ? ty(colon + 1, e) : a;
                }
            }
        }
        if (find_op(b, e, { "||", "&&" }, false) != std::string::npos)
            return "bool";
        if (find_op(b, e, { "==", "!=", "<", ">", "<=", ">=" }, false) != std::string::npos)
            return "bool";
        if (const size_t p = find_op(b, e, { "+", "-" }, true); p != std::string::npos)
        {
            const std::string l = ty(b, p), r = ty(p + 1, e);
            if (punct(p, "+") && (l == "string" || r == "string"))
                return "string";
            if (numeric(l) && numeric(r))
                return join_types(l, r);
            return "";
        }
        if (const size_t p = find_op(b, e, { "*", "/", "%" }, true); p != std::string::npos)
        {
            if (punct(p, "/"))
                return "real";
            const std::string l = ty(b, p), r = ty(p + 1, e);
            return numeric(l) && numeric(r) ? join_types(l, r) : "";
        }
        if (punct(b, "!"))
            return "bool";
        if ((punct(b, "-") || punct(b, "+")) && b + 1 < e)
            return ty(b + 1, e);
        if (punct(b, "~"))
            return "int";
        if (ident(b) && (at(b).text == "typeof" || at(b).text == "new"))
            return at(b).text == "typeof" ? "string" : "";

        // a primary and its postfix chain
        if (e - b == 1)
        {
            const QTok& x = at(b);
            if (x.kind == QK::String || x.kind == QK::Template)
                return "string";
            if (x.kind == QK::Number)
                return x.text.find('.') != std::string::npos || x.text.find('e') != std::string::npos ||
                               x.text.find('E') != std::string::npos
                           ? (x.text.size() > 1 && (x.text[1] == 'x' || x.text[1] == 'X') ? "int" : "real")
                           : "int";
            if (x.kind == QK::Ident)
            {
                if (x.text == "true" || x.text == "false")
                    return "bool";
                if (x.text == "null" || x.text == "undefined")
                    return "";
                const auto u = inf.unit_props.find(unit);
                if (u != inf.unit_props.end())
                {
                    const auto p = u->second.find(x.text);
                    if (p != u->second.end())
                        return p->second;
                }
                return "";
            }
        }
        if (punct(b, "["))
        {
            // an array: the common type of its items
            std::string item;
            bool        first = true;
            size_t      s     = b + 1;
            const size_t end  = e - 1;
            for (size_t i = s; i <= end; ++i)
            {
                if (i < end && (punct(i, "(") || punct(i, "[") || punct(i, "{")))
                {
                    i = match(i) - 1;
                    continue;
                }
                if (i == end || punct(i, ","))
                {
                    if (i > s)
                    {
                        const std::string x = ty(s, i);
                        item = first ? x : join_types(item, x);
                        first = false;
                        if (item.empty())
                            return "";
                    }
                    s = i + 1;
                }
            }
            if (item == "string" || item == "int" || item == "real" || item == "bool")
                return "list<" + item + ">";
            return "";
        }
        if (punct(b, "{"))
            return "";

        // the last member of a chain: a.b.c, a.b(x).length
        // find the last top-level `.name` or `.name(...)`
        {
            size_t i = b;
            size_t last_dot = std::string::npos;
            while (i < e)
            {
                if (punct(i, "(") || punct(i, "["))
                {
                    i = match(i);
                    continue;
                }
                if (punct(i, ".") && i + 1 < e && ident(i + 1))
                    last_dot = i;
                ++i;
            }
            if (last_dot != std::string::npos)
            {
                const std::string name = at(last_dot + 1).text;
                const bool        call = last_dot + 2 < e && punct(last_dot + 2, "(");
                // Name.prop of a singleton
                if (!call && last_dot == b + 1 && ident(b))
                {
                    const auto g = inf.global_props.find(at(b).text + "." + name);
                    if (g != inf.global_props.end())
                        return g->second;
                    // `root.prop`, or the root element called by its own id.
                    const auto rid = inf.unit_root_ids.find(unit);
                    if (at(b).text == "root" ||
                        (rid != inf.unit_root_ids.end() && !rid->second.empty() && at(b).text == rid->second))
                    {
                        const auto u = inf.unit_props.find(unit);
                        if (u != inf.unit_props.end() && u->second.count(name))
                            return u->second.at(name);
                    }
                }
                if (name == "length" && !call)
                    return "int";
                static const std::set<std::string> strs = { "toString", "toFixed", "toUpperCase", "toLowerCase", "trim", "trimmed", "slice",
                                                            "substring", "substr", "replace", "concat", "join", "padStart", "padEnd",
                                                            "charAt", "repeat", "toLocaleString", "toISOString", "toLocaleDateString" };
                static const std::set<std::string> ints = { "indexOf", "lastIndexOf", "charCodeAt", "search", "localeCompare" };
                static const std::set<std::string> bools = { "startsWith", "endsWith", "includes", "test", "hasOwnProperty" };
                if (call && strs.count(name) && name != "slice" && name != "concat")
                    return "string";
                if (call && name == "slice")
                    return "";   // a string or a list
                if (call && ints.count(name))
                    return "int";
                if (call && bools.count(name))
                    return "bool";
                if (call && name == "split")
                    return "list<string>";
            }
        }
        // a call of a known free function
        if (ident(b) && punct(b + 1, "(") && match(b + 1) == e)
        {
            const std::string& f = at(b).text;
            if (f == "qsTr" || f == "qsTranslate" || f == "String" || f == "qsTrId")
                return "string";
            if (f == "parseInt")
                return "int";
            if (f == "parseFloat" || f == "Number")
                return "real";
            if (f == "Boolean")
                return "bool";
        }
        // Math.xxx(...), Qt.resolvedUrl(...), JSON.stringify(...), Qt.formatDateTime ...
        if (ident(b) && punct(b + 1, ".") && ident(b + 2) && punct(b + 3, "(") && match(b + 3) == e)
        {
            const std::string o = at(b).text, f = at(b + 2).text;
            if (o == "Math")
            {
                if (f == "floor" || f == "ceil" || f == "round" || f == "trunc" || f == "sign")
                    return "int";
                if (f == "min" || f == "max" || f == "abs")
                {
                    // the type of the arguments
                    std::string r;
                    bool        first = true;
                    size_t      s     = b + 4;
                    for (size_t i = s; i < e; ++i)
                    {
                        if (punct(i, "(") || punct(i, "[") || punct(i, "{"))
                        {
                            i = match(i) - 1;
                            continue;
                        }
                        if (i == e - 1 || punct(i, ","))
                        {
                            const std::string x = ty(s, i);
                            r     = first ? x : join_types(r, x);
                            first = false;
                            s     = i + 1;
                        }
                    }
                    return r;
                }
                return "real";
            }
            {
                const auto g = inf.global_fns.find(o + "." + f);
                if (g != inf.global_fns.end())
                    return g->second;
            }
            if (o == "Qt" && (f == "resolvedUrl" || f == "formatDateTime" || f == "formatDate" || f == "formatTime" || f == "rgba" || f == "tint"))
                return f == "rgba" || f == "tint" ? "color" : "string";
            if (o == "JSON" && f == "stringify")
                return "string";
            if (o == "String")
                return "string";
            // Global.fn(...) with a function already typed? unknown
        }
        return "";
    }
};

// the argument texts of the call whose `(` is token i
std::vector<std::pair<size_t, size_t>> call_args(const std::vector<QTok>& t, size_t open, size_t& close)
{
    std::vector<std::pair<size_t, size_t>> args;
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
                if (k > b)
                    args.push_back({ b, k });
                close = k;
                return args;
            }
        }
        else if (s == "," && d == 1)
        {
            args.push_back({ b, k });
            b = k + 1;
        }
    }
    close = t.size() - 1;
    return args;
}

} // namespace

std::string Inference::type_of(const std::string& expr, const std::string& unit_src) const
{
    const std::vector<QTok> t = lex_qml(expr);
    Typer                   ty{ *this, unit_src, t };
    return ty.ty(0, t.size() - 1);
}

std::string Inference::param_type(const std::string& callee, size_t index) const
{
    const auto it = calls.find(callee);
    if (it == calls.end())
        return "";
    std::string r;
    bool        first = true;
    for (const auto& call : it->second)
    {
        if (index >= call.size() || call[index].empty())
            continue;
        r     = first ? call[index] : join_types(r, call[index]);
        first = false;
        if (r.empty())
            return "";
    }
    return r;
}

Inference build_inference(std::vector<UnitState>& states, const Project& p)
{
    Inference inf;
    for (const UnitState& u : states)
        if (u.unit->singleton)
            inf.globals.insert(u.unit->orig_type);

    for (const auto& kv : p.bridge_types)
    {
        if (kv.second.empty())
            continue;
        if (ends_with(kv.first, "()"))
            inf.global_fns[kv.first.substr(0, kv.first.size() - 2)] = kv.second;
        else
            inf.global_props[kv.first] = kv.second;
    }

    // pass 1: the properties
    for (UnitState& u : states)
    {
        if (!u.sf.root)
            continue;
        const std::string& src = u.unit->src;
        inf.unit_root_ids[src] = element_id(*u.sf.root);
        for (const QMember& m : u.sf.root->members)
        {
            if (m.kind != QMember::Property)
                continue;
            std::string ty = simple_type(m.type);
            if (ty.empty() && m.type == "var" && m.has_value)
            {
                Inference tmp;   // the literal alone: no names to look up
                tmp.unit_props = inf.unit_props;
                ty             = tmp.type_of(u.sf.text.substr(m.val_b, m.val_e - m.val_b), src);
            }
            if (ty.empty())
                continue;
            inf.unit_props[src][m.name] = ty;
            if (u.unit->singleton)
                inf.global_props[u.unit->orig_type + "." + m.name] = ty;
        }
    }

    for (UnitState& u : states)
        if (u.sf.root)
            for (const QMember& m : u.sf.root->members)
                if (m.kind == QMember::Function)
                    inf.fn_defs[m.name]++;

    // `Global.prop = value` anywhere (`==` is a different token)
    for (UnitState& u : states)
    {
        const std::vector<QTok>& t = u.sf.toks;
        for (size_t i = 0; i + 3 < t.size(); ++i)
            if (t[i].kind == QK::Ident && inf.globals.count(t[i].text) && t[i + 1].kind == QK::Punct && t[i + 1].text == "." &&
                t[i + 2].kind == QK::Ident && t[i + 3].kind == QK::Punct && (t[i + 3].text == "=" || t[i + 3].text == "+=" || t[i + 3].text == "-=") &&
                !(i > 0 && t[i - 1].kind == QK::Punct && t[i - 1].text == "."))
                inf.assigned_globals.insert(t[i].text + "." + t[i + 2].text);
    }

    // StackViews, and the pages that pop a stack they do not declare
    for (UnitState& u : states)
        if (u.sf.root)
            for_each_element(*u.sf.root, [&](QElement& e, QElement*, QMember*) {
                if (e.kind == "StackView")
                {
                    const std::string id = element_id(e);
                    if (!id.empty())
                        inf.stack_ids[id] = u.unit->src;
                }
            });
    for (UnitState& u : states)
    {
        if (!u.sf.root)
            continue;
        const std::vector<QTok>& t = u.sf.toks;
        for (size_t i = 0; i + 4 < t.size(); ++i)
            if (t[i].kind == QK::Ident && inf.stack_ids.count(t[i].text) && inf.stack_ids[t[i].text] != u.unit->src &&
                t[i + 1].kind == QK::Punct && t[i + 1].text == "." && t[i + 2].kind == QK::Ident && t[i + 2].text == "pop" &&
                t[i + 3].kind == QK::Punct && t[i + 3].text == "(" && t[i + 4].kind == QK::Punct && t[i + 4].text == ")")
                inf.poppers[u.unit->src] = t[i].text;
    }

    // pass 2: the calls, with the argument types read through the first pass
    for (UnitState& u : states)
    {
        if (!u.sf.root)
            continue;
        const std::string&       src = u.unit->src;
        const std::vector<QTok>& t   = u.sf.toks;
        for (size_t i = 0; i + 1 < t.size(); ++i)
        {
            if (t[i].kind != QK::Ident || !(t[i + 1].kind == QK::Punct && t[i + 1].text == "("))
                continue;
            // the callee: `Global.fn`, `x.fn` (any receiver), or a bare `fn`
            std::string callee = t[i].text;
            if (i >= 2 && t[i - 1].kind == QK::Punct && t[i - 1].text == "." && t[i - 2].kind == QK::Ident)
                callee = inf.globals.count(t[i - 2].text) ? t[i - 2].text + "." + t[i].text : "*." + t[i].text;
            else if (i >= 1 && t[i - 1].kind == QK::Punct && (t[i - 1].text == "." || t[i - 1].text == "?."))
                callee = "*." + t[i].text;
            else if (i >= 1 && t[i - 1].kind == QK::Ident && (t[i - 1].text == "function" || t[i - 1].text == "signal"))
                continue;   // a declaration
            size_t close = 0;
            const auto args = call_args(t, i + 1, close);
            std::vector<std::string> types;
            for (const auto& a : args)
            {
                const std::string text = u.sf.text.substr(t[a.first].off, t[a.second - 1].end - t[a.first].off);
                types.push_back(inf.type_of(text, src));
            }
            inf.calls[callee].push_back(types);
            if (callee.compare(0, 2, "*.") != 0 && callee.find('.') == std::string::npos)
                inf.calls[callee + "@" + src].push_back(types);   // a bare call is of a function of this file
        }
    }
    return inf;
}

std::string return_type_of(const UnitState& u, const QMember& fn, const Inference& inf)
{
    if (!fn.has_value || !fn.value_is_block)
        return "void";
    const std::vector<QTok>& t = u.sf.toks;
    std::string r;
    bool        first = true, any = false;
    for (size_t i = 0; i < t.size(); ++i)
    {
        if (t[i].off < fn.val_b || t[i].end > fn.val_e)
            continue;
        if (!(t[i].kind == QK::Ident && t[i].text == "return"))
            continue;
        // the expression: to the `;` or the end of the line at depth 0, or the closing `}`
        size_t e = i + 1;
        int    d = 0;
        while (e < t.size() && t[e].off < fn.val_e)
        {
            if (t[e].kind == QK::Punct)
            {
                const std::string& s = t[e].text;
                if (s == "(" || s == "[" || s == "{") ++d;
                else if (s == ")" || s == "]" || s == "}")
                {
                    if (--d < 0)
                        break;
                }
                else if (s == ";" && d == 0)
                    break;
            }
            if (d == 0 && e > i + 1 && t[e].line > t[e - 1].line && t[e].kind == QK::Ident && (t[e].text == "return" || t[e].text == "if" || t[e].text == "else" || t[e].text == "var" || t[e].text == "const" || t[e].text == "let"))
                break;
            ++e;
        }
        if (e == i + 1)
            continue;   // a bare `return`
        any = true;
        const std::string text = u.sf.text.substr(t[i + 1].off, t[e - 1].end - t[i + 1].off);
        const std::string ty   = inf.type_of(text, u.unit->src);
        r                      = first ? ty : join_types(r, ty);
        first                  = false;
    }
    return any ? r : "void";
}

} // namespace qt2dil
