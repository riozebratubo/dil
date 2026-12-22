// qt2dil - the QML tokenizer and structural scanner; see qt2dil_scan.h.
#include "qt2dil_scan.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>

namespace qt2dil {

namespace {

bool id_start(char c)
{
    return std::isalpha((unsigned char)c) || c == '_' || c == '$' || (unsigned char)c >= 0x80;
}

bool id_char(char c)
{
    return id_start(c) || std::isdigit((unsigned char)c);
}

const char* const kOps[] = {
    ">>>=", "===", "!==", "**=", "<<=", ">>=", ">>>", "...", "&&=", "||=", "??=",
    "==", "!=", "<=", ">=", "&&", "||", "??", "?.", "=>", "++", "--", "+=", "-=", "*=", "/=", "%=",
    "&=", "|=", "^=", "<<", ">>", "**",
};

bool regex_may_start(const std::vector<QTok>& out)
{
    if (out.empty())
        return true;
    const QTok& p = out.back();
    if (p.kind == QK::Number || p.kind == QK::String || p.kind == QK::Template || p.kind == QK::Regex)
        return false;
    if (p.kind == QK::Ident)
    {
        static const std::set<std::string> kw = { "return", "typeof", "case", "in", "of", "delete", "void",
                                                  "throw", "new", "else", "do", "instanceof" };
        return kw.count(p.text) != 0;
    }
    return !(p.text == ")" || p.text == "]" || p.text == "}");
}

} // namespace

std::vector<QTok> lex_qml(const std::string& s)
{
    std::vector<QTok> out;
    const size_t      n    = s.size();
    size_t            i    = 0;
    int               line = 1;
    size_t            line_start = 0;

    const auto push = [&](QK k, size_t b, size_t e, int ln, size_t ls) {
        QTok t;
        t.kind = k;
        t.text = s.substr(b, e - b);
        t.off  = b;
        t.end  = e;
        t.line = ln;
        t.col  = (int)(b - ls) + 1;
        out.push_back(std::move(t));
    };

    while (i < n)
    {
        const char c = s[i];
        if (c == '\n')
        {
            ++line;
            ++i;
            line_start = i;
            continue;
        }
        if (std::isspace((unsigned char)c))
        {
            ++i;
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '/')
        {
            while (i < n && s[i] != '\n')
                ++i;
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '*')
        {
            i += 2;
            while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/'))
            {
                if (s[i] == '\n')
                {
                    ++line;
                    line_start = i + 1;
                }
                ++i;
            }
            i = std::min(n, i + 2);
            continue;
        }
        const int    ln = line;
        const size_t ls = line_start;
        if (id_start(c))
        {
            const size_t b = i;
            while (i < n && id_char(s[i]))
                ++i;
            push(QK::Ident, b, i, ln, ls);
            continue;
        }
        if (std::isdigit((unsigned char)c) || (c == '.' && i + 1 < n && std::isdigit((unsigned char)s[i + 1])))
        {
            const size_t b = i;
            ++i;
            if (c == '0' && i < n && (s[i] == 'x' || s[i] == 'X' || s[i] == 'b' || s[i] == 'B' || s[i] == 'o' || s[i] == 'O'))
            {
                ++i;
                while (i < n && std::isxdigit((unsigned char)s[i]))
                    ++i;
            }
            else
            {
                while (i < n && (std::isdigit((unsigned char)s[i]) || s[i] == '.' || s[i] == '_'))
                {
                    // `1..toString` is not a thing; a '.' followed by a non-digit ends the number unless it is the last
                    if (s[i] == '.' && !(i + 1 < n && std::isdigit((unsigned char)s[i + 1])))
                        break;
                    ++i;
                }
                if (i < n && (s[i] == 'e' || s[i] == 'E'))
                {
                    size_t k = i + 1;
                    if (k < n && (s[k] == '+' || s[k] == '-'))
                        ++k;
                    if (k < n && std::isdigit((unsigned char)s[k]))
                    {
                        i = k;
                        while (i < n && std::isdigit((unsigned char)s[i]))
                            ++i;
                    }
                }
            }
            push(QK::Number, b, i, ln, ls);
            continue;
        }
        if (c == '"' || c == '\'')
        {
            const size_t b = i;
            ++i;
            while (i < n && s[i] != c)
            {
                if (s[i] == '\\' && i + 1 < n)
                {
                    if (s[i + 1] == '\n')
                    {
                        ++line;
                        line_start = i + 2;
                    }
                    i += 2;
                    continue;
                }
                if (s[i] == '\n')
                    break;
                ++i;
            }
            if (i < n && s[i] == c)
                ++i;
            push(QK::String, b, i, ln, ls);
            continue;
        }
        if (c == '`')
        {
            const size_t b = i;
            ++i;
            int depth = 0;
            while (i < n)
            {
                if (s[i] == '\\' && i + 1 < n)
                {
                    i += 2;
                    continue;
                }
                if (s[i] == '\n')
                {
                    ++line;
                    line_start = i + 1;
                }
                if (depth == 0 && s[i] == '`')
                {
                    ++i;
                    break;
                }
                if (s[i] == '$' && i + 1 < n && s[i + 1] == '{')
                {
                    ++depth;
                    i += 2;
                    continue;
                }
                if (depth > 0 && s[i] == '{')
                    ++depth;
                else if (depth > 0 && s[i] == '}')
                    --depth;
                ++i;
            }
            push(QK::Template, b, i, ln, ls);
            continue;
        }
        if (c == '/' && regex_may_start(out))
        {
            // a regular expression literal
            const size_t b = i;
            ++i;
            bool in_class = false;
            while (i < n && s[i] != '\n')
            {
                if (s[i] == '\\' && i + 1 < n)
                {
                    i += 2;
                    continue;
                }
                if (s[i] == '[')
                    in_class = true;
                else if (s[i] == ']')
                    in_class = false;
                else if (s[i] == '/' && !in_class)
                    break;
                ++i;
            }
            if (i < n && s[i] == '/')
            {
                ++i;
                while (i < n && std::isalpha((unsigned char)s[i]))
                    ++i;
                push(QK::Regex, b, i, ln, ls);
                continue;
            }
            i = b;   // not a regex after all
        }
        {
            bool matched = false;
            for (const char* op : kOps)
            {
                const size_t l = std::strlen(op);
                if (s.compare(i, l, op) == 0)
                {
                    // `?.` followed by a digit is `? .5`
                    if (std::strcmp(op, "?.") == 0 && i + 2 < n && std::isdigit((unsigned char)s[i + 2]))
                        continue;
                    push(QK::Punct, i, i + l, ln, ls);
                    i += l;
                    matched = true;
                    break;
                }
            }
            if (matched)
                continue;
        }
        push(QK::Punct, i, i + 1, ln, ls);
        ++i;
    }
    QTok e;
    e.kind = QK::End;
    e.off = e.end = n;
    e.line        = line;
    out.push_back(e);
    return out;
}

std::string QElement::id() const
{
    return "";   // filled by callers that hold the text; see element_id() in qt2dil_qml.cpp
}

//-----------------------------------------------------------------------------
// Structure
//-----------------------------------------------------------------------------

namespace {

struct Scanner
{
    const std::string&  s;
    std::vector<QTok>&  t;
    std::string         error;
    int                 error_line = 0;
    int                 depth = 0;

    Scanner(const std::string& src, std::vector<QTok>& toks) : s(src), t(toks) {}

    const QTok& at(size_t i) const { return t[std::min(i, t.size() - 1)]; }
    bool        punct(size_t i, const char* p) const { return at(i).kind == QK::Punct && at(i).text == p; }
    bool        ident(size_t i) const { return at(i).kind == QK::Ident; }
    bool        ident(size_t i, const char* w) const { return at(i).kind == QK::Ident && at(i).text == w; }
    bool        end(size_t i) const { return at(i).kind == QK::End; }

    void fail(size_t i, const std::string& msg)
    {
        if (error.empty())
        {
            error      = msg;
            error_line = at(i).line;
        }
    }

    size_t skip_group(size_t i) const
    {
        const std::string open  = at(i).text;
        const std::string close = open == "(" ? ")" : open == "[" ? "]" : "}";
        int               d     = 0;
        for (size_t k = i; k < t.size(); ++k)
        {
            if (at(k).kind == QK::End)
                return k;
            if (at(k).kind != QK::Punct)
                continue;
            if (at(k).text == open)
                ++d;
            else if (at(k).text == close && --d == 0)
                return k + 1;
        }
        return t.size() - 1;
    }

    // A dotted name at `i`: Ident (. Ident)*; the index after it.
    size_t dotted(size_t i) const
    {
        if (!ident(i))
            return i;
        size_t j = i + 1;
        while (punct(j, ".") && ident(j + 1))
            j += 2;
        return j;
    }

    std::string dotted_text(size_t b, size_t e) const
    {
        std::string o;
        for (size_t k = b; k < e; ++k)
            o += at(k).text;
        return o;
    }

    // Whether an element starts at `i`: Uppercase-first dotted name, optional `on name`, then `{`.
    bool element_start(size_t i) const
    {
        if (!ident(i) || !(std::isupper((unsigned char)at(i).text[0]) || at(i).text[0] == '_'))
            return false;
        const size_t j = dotted(i);
        if (punct(j, "{"))
            return true;
        if (ident(j, "on") && ident(j + 1))
        {
            const size_t k = dotted(j + 1);   // `Behavior on anchors.topMargin {`
            return punct(k, "{");
        }
        return false;
    }

    // The tokens at line starts that continue the expression of the line before.
    static bool continues(const QTok& prev, const QTok& next)
    {
        static const std::set<std::string> after = { "+", "-", "*", "/", "%", "&&", "||", "??", "?", ":", ",", ".", "?.",
                                                     "(", "[", "{", "=", "==", "!=", "<", ">", "<=", ">=", "=>", "!",
                                                     "&", "|", "^", "~", "+=", "-=", "*=", "/=", "%=", "<<", ">>", ">>>", "**" };
        static const std::set<std::string> before = { "+", "-", "*", "/", "%", "&&", "||", "??", "?", ":", ".", "?.",
                                                      "==", "!=", "<", ">", "<=", ">=", "&", "|", "^", "<<", ">>", ">>>",
                                                      "**", ")", "]", ",", "=>" };
        if (prev.kind == QK::Punct && after.count(prev.text))
            return true;
        if (next.kind == QK::Punct && before.count(next.text))
            return true;
        if (next.kind == QK::Ident && (next.text == "instanceof" || next.text == "in"))
            return true;
        if (prev.kind == QK::Ident && (prev.text == "return" || prev.text == "typeof" || prev.text == "new" ||
                                       prev.text == "else" || prev.text == "var" || prev.text == "let" ||
                                       prev.text == "const" || prev.text == "function" || prev.text == "instanceof" ||
                                       prev.text == "in"))
            return true;
        return false;
    }

    // The value at `i` (an expression, a block, an element, an array). Fills m.val_*, m.elems.
    // Returns the index after it.
    size_t parse_value(size_t i, QMember& m)
    {
        m.has_value = true;
        m.val_b     = at(i).off;
        if (punct(i, "{"))
        {
            m.value_is_block = true;
            const size_t j   = skip_group(i);
            m.val_e          = at(j - 1).end;
            return j;
        }
        if (element_start(i))
        {
            size_t j = i;
            auto   e = parse_element(j);
            m.val_e  = e ? e->e : at(j).off;
            if (e)
                m.elems.push_back(std::move(e));
            return j;
        }
        size_t j = i;
        int    d = 0;
        size_t last = i;
        const bool starts_if = ident(i, "if");
        while (!end(j))
        {
            const QTok& k = at(j);
            if (d == 0)
            {
                if (k.kind == QK::Punct && k.text == ";")
                {
                    if (starts_if && ident(j + 1, "else"))
                    {
                        ++j;
                        continue;
                    }
                    break;
                }
                if (k.kind == QK::Punct && (k.text == "}" || k.text == ")" || k.text == "]"))
                    break;
                if (j > i && k.line > at(j - 1).line && !continues(at(j - 1), k))
                    break;
            }
            if (k.kind == QK::Punct && (k.text == "(" || k.text == "{"))
            {
                // elements inside: not expected in `(...)`; a `{` after a complete expression is a block
                const size_t g = skip_group(j);
                last           = g - 1;
                j              = g;
                continue;
            }
            if (k.kind == QK::Punct && k.text == "[")
            {
                // an array: elements in it are collected
                size_t g = j + 1;
                while (!end(g) && !punct(g, "]"))
                {
                    if (element_start(g))
                    {
                        auto e = parse_element(g);
                        if (e)
                        {
                            m.elems.push_back(std::move(e));
                            m.elems_in_array = true;
                        }
                        continue;
                    }
                    if (punct(g, "(") || punct(g, "[") || punct(g, "{"))
                    {
                        g = skip_group(g);
                        continue;
                    }
                    ++g;
                }
                last = g;
                j    = g + 1;
                continue;
            }
            last = j;
            ++j;
        }
        m.val_e = at(last).end;
        if (m.val_e < m.val_b)
            m.val_e = m.val_b;
        (void)d;
        return j;
    }

    std::unique_ptr<QElement> parse_element(size_t& i)
    {
        if (++depth > 400)
        {
            fail(i, "elements nested more than 400 deep");
            --depth;
            i = skip_group_to_close(i);
            return nullptr;
        }
        auto el      = std::make_unique<QElement>();
        el->line     = at(i).line;
        el->b        = at(i).off;
        el->kind_b   = at(i).off;
        const size_t k = dotted(i);
        el->kind     = dotted_text(i, k);
        el->kind_e   = at(k - 1).end;
        i            = k;
        if (ident(i, "on") && ident(i + 1) && punct(dotted(i + 1), "{"))
        {
            const size_t k = dotted(i + 1);
            el->on_prop    = dotted_text(i + 1, k);
            i              = k;
        }
        if (!punct(i, "{"))
        {
            fail(i, "expected '{' after the element name '" + el->kind + "'");
            --depth;
            el->e = at(i).off;
            return el;
        }
        el->brace_b = at(i).off;
        const size_t close = skip_group(i) - 1;
        parse_members(*el, i + 1, close);
        el->e = at(close).end;
        i     = close + 1;
        --depth;
        return el;
    }

    size_t skip_group_to_close(size_t i) const
    {
        size_t j = i;
        while (!end(j) && !punct(j, "{"))
            ++j;
        return end(j) ? j : skip_group(j);
    }

    void parse_members(QElement& el, size_t i, size_t close)
    {
        while (i < close && !end(i))
        {
            if (punct(i, ";"))
            {
                ++i;
                continue;
            }
            QMember m;
            m.line = at(i).line;
            m.b    = at(i).off;
            const size_t start = i;

            // id: name
            if (ident(i, "id") && punct(i + 1, ":") && ident(i + 2))
            {
                m.kind   = QMember::Id;
                m.name   = at(i + 2).text;
                m.name_b = at(i + 2).off;
                m.name_e = at(i + 2).end;
                m.e      = at(i + 2).end;
                i += 3;
                el.members.push_back(std::move(m));
                continue;
            }

            // property declarations, with modifiers
            {
                size_t j = i;
                std::vector<std::string> mods;
                while (ident(j) && (at(j).text == "default" || at(j).text == "required" || at(j).text == "readonly" ||
                                    at(j).text == "final") &&
                       (ident(j + 1)))
                {
                    mods.push_back(at(j).text);
                    ++j;
                }
                if (ident(j, "property") && ident(j + 1))
                {
                    m.kind = QMember::Property;
                    m.mods = mods;
                    ++j;
                    m.type_b = at(j).off;
                    size_t te = dotted(j);
                    if (punct(te, "<"))
                    {
                        int d = 0;
                        while (!end(te))
                        {
                            if (punct(te, "<")) ++d;
                            else if (punct(te, ">") && --d == 0) { ++te; break; }
                            else if (punct(te, ">>") && d >= 2) { d -= 2; if (d == 0) { ++te; break; } }
                            ++te;
                        }
                    }
                    m.type_e = at(te - 1).end;
                    m.type   = s.substr(m.type_b, m.type_e - m.type_b);
                    if (ident(te))
                    {
                        m.name   = at(te).text;
                        m.name_b = at(te).off;
                        m.name_e = at(te).end;
                        m.e      = m.name_e;
                        i        = te + 1;
                        if (punct(i, ":"))
                        {
                            ++i;
                            i   = parse_value(i, m);
                            m.e = std::max(m.e, m.val_e);
                        }
                        el.members.push_back(std::move(m));
                        continue;
                    }
                    // `property alias ...` forms all have a name; anything else is not understood
                    fail(te, "expected a property name");
                    m.kind = QMember::Other;
                    m.e    = at(te).off;
                    i      = te;
                    el.members.push_back(std::move(m));
                    continue;
                }
            }

            if (ident(i, "signal") && ident(i + 1))
            {
                m.kind   = QMember::Signal;
                m.name   = at(i + 1).text;
                m.name_b = at(i + 1).off;
                m.name_e = at(i + 1).end;
                m.e      = m.name_e;
                i += 2;
                if (punct(i, "("))
                {
                    const size_t g = skip_group(i);
                    m.e            = at(g - 1).end;
                    i              = g;
                }
                el.members.push_back(std::move(m));
                continue;
            }

            if ((ident(i, "function") && ident(i + 1)) || (ident(i, "async") && ident(i + 1, "function")))
            {
                size_t j = i + (ident(i, "async") ? 2 : 1);
                m.kind   = QMember::Function;
                m.name   = at(j).text;
                m.name_b = at(j).off;
                m.name_e = at(j).end;
                ++j;
                if (punct(j, "("))
                    j = skip_group(j);
                while (!end(j) && !punct(j, "{") && j < close)
                    ++j;   // a return type: `: int`
                if (punct(j, "{"))
                {
                    m.val_b = at(j).off;
                    j       = skip_group(j);
                    m.val_e = at(j - 1).end;
                    m.has_value = true;
                    m.value_is_block = true;
                }
                m.e = at(j - 1).end;
                i   = j;
                el.members.push_back(std::move(m));
                continue;
            }

            if (ident(i, "enum") && ident(i + 1) && punct(i + 2, "{"))
            {
                m.kind   = QMember::Enum;
                m.name   = at(i + 1).text;
                m.name_b = at(i + 1).off;
                m.name_e = at(i + 1).end;
                const size_t g = skip_group(i + 2);
                m.e            = at(g - 1).end;
                i              = g;
                el.members.push_back(std::move(m));
                continue;
            }

            if (ident(i, "component") && ident(i + 1) && punct(i + 2, ":"))
            {
                m.kind   = QMember::Component;
                m.name   = at(i + 1).text;
                m.name_b = at(i + 1).off;
                m.name_e = at(i + 1).end;
                size_t j = i + 3;
                if (element_start(j))
                {
                    auto e = parse_element(j);
                    m.e    = e ? e->e : at(j).off;
                    if (e)
                        m.elems.push_back(std::move(e));
                    m.has_value = true;
                }
                else
                {
                    fail(j, "expected an element after 'component " + m.name + ":'");
                    m.e = at(j).off;
                }
                i = j;
                el.members.push_back(std::move(m));
                continue;
            }

            // an element, a group, or name: value
            if (ident(i))
            {
                const size_t j = dotted(i);
                if (element_start(i))
                {
                    size_t k = i;
                    auto   e = parse_element(k);
                    m.kind   = QMember::Child;
                    m.name   = e ? e->kind : "";
                    m.name_b = e ? e->kind_b : at(i).off;
                    m.name_e = e ? e->kind_e : at(i).end;
                    m.e      = e ? e->e : at(k).off;
                    if (e)
                        m.elems.push_back(std::move(e));
                    i = k;
                    el.members.push_back(std::move(m));
                    continue;
                }
                if (punct(j, "{"))
                {
                    // a group property: font { ... }, anchors { ... }
                    auto g      = std::make_unique<QElement>();
                    g->line     = at(i).line;
                    g->b        = at(i).off;
                    g->kind_b   = at(i).off;
                    g->kind_e   = at(j - 1).end;
                    g->brace_b  = at(j).off;
                    const size_t gc = skip_group(j) - 1;
                    parse_members(*g, j + 1, gc);
                    g->e   = at(gc).end;
                    m.kind = QMember::Group;
                    m.name = dotted_text(i, j);
                    m.name_b = at(i).off;
                    m.name_e = at(j - 1).end;
                    m.e    = g->e;
                    m.elems.push_back(std::move(g));
                    i = gc + 1;
                    el.members.push_back(std::move(m));
                    continue;
                }
                if (punct(j, ":"))
                {
                    m.name   = dotted_text(i, j);
                    m.name_b = at(i).off;
                    m.name_e = at(j - 1).end;
                    const std::string last = at(j - 1).text;
                    const bool handler = last.size() > 2 && last[0] == 'o' && last[1] == 'n' && std::isupper((unsigned char)last[2]);
                    m.kind             = handler ? QMember::Handler : QMember::Assign;
                    m.e                = at(j).end;
                    size_t k           = j + 1;
                    if (k < close || punct(k, "}") == false)
                    {
                        if (k >= close)
                        {
                            fail(k, "expected a value after '" + m.name + ":'");
                            m.kind = QMember::Other;
                        }
                        else
                        {
                            k   = parse_value(k, m);
                            m.e = std::max(m.e, m.val_e);
                        }
                    }
                    i = k;
                    el.members.push_back(std::move(m));
                    continue;
                }
            }

            // not understood: skip to the end of the statement
            {
                m.kind = QMember::Other;
                size_t j = i;
                while (j < close && !end(j) && !punct(j, ";"))
                {
                    if (punct(j, "(") || punct(j, "[") || punct(j, "{"))
                        j = skip_group(j);
                    else
                    {
                        if (j > start && at(j).line > at(j - 1).line && !continues(at(j - 1), at(j)))
                            break;
                        ++j;
                    }
                }
                if (j == start)
                    ++j;
                fail(start, "not understood: '" + s.substr(at(start).off, std::min<size_t>(40, at(j - 1).end - at(start).off)) + "'");
                m.e = at(j - 1).end;
                i   = j;
                el.members.push_back(std::move(m));
            }
        }
    }
};

} // namespace

QFile scan_qml(const std::string& text)
{
    QFile f;
    f.text = text;
    f.toks = lex_qml(text);
    Scanner sc(f.text, f.toks);
    size_t  i = 0;

    // imports and pragmas
    for (;;)
    {
        if (sc.ident(i, "import"))
        {
            QImport im;
            im.b    = sc.at(i).off;
            im.line = sc.at(i).line;
            const int ln = sc.at(i).line;
            size_t    j  = i + 1;
            size_t    last = i;
            if (sc.at(j).kind == QK::String)
            {
                im.is_path = true;
                const std::string q = sc.at(j).text;
                im.module           = q.size() >= 2 ? q.substr(1, q.size() - 2) : q;
                last                = j;
                ++j;
            }
            else
            {
                const size_t k = sc.dotted(j);
                im.module      = sc.dotted_text(j, k);
                last           = k - 1;
                j              = k;
            }
            while (sc.at(j).line == ln && !sc.end(j))
            {
                if (sc.at(j).kind == QK::Number)
                    im.version = sc.at(j).text;
                else if (sc.ident(j, "as") && sc.ident(j + 1))
                {
                    im.alias = sc.at(j + 1).text;
                    ++j;
                    last = j;
                    ++j;
                    continue;
                }
                last = j;
                ++j;
            }
            im.e = sc.at(last).end;
            f.imports.push_back(im);
            i = j;
            continue;
        }
        if (sc.ident(i, "pragma"))
        {
            const int ln = sc.at(i).line;
            size_t    j  = i + 1;
            size_t    last = i;
            while (sc.at(j).line == ln && !sc.end(j))
            {
                if (sc.ident(j, "Singleton"))
                    f.singleton = true;
                last = j;
                ++j;
            }
            f.pragmas.push_back({ sc.at(i).off, sc.at(last).end });
            i = j;
            continue;
        }
        break;
    }

    if (!sc.element_start(i))
    {
        f.ok         = false;
        f.error      = "no root element: expected `Name {` after the imports";
        f.error_line = sc.at(i).line;
        return f;
    }
    f.root = sc.parse_element(i);
    if (!sc.error.empty())
    {
        f.error      = sc.error;
        f.error_line = sc.error_line;
    }
    f.ok = f.root != nullptr && f.error.empty();
    return f;
}

int line_of(const QFile& f, size_t off)
{
    int line = 1;
    for (size_t i = 0; i < off && i < f.text.size(); ++i)
        if (f.text[i] == '\n')
            ++line;
    return line;
}

//-----------------------------------------------------------------------------
// Edits
//-----------------------------------------------------------------------------

std::string apply_edits(const std::string& text, std::vector<Edit> edits, std::vector<Seg>* map,
                        std::vector<Edit>* dropped)
{
    // Highest priority first among those that start together; an edit inside a stub is dropped.
    std::stable_sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) {
        if (a.b != b.b)
            return a.b < b.b;
        if (a.prio != b.prio)
            return a.prio > b.prio;
        return (a.e - a.b) > (b.e - b.b);   // the longer first
    });
    std::vector<Edit> kept;
    for (const Edit& e : edits)
    {
        bool drop = false;
        for (const Edit& k : kept)
        {
            // inside a kept edit, or overlapping it
            const bool zero_at_start = e.b == e.e && e.b == k.b && k.b != k.e && false;
            if (e.b < k.e && e.e > k.b && !(e.b == e.e && e.b == k.b && k.b == k.e))
                drop = true;
            else if (e.b == e.e && e.b > k.b && e.b < k.e)
                drop = true;
            (void)zero_at_start;
            if (drop)
                break;
        }
        if (drop)
        {
            if (dropped)
                dropped->push_back(e);
            continue;
        }
        kept.push_back(e);
    }
    std::sort(kept.begin(), kept.end(), [](const Edit& a, const Edit& b) {
        if (a.b != b.b)
            return a.b < b.b;
        return a.e < b.e;
    });

    std::string out;
    if (map)
        map->clear();
    size_t pos = 0;
    for (const Edit& e : kept)
    {
        if (e.b > pos)
        {
            if (map)
                map->push_back({ pos, e.b, out.size(), out.size() + (e.b - pos), false });
            out.append(text, pos, e.b - pos);
        }
        const size_t nb = out.size();
        out += e.text;
        if (map)
            map->push_back({ e.b, e.e, nb, out.size(), true });
        pos = e.e;
    }
    if (pos < text.size())
    {
        if (map)
            map->push_back({ pos, text.size(), out.size(), out.size() + (text.size() - pos), false });
        out.append(text, pos, std::string::npos);
    }
    return out;
}

size_t old_offset(const std::vector<Seg>& map, size_t new_off)
{
    for (const Seg& s : map)
    {
        if (new_off >= s.new_b && new_off < s.new_e)
            return s.edited ? s.old_b : s.old_b + (new_off - s.new_b);
        if (new_off == s.new_e && &s == &map.back())
            return s.old_e;
    }
    return map.empty() ? new_off : map.back().old_e;
}

size_t offset_of(const std::string& text, int line, int col)
{
    size_t off = 0;
    int    l   = 1;
    while (l < line && off < text.size())
    {
        if (text[off] == '\n')
            ++l;
        ++off;
    }
    return std::min(text.size(), off + (size_t)std::max(0, col - 1));
}

} // namespace qt2dil
