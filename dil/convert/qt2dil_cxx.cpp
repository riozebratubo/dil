// qt2dil - a C++ lexer and a moc-grade surface parser; see qt2dil_cxx.h.
#include "qt2dil_cxx.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>

namespace qt2dil {

//-----------------------------------------------------------------------------
// Lexer
//-----------------------------------------------------------------------------

namespace {

bool id_start(char c)
{
    return std::isalpha((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80;
}

bool id_char(char c)
{
    return id_start(c) || std::isdigit((unsigned char)c);
}

const char* const kOps[] = {
    "<<=", ">>=", "...", "->*", "<=>",
    "::", "->", ".*", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||", "+=", "-=", "*=", "/=",
    "%=", "&=", "|=", "^=", "##",
};

} // namespace

std::vector<CTok> lex_cxx(const std::string& s)
{
    std::vector<CTok> out;
    const size_t      n    = s.size();
    size_t            i    = 0;
    int               line = 1;
    bool              bol  = true;   // only whitespace so far on this line

    const auto push = [&](CK k, size_t b, size_t e, int ln) {
        CTok t;
        t.kind = k;
        t.text = s.substr(b, e - b);
        t.off  = b;
        t.end  = e;
        t.line = ln;
        out.push_back(std::move(t));
    };

    while (i < n)
    {
        const char c = s[i];
        if (c == '\n')
        {
            ++line;
            ++i;
            bol = true;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v')
        {
            ++i;
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '/')
        {
            while (i < n && s[i] != '\n')
            {
                if (s[i] == '\\' && i + 1 < n && s[i + 1] == '\n')
                {
                    ++line;
                    i += 2;
                    continue;
                }
                ++i;
            }
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '*')
        {
            i += 2;
            while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/'))
            {
                if (s[i] == '\n')
                    ++line;
                ++i;
            }
            i = std::min(n, i + 2);
            continue;
        }
        if (c == '#' && bol)
        {
            const size_t b  = i;
            const int    ln = line;
            while (i < n && s[i] != '\n')
            {
                if (s[i] == '\\' && i + 1 < n && (s[i + 1] == '\n' || (s[i + 1] == '\r' && i + 2 < n && s[i + 2] == '\n')))
                {
                    i += (s[i + 1] == '\r') ? 3 : 2;
                    ++line;
                    continue;
                }
                if (s[i] == '/' && i + 1 < n && s[i + 1] == '/')
                    break;
                if (s[i] == '/' && i + 1 < n && s[i + 1] == '*')
                {
                    i += 2;
                    while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/'))
                    {
                        if (s[i] == '\n')
                            ++line;
                        ++i;
                    }
                    i = std::min(n, i + 2);
                    continue;
                }
                ++i;
            }
            size_t e = i;
            while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r'))
                --e;
            push(CK::Preproc, b, e, ln);
            continue;
        }
        bol = false;

        // raw string: R"d( ... )d", also with u8/u/U/L prefixes
        {
            size_t p = i;
            if (s[p] == 'u' && p + 1 < n && s[p + 1] == '8')
                p += 2;
            else if (s[p] == 'u' || s[p] == 'U' || s[p] == 'L')
                ++p;
            if (p < n && s[p] == 'R' && p + 1 < n && s[p + 1] == '"')
            {
                const size_t dstart = p + 2;
                const size_t paren  = s.find('(', dstart);
                if (paren != std::string::npos && paren - dstart <= 16)
                {
                    const std::string close = ")" + s.substr(dstart, paren - dstart) + "\"";
                    const size_t      endp  = s.find(close, paren + 1);
                    const size_t      stop  = endp == std::string::npos ? n : endp + close.size();
                    const int         ln    = line;
                    for (size_t k = i; k < stop; ++k)
                        if (s[k] == '\n')
                            ++line;
                    push(CK::String, i, stop, ln);
                    i = stop;
                    continue;
                }
            }
        }

        const auto literal = [&](size_t tok_begin, size_t quote_at) {
            const char q  = s[quote_at];
            const int  ln = line;
            i             = quote_at + 1;
            while (i < n && s[i] != q)
            {
                if (s[i] == '\\' && i + 1 < n)
                {
                    if (s[i + 1] == '\n')
                        ++line;
                    i += 2;
                    continue;
                }
                if (s[i] == '\n')
                    break;   // an unterminated literal: stop at the line end
                ++i;
            }
            if (i < n && s[i] == q)
                ++i;
            push(q == '"' ? CK::String : CK::Char, tok_begin, i, ln);
        };

        if (id_start(c))
        {
            const size_t b = i;
            while (i < n && id_char(s[i]))
                ++i;
            const std::string w = s.substr(b, i - b);
            if (i < n && (s[i] == '"' || s[i] == '\'') && (w == "u8" || w == "u" || w == "U" || w == "L"))
                literal(b, i);   // an encoding prefix: part of the literal
            else
                push(CK::Ident, b, i, line);
            continue;
        }

        if (std::isdigit((unsigned char)c) || (c == '.' && i + 1 < n && std::isdigit((unsigned char)s[i + 1])))
        {
            const size_t b = i;
            ++i;
            while (i < n && (std::isalnum((unsigned char)s[i]) || s[i] == '.' || s[i] == '_' || s[i] == '\'' ||
                             ((s[i] == '+' || s[i] == '-') && (s[i - 1] == 'e' || s[i - 1] == 'E' || s[i - 1] == 'p' || s[i - 1] == 'P'))))
                ++i;
            push(CK::Number, b, i, line);
            continue;
        }

        if (c == '"' || c == '\'')
        {
            literal(i, i);
            continue;
        }

        {
            bool matched = false;
            for (const char* op : kOps)
            {
                const size_t l = std::strlen(op);
                if (s.compare(i, l, op) == 0)
                {
                    push(CK::Punct, i, i + l, line);
                    i += l;
                    matched = true;
                    break;
                }
            }
            if (matched)
                continue;
        }
        push(CK::Punct, i, i + 1, line);
        ++i;
    }
    CTok e;
    e.kind = CK::End;
    e.off = e.end = n;
    e.line = line;
    out.push_back(e);
    return out;
}

bool CClass::derives_from(const std::string& base) const
{
    for (const std::string& b : bases)
        if (b == base || ends_with(b, "::" + base))
            return true;
    return false;
}

//-----------------------------------------------------------------------------
// Surface parser
//-----------------------------------------------------------------------------

namespace {

struct Parser
{
    const std::string&       src;
    std::vector<CTok>        t;
    CFileSurface&            out;
    std::vector<std::string> ns;

    Parser(const std::string& s, CFileSurface& o) : src(s), t(lex_cxx(s)), out(o) {}

    const CTok& at(size_t i) const { return t[std::min(i, t.size() - 1)]; }
    bool        is(size_t i, const char* p) const { return at(i).kind != CK::String && at(i).text == p; }
    bool        ident(size_t i) const { return at(i).kind == CK::Ident; }

    // Index just past the group opened at `i` (which is `(`, `[`, `{` or `<` for templates).
    size_t skip_group(size_t i) const
    {
        const std::string open  = at(i).text;
        const std::string close = open == "(" ? ")" : open == "[" ? "]" : open == "{" ? "}" : ">";
        int               depth = 0;
        for (size_t k = i; k < t.size(); ++k)
        {
            if (at(k).kind == CK::End)
                return k;
            if (at(k).kind != CK::Punct)
                continue;
            if (at(k).text == open)
                ++depth;
            else if (at(k).text == close)
            {
                if (--depth == 0)
                    return k + 1;
            }
            else if (open == "<" && at(k).text == ">>" && depth >= 2)
                depth -= 2;   // `>>` closes two template levels
            if (open == "<" && depth == 0)
                return k + 1;
        }
        return t.size() - 1;
    }

    std::string text(size_t b, size_t e) const
    {
        // tokens [b, e) re-joined with single spaces where the source had a gap
        std::string o;
        for (size_t k = b; k < e && k < t.size(); ++k)
        {
            if (!o.empty() && at(k - 1).end != at(k).off)
                o += ' ';
            o += at(k).text;
        }
        return o;
    }

    //--- file level -----------------------------------------------------------

    void run()
    {
        size_t i = 0;
        while (at(i).kind != CK::End)
        {
            const CTok& k = at(i);
            if (k.kind == CK::Preproc)
            {
                if (starts_with(k.text, "#include") || starts_with(k.text, "# include"))
                {
                    const size_t q = k.text.find_first_of("<\"");
                    if (q != std::string::npos)
                    {
                        const char   close = k.text[q] == '<' ? '>' : '"';
                        const size_t e     = k.text.find(close, q + 1);
                        if (e != std::string::npos)
                            out.includes.push_back(k.text.substr(q, e - q + 1));
                    }
                }
                ++i;
                continue;
            }
            if (k.kind == CK::Ident && k.text == "namespace")
            {
                size_t j = i + 1;
                std::vector<std::string> names;
                while (ident(j) || is(j, "::"))
                {
                    if (ident(j))
                        names.push_back(at(j).text);
                    ++j;
                }
                if (is(j, "{"))
                {
                    // enter: the namespace's body is parsed inline, and its `}` closes it
                    for (const std::string& nm : names)
                        ns.push_back(nm);
                    ns_depth.push_back((int)names.size());
                    ++i;
                    i = j + 1;
                    continue;
                }
                i = j;
                continue;
            }
            if (k.kind == CK::Punct && k.text == "}" && !ns_depth.empty())
            {
                for (int c = 0; c < ns_depth.back(); ++c)
                    if (!ns.empty())
                        ns.pop_back();
                ns_depth.pop_back();
                ++i;
                continue;
            }
            if (k.kind == CK::Ident && k.text == "extern" && at(i + 1).kind == CK::String && is(i + 2, "{"))
            {
                ns_depth.push_back(0);
                i += 3;
                continue;
            }
            if (k.kind == CK::Ident && k.text == "template" && is(i + 1, "<"))
            {
                // templates: skipped whole (surface is for QObject/gadget classes)
                size_t j = skip_group(i + 1);
                // the declaration up to its body or `;`
                while (at(j).kind != CK::End && !is(j, ";") && !is(j, "{"))
                {
                    if (is(j, "("))
                        j = skip_group(j);
                    else
                        ++j;
                }
                if (is(j, "{"))
                    j = skip_group(j);
                if (is(j, ";"))
                    ++j;
                i = j;
                continue;
            }
            if (k.kind == CK::Ident && (k.text == "class" || k.text == "struct") && !is_enum_class_prefix(i))
            {
                size_t next = parse_class(i, "");
                if (next > i)
                {
                    i = next;
                    continue;
                }
            }
            if (k.kind == CK::Ident && k.text == "enum")
            {
                CEnum e;
                size_t next = parse_enum(i, e);
                file_enums_.push_back(e);
                i = next;
                continue;
            }
            if (k.kind == CK::Ident)
            {
                const size_t next = scan_registration(i);
                if (next > i)
                {
                    i = next;
                    continue;
                }
            }
            if (k.kind == CK::Punct && k.text == "{")
            {
                // a function body or initializer at namespace level: scan inside it for
                // registrations, class declarations inside functions are not surfaces
                const size_t e = skip_group(i);
                scan_range_for_registrations(i + 1, e - 1);
                i = e;
                continue;
            }
            ++i;
        }
    }

    std::vector<int>   ns_depth;
    std::vector<CEnum> file_enums_;

    bool is_enum_class_prefix(size_t i) const
    {
        return i > 0 && ident(i - 1) && at(i - 1).text == "enum";
    }

    void scan_range_for_registrations(size_t b, size_t e)
    {
        size_t i = b;
        while (i < e)
        {
            if (ident(i))
            {
                const size_t next = scan_registration(i);
                if (next > i)
                {
                    i = next;
                    continue;
                }
            }
            ++i;
        }
    }

    // A registration call starting at the identifier at `i`; the index past it, or `i`.
    size_t scan_registration(size_t i)
    {
        const std::string& nm = at(i).text;
        const bool is_reg = starts_with(nm, "qmlRegister") || nm == "qRegisterMetaType" ||
                            nm == "setContextProperty" || nm == "addImportPath" || nm == "loadFromModule" ||
                            nm == "addApplicationFont";
        if (!is_reg)
            return i;
        size_t j = i + 1;
        std::string tmpl;
        if (is(j, "<"))
        {
            const size_t e = skip_group(j);
            tmpl           = text(j + 1, e - 1);
            j              = e;
        }
        if (!is(j, "("))
            return i;
        const size_t e = skip_group(j);
        // arguments split at depth-1 commas
        std::vector<std::string> a;
        {
            size_t b = j + 1;
            int    d = 0;
            for (size_t k = j + 1; k + 1 <= e; ++k)
            {
                if (k == e - 1 || (d == 0 && is(k, ",")))
                {
                    a.push_back(text(b, k));
                    b = k + 1;
                    continue;
                }
                if (is(k, "(") || is(k, "[") || is(k, "{"))
                    ++d;
                else if (is(k, ")") || is(k, "]") || is(k, "}"))
                    --d;
            }
        }
        const auto unq = [](std::string s) {
            s = trim(s);
            if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
                return s.substr(1, s.size() - 2);
            return s;
        };
        CRegistration r;
        r.file = out.file;
        r.line = at(i).line;
        r.cls  = trim(tmpl);
        if (nm == "setContextProperty")
        {
            r.kind     = "context";
            r.qml_name = a.size() > 0 ? unq(a[0]) : "";
            r.expr     = a.size() > 1 ? a[1] : "";
        }
        else if (nm == "qmlRegisterType" || nm == "qmlRegisterAnonymousType")
        {
            r.kind = "type";
            if (a.size() >= 4)
            {
                r.uri      = unq(a[0]);
                r.qml_name = unq(a[3]);
            }
            else if (a.size() >= 1 && nm == "qmlRegisterType")
                r.expr = a[0];   // a url form
        }
        else if (nm == "qmlRegisterSingletonType" || nm == "qmlRegisterSingletonInstance")
        {
            r.kind = "singleton";
            if (a.size() >= 4)
            {
                r.uri      = unq(a[0]);
                r.qml_name = unq(a[3]);
            }
            if (a.size() > 4)
                r.expr = a[4];
        }
        else if (nm == "qmlRegisterUncreatableType")
        {
            r.kind = "uncreatable";
            if (a.size() >= 4)
            {
                r.uri      = unq(a[0]);
                r.qml_name = unq(a[3]);
            }
        }
        else if (nm == "qRegisterMetaType")
            r.kind = "metatype";
        else if (nm == "loadFromModule")
        {
            r.kind     = "qmlengine";
            r.uri      = a.size() > 0 ? unq(a[0]) : "";
            r.qml_name = a.size() > 1 ? unq(a[1]) : "";
        }
        else
            return e;   // addImportPath / addApplicationFont / qmlRegisterModule: the project reader's
        out.registrations.push_back(r);
        return e;
    }

    //--- enums ----------------------------------------------------------------

    size_t parse_enum(size_t i, CEnum& e)
    {
        e.line = at(i).line;
        size_t j = i + 1;
        if (ident(j) && (at(j).text == "class" || at(j).text == "struct"))
        {
            e.is_class = true;
            ++j;
        }
        if (ident(j) && !is(j, ":"))
        {
            e.name = at(j).text;
            ++j;
        }
        if (is(j, ":"))
        {
            ++j;
            while (!is(j, "{") && !is(j, ";") && at(j).kind != CK::End)
                ++j;
        }
        if (!is(j, "{"))
        {
            while (!is(j, ";") && at(j).kind != CK::End)
                ++j;
            return j + 1;
        }
        const size_t close = skip_group(j) - 1;
        size_t       b     = j + 1;
        int          d     = 0;
        for (size_t k = j + 1; k <= close; ++k)
        {
            if (k == close || (d == 0 && is(k, ",")))
            {
                if (k > b)
                {
                    const std::string nm = at(b).text;
                    std::string       val;
                    if (is(b + 1, "="))
                        val = text(b + 2, k);
                    e.values.push_back({ nm, val });
                }
                b = k + 1;
                continue;
            }
            if (is(k, "(") || is(k, "{") || is(k, "["))
                ++d;
            else if (is(k, ")") || is(k, "}") || is(k, "]"))
                --d;
        }
        size_t k = close + 1;
        while (!is(k, ";") && at(k).kind != CK::End && !is(k, "}"))
            ++k;
        return is(k, ";") ? k + 1 : k;
    }

    //--- classes --------------------------------------------------------------

    // Parses `class|struct Name [final] [: bases] { body }`. Returns the index past the
    // declaration, or `i` when this is not one (a forward declaration, an elaborated type).
    size_t parse_class(size_t i, const std::string& outer)
    {
        const bool is_struct = at(i).text == "struct";
        size_t     j         = i + 1;
        // attributes / export macros: QT_DEPRECATED, Q_DECL_EXPORT, [[...]]
        while (ident(j) && at(j + 1).kind == CK::Ident && at(j + 1).text != "final" && !is(j + 1, ":") &&
               at(j + 2).kind != CK::End && !is(j + 1, "{"))
            ++j;
        if (is(j, "[") && is(j + 1, "["))
        {
            while (!(is(j, "]") && is(j + 1, "]")) && at(j).kind != CK::End)
                ++j;
            j += 2;
        }
        if (!ident(j))
            return i;
        CClass c;
        c.is_struct = is_struct;
        c.name      = at(j).text;
        c.file      = out.file;
        c.line      = at(i).line;
        c.head_b    = at(i).off;
        ++j;
        if (ident(j) && at(j).text == "final")
            ++j;
        if (is(j, ":"))
        {
            c.bases_b = at(j).off;
            ++j;
            std::string cur;
            int         d = 0;
            while (at(j).kind != CK::End && !(d == 0 && is(j, "{")) && !is(j, ";"))
            {
                if (is(j, "<"))
                    ++d;
                else if (is(j, ">"))
                    --d;
                if (d == 0 && is(j, ","))
                {
                    if (!cur.empty())
                        c.bases.push_back(cur);
                    cur.clear();
                }
                else if (!(ident(j) && (at(j).text == "public" || at(j).text == "protected" ||
                                         at(j).text == "private" || at(j).text == "virtual")))
                    cur += at(j).text;
                ++j;
            }
            if (!cur.empty())
                c.bases.push_back(cur);
            c.bases_e = at(j - 1).end;
        }
        if (!is(j, "{"))
            return i;   // a forward declaration or `struct X x;`
        std::string nsq;
        for (const std::string& n2 : ns)
            nsq += (nsq.empty() ? "" : "::") + n2;
        c.ns        = nsq;
        const std::string within = outer.empty() ? c.name : outer + "::" + c.name;
        c.qualified = nsq.empty() ? within : nsq + "::" + within;
        c.body_b    = at(j).off;
        const size_t close = skip_group(j) - 1;
        c.body_e    = at(close).off;
        parse_body(c, j + 1, close);
        out.classes.push_back(std::move(c));
        size_t k = close + 1;
        // `} instance;` or `};`
        while (at(k).kind != CK::End && !is(k, ";") && !is(k, "}") && !(ident(k) && (at(k).text == "class" || at(k).text == "struct")))
        {
            if (is(k, "{") )
                break;
            ++k;
        }
        return is(k, ";") ? k + 1 : k;
    }

    static std::string strip_attr(const std::string& s)
    {
        return s;
    }

    void parse_body(CClass& c, size_t b, size_t e)
    {
        Access access  = c.is_struct ? Access::Public : Access::Private;
        bool   signals = false;
        bool   slots   = false;
        bool   invokable = false;
        size_t i = b;
        const std::string within = c.qualified.empty() ? c.name : c.qualified;
        while (i < e)
        {
            const CTok& k = at(i);
            if (k.kind == CK::Preproc)
            {
                ++i;
                continue;
            }
            if (k.kind == CK::Ident)
            {
                const std::string& w = k.text;
                // access specifiers and moc sections
                if ((w == "public" || w == "protected" || w == "private") && (is(i + 1, ":") || (ident(i + 1) && (at(i + 1).text == "slots" || at(i + 1).text == "Q_SLOTS") && is(i + 2, ":"))))
                {
                    access  = w == "public" ? Access::Public : w == "protected" ? Access::Protected : Access::Private;
                    slots   = !is(i + 1, ":");
                    signals = false;
                    i += slots ? 3 : 2;
                    continue;
                }
                if ((w == "signals" || w == "Q_SIGNALS") && is(i + 1, ":"))
                {
                    signals = true;
                    slots   = false;
                    access  = Access::Public;
                    i += 2;
                    continue;
                }
                if ((w == "slots" || w == "Q_SLOTS") && is(i + 1, ":"))
                {
                    slots   = true;
                    signals = false;
                    i += 2;
                    continue;
                }
                if (w == "Q_OBJECT") { c.q_object = true; ++i; continue; }
                if (w == "Q_GADGET") { c.q_gadget = true; ++i; continue; }
                if (w == "Q_NAMESPACE" || w == "Q_DISABLE_COPY" || w == "Q_DISABLE_COPY_MOVE" ||
                    w == "Q_DECLARE_PUBLIC" || w == "Q_DECLARE_PRIVATE" || w == "Q_UNUSED")
                {
                    ++i;
                    if (is(i, "("))
                        i = skip_group(i);
                    if (is(i, ";"))
                        ++i;
                    continue;
                }
                if (w == "QML_ELEMENT") { c.qml_element = true; ++i; continue; }
                if (w == "QML_SINGLETON") { c.qml_singleton = true; ++i; continue; }
                if (w == "QML_ANONYMOUS" || w == "QML_UNCREATABLE" || w == "QML_ADDED_IN_VERSION" ||
                    w == "QML_ADDED_IN_MINOR_VERSION" || w == "QML_EXTENDED" || w == "QML_FOREIGN" ||
                    w == "QML_INTERFACE" || w == "QML_ATTACHED" || w == "QML_VALUE_TYPE")
                {
                    ++i;
                    if (is(i, "("))
                        i = skip_group(i);
                    continue;
                }
                if (w == "QML_NAMED_ELEMENT" && is(i + 1, "("))
                {
                    c.qml_element = true;
                    c.qml_name    = text(i + 2, skip_group(i + 1) - 1);
                    i             = skip_group(i + 1);
                    continue;
                }
                if (w == "Q_INVOKABLE") { invokable = true; ++i; continue; }
                if (w == "Q_PROPERTY" && is(i + 1, "("))
                {
                    const size_t ge = skip_group(i + 1);
                    parse_property(c, i + 2, ge - 1, at(i).line);
                    i = ge;
                    if (is(i, ";"))
                        ++i;
                    continue;
                }
                if ((w == "Q_ENUM" || w == "Q_ENUM_NS" || w == "Q_FLAG" || w == "Q_FLAG_NS") && is(i + 1, "("))
                {
                    const size_t ge = skip_group(i + 1);
                    for (size_t q = i + 2; q < ge - 1; ++q)
                        if (ident(q))
                            for (CEnum& en : c.enums)
                                if (en.name == at(q).text)
                                    en.exported = true;
                    i = ge;
                    if (is(i, ";"))
                        ++i;
                    continue;
                }
                if (w == "Q_DECLARE_FLAGS" || w == "Q_INTERFACES" || w == "Q_CLASSINFO" || w == "Q_PRIVATE_SLOT" ||
                    w == "Q_DECLARE_OPERATORS_FOR_FLAGS" || w == "static_assert" || w == "Q_PRIVATE_PROPERTY" ||
                    w == "Q_SIGNAL" || w == "Q_SLOT")
                {
                    // Q_SIGNAL / Q_SLOT prefix a declaration: handled below as flags
                    if (w == "Q_SIGNAL") { signals = true; ++i; continue; }
                    if (w == "Q_SLOT") { slots = true; ++i; continue; }
                    ++i;
                    if (is(i, "("))
                        i = skip_group(i);
                    if (is(i, ";"))
                        ++i;
                    continue;
                }
                if (w == "friend" || w == "using" || w == "typedef")
                {
                    while (i < e && !is(i, ";"))
                    {
                        if (is(i, "{") || is(i, "("))
                            i = skip_group(i);
                        else
                            ++i;
                    }
                    ++i;
                    continue;
                }
                if (w == "enum")
                {
                    CEnum en;
                    i = parse_enum(i, en);
                    c.enums.push_back(en);
                    continue;
                }
                if ((w == "class" || w == "struct") && !is_enum_class_prefix(i))
                {
                    const size_t before = out.classes.size();
                    const size_t next   = parse_class(i, c.name);
                    if (next > i)
                    {
                        (void)before;
                        i = next;
                        continue;
                    }
                }
                if (w == "template" && is(i + 1, "<"))
                {
                    size_t j = skip_group(i + 1);
                    while (j < e && !is(j, ";") && !is(j, "{"))
                        j = is(j, "(") ? skip_group(j) : j + 1;
                    if (is(j, "{"))
                        j = skip_group(j);
                    if (is(j, ";"))
                        ++j;
                    i = j;
                    continue;
                }
            }
            if (k.kind == CK::Punct && (k.text == ";" || k.text == "}"))
            {
                ++i;
                continue;
            }
            // A member declaration: field or method, up to `;` or a function body.
            size_t j       = i;
            int    pd      = 0;       // paren depth
            size_t first_paren = std::string::npos;
            size_t params_end  = std::string::npos;
            bool   in_init  = false;   // ctor initializer list
            size_t body_b = 0, body_e = 0;
            bool   has_body = false;
            while (j < e)
            {
                const CTok& x = at(j);
                if (x.kind == CK::Punct)
                {
                    if (x.text == "(")
                    {
                        if (first_paren == std::string::npos)
                            first_paren = j;
                        const size_t g = skip_group(j);
                        if (params_end == std::string::npos && first_paren == j)
                            params_end = g - 1;
                        j = g;
                        continue;
                    }
                    if (x.text == "[" )
                    {
                        // attributes [[...]] or array bounds
                        j = skip_group(j);
                        continue;
                    }
                    if (x.text == ":" && params_end != std::string::npos && j > params_end && !in_init)
                        in_init = true;
                    if (x.text == ";")
                        break;
                    if (x.text == "{")
                    {
                        const bool after_paren_or_qual =
                            j > 0 && (is(j - 1, ")") || (ident(j - 1) && (at(j - 1).text == "const" || at(j - 1).text == "override" || at(j - 1).text == "final" || at(j - 1).text == "noexcept")));
                        const bool trailing_ret = params_end != std::string::npos && j > params_end &&
                                                  [&]() { for (size_t q = params_end; q < j; ++q) if (is(q, "->")) return true; return false; }();
                        if (first_paren != std::string::npos && (after_paren_or_qual || trailing_ret) && !(in_init && ident(j - 1) && !after_paren_or_qual))
                        {
                            has_body = true;
                            body_b   = at(j).off;
                            const size_t g = skip_group(j);
                            body_e   = at(g - 1).off + 1;
                            j        = g;
                            break;
                        }
                        // an initializer: `int x{0};` `a_{b}` in a ctor init list
                        j = skip_group(j);
                        if (!in_init && first_paren == std::string::npos)
                        {
                            // `T x{...};` continues to the `;`
                        }
                        continue;
                    }
                }
                (void)pd;
                ++j;
            }
            const size_t decl_end = j;   // at `;` or past the body
            if (first_paren == std::string::npos)
            {
                // a field
                size_t last_ident = std::string::npos;
                size_t cut        = decl_end;
                for (size_t q = i; q < decl_end; ++q)
                {
                    if (is(q, "=") || is(q, "{") || is(q, ",") || is(q, "["))
                    {
                        cut = q;
                        break;
                    }
                }
                for (size_t q = i; q < cut; ++q)
                    if (ident(q))
                        last_ident = q;
                if (last_ident != std::string::npos && last_ident > i)
                {
                    CField f;
                    f.name   = at(last_ident).text;
                    f.type   = text(i, last_ident);
                    f.access = access;
                    f.line   = at(i).line;
                    f.decl_b = at(i).off;
                    f.decl_e = at(std::min(decl_end, t.size() - 1)).end;
                    // drop storage specifiers
                    for (const char* sp : { "static ", "const ", "mutable ", "constexpr ", "inline " })
                        if (starts_with(f.type, sp) && std::string(sp) != "const ")
                            f.type = f.type.substr(std::strlen(sp));
                    if (!f.type.empty() && f.type != "return")
                        c.fields.push_back(f);
                }
            }
            else
            {
                CMethod m;
                m.access    = access;
                m.is_signal = signals;
                m.is_slot   = slots;
                m.invokable = invokable;
                m.line      = at(i).line;
                m.has_body  = has_body;
                m.body_b    = body_b;
                m.body_e    = body_e;
                m.decl_b    = at(i).off;
                m.decl_e    = has_body ? body_e : at(std::min(decl_end, t.size() - 1)).end;
                // name: the identifier before `(`; `operator X` is one name
                size_t np = first_paren;
                std::string name;
                size_t      name_tok = first_paren;
                if (np > i)
                {
                    size_t q = np - 1;
                    if (!ident(q))
                    {
                        // operator==, operator[], operator()
                        size_t r = q;
                        while (r > i && !(ident(r) && at(r).text == "operator"))
                            --r;
                        if (ident(r) && at(r).text == "operator")
                        {
                            name     = "operator" + text(r + 1, np);
                            name_tok = r;
                        }
                    }
                    else
                    {
                        name     = at(q).text;
                        name_tok = q;
                        if (q > i && is(q - 1, "~"))
                        {
                            name     = "~" + name;
                            name_tok = q - 1;
                            m.is_dtor = true;
                        }
                    }
                }
                if (name.empty())
                {
                    i = decl_end + 1;
                    invokable = false;
                    continue;
                }
                m.name = name;
                // return type = tokens before the name, minus specifiers
                {
                    std::string rt;
                    for (size_t q = i; q < name_tok; ++q)
                    {
                        const std::string& w = at(q).text;
                        if (ident(q) && (w == "virtual")) { m.is_virtual = true; continue; }
                        if (ident(q) && (w == "static")) { m.is_static = true; continue; }
                        if (ident(q) && (w == "explicit" || w == "inline" || w == "constexpr" || w == "friend" ||
                                         w == "Q_INVOKABLE" || w == "Q_SIGNAL" || w == "Q_SLOT" || w == "Q_DECL_EXPORT" || w == "Q_REQUIRED_RESULT"))
                            continue;
                        if (is(q, "[") ) { q = skip_group(q) - 1; continue; }
                        if (!rt.empty() && at(q - 1).end != at(q).off)
                            rt += ' ';
                        rt += w;
                    }
                    m.ret = trim(rt);
                    if (m.ret.empty() && !m.is_dtor)
                        m.is_ctor = true;
                    if (m.name == c.name)
                        m.is_ctor = true;
                }
                // parameters
                if (params_end != std::string::npos && params_end > first_paren + 1)
                {
                    size_t pb = first_paren + 1;
                    int    d  = 0;
                    for (size_t q = first_paren + 1; q <= params_end; ++q)
                    {
                        if (q == params_end || (d == 0 && is(q, ",") ))
                        {
                            if (q > pb)
                            {
                                CParam p;
                                size_t eq = q;
                                for (size_t r = pb; r < q; ++r)
                                    if (is(r, "=") ) { eq = r; break; }
                                if (eq < q)
                                    p.def = text(eq + 1, q);
                                // name = the last identifier before `=`, when more than one token
                                size_t nm = std::string::npos;
                                for (size_t r = pb; r < eq; ++r)
                                    if (ident(r))
                                        nm = r;
                                const bool named = nm != std::string::npos && nm > pb && !is(eq - 1 > pb ? eq - 1 : pb, ">") &&
                                                   !is(eq - 1, "*") && !is(eq - 1, "&") && at(nm).text != "const" && at(nm).text != "int" ;
                                if (named && nm == eq - 1)
                                {
                                    p.name = at(nm).text;
                                    p.type = text(pb, nm);
                                }
                                else
                                    p.type = text(pb, eq);
                                if (p.type != "void" || !p.name.empty())
                                    m.params.push_back(p);
                            }
                            pb = q + 1;
                            continue;
                        }
                        if (is(q, "(") || is(q, "[") || is(q, "{") || is(q, "<"))
                            ++d;
                        else if (is(q, ")") || is(q, "]") || is(q, "}") || is(q, ">"))
                            --d;
                    }
                }
                // qualifiers after the parameter list
                for (size_t q = params_end + 1; q < decl_end && q < e; ++q)
                {
                    if (ident(q) && at(q).text == "const") m.is_const = true;
                    if (ident(q) && at(q).text == "override") m.is_override = true;
                    if (ident(q) && at(q).text == "virtual") m.is_virtual = true;
                    if (is(q, ":") || is(q, "{") )
                        break;
                }
                if (!m.is_ctor && !m.is_dtor && m.name != "operator=" )
                    c.methods.push_back(m);
                else if (m.is_ctor)
                    c.methods.push_back(m);
            }
            invokable = false;
            i = is(decl_end, ";") ? decl_end + 1 : decl_end;
            if (i <= b && decl_end <= i)
                ++i;
        }
        (void)within;
    }

    void parse_property(CClass& c, size_t b, size_t e, int line)
    {
        static const std::set<std::string> kw = { "READ", "WRITE", "MEMBER", "RESET", "NOTIFY", "REVISION",
                                                  "DESIGNABLE", "SCRIPTABLE", "STORED", "USER", "CONSTANT",
                                                  "FINAL", "REQUIRED", "BINDABLE" };
        size_t first_kw = e;
        for (size_t k = b; k < e; ++k)
            if (ident(k) && kw.count(at(k).text))
            {
                first_kw = k;
                break;
            }
        if (first_kw <= b + 1)
            return;
        CProperty p;
        p.line = line;
        p.name = at(first_kw - 1).text;
        p.type = text(b, first_kw - 1);
        for (size_t k = first_kw; k < e; ++k)
        {
            if (!ident(k))
                continue;
            const std::string& w = at(k).text;
            const auto val = [&]() { return (k + 1 < e && ident(k + 1)) ? at(k + 1).text : std::string(); };
            if (w == "READ") p.read = val();
            else if (w == "WRITE") p.write = val();
            else if (w == "NOTIFY") p.notify = val();
            else if (w == "RESET") p.reset = val();
            else if (w == "MEMBER") p.member = val();
            else if (w == "BINDABLE") { p.bindable = true; }
            else if (w == "CONSTANT") p.constant = true;
            else if (w == "FINAL") p.final = true;
            else if (w == "REQUIRED") p.required = true;
        }
        c.props.push_back(p);
    }
};

} // namespace

CFileSurface parse_surface(const std::string& src, const std::string& rel_path)
{
    CFileSurface out;
    out.file = rel_path;
    Parser p(src, out);
    p.run();
    out.enums = p.file_enums_;
    // balanced braces: a file this parser lost its place in is reported, not trusted
    {
        long depth = 0;
        for (const CTok& x : p.t)
            if (x.kind == CK::Punct)
                depth += x.text == "{" ? 1 : (x.text == "}" ? -1 : 0);
        if (depth != 0)
        {
            out.ok    = false;
            out.error = "unbalanced braces (" + std::to_string(depth) + ")";
        }
    }
    return out;
}

} // namespace qt2dil
