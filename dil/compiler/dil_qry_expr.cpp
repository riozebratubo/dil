// dilc: the expressions of a .qry, and the SQL text with holes in it.
//
// A `require` condition and a `{{ }}` hole are written in a small expression
// language of their own -- literals, properties, `Enum.Value`, `x.length`, the
// arithmetic and comparison operators, `and`/`or`/`not` beside `&&`/`||`/`!`,
// and `a ? b : c`. It is not the .dil expression language: that one is typed
// by dil_sema's scope of elements and bindings and written out by dil_emit, and
// this one has to be read three more ways -- evaluated symbolically for the
// build-time check (which texts can a hole come to?), and written out both as
// a value and as statements that append SQL text and binds.
//
// Everything that reads a hole or a condition lives here so those readings
// cannot disagree.

#include "dil_qry_ast.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <set>

namespace dilc {

const char* qtype_name(QType t)
{
    switch (t)
    {
    case QType::Int:        return "int";
    case QType::Real:       return "real";
    case QType::Bool:       return "bool";
    case QType::String:     return "string";
    case QType::IntList:    return "list<int>";
    case QType::RealList:   return "list<real>";
    case QType::StringList: return "list<string>";
    case QType::Enum:       return "enum";
    }
    return "?";
}

bool qtype_is_list(QType t)
{
    return t == QType::IntList || t == QType::RealList || t == QType::StringList;
}

QType qtype_elem(QType t)
{
    switch (t)
    {
    case QType::IntList:  return QType::Int;
    case QType::RealList: return QType::Real;
    case QType::StringList: return QType::String;
    default: return t;
    }
}

namespace {

bool is_word_op(const Token& t, const char* w)
{
    return t.kind == Tok::Ident && t.text == w;
}

// A string's escapes, for a string that is only ever compared: the same
// meanings a fragment gives them, without the braces being special.
std::string unescape_plain(const std::string& raw)
{
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i)
    {
        if (raw[i] != '\\' || i + 1 >= raw.size())
        {
            out += raw[i];
            continue;
        }
        const char c = raw[++i];
        switch (c)
        {
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        case 'r': out += '\r'; break;
        case '0': out += '\0'; break;
        case '\\': case '"': case '\'': case '{': case '}':
            out += c;
            break;
        default:   // the SQL's own backslash: it stays (dilc review 2026-10-19)
            out += '\\';
            out += c;
            break;
        }
    }
    return out;
}

// Where offset `at` of a string body is, given where the string token opened
// (its quote is at `base`, the body starts one column on).
Loc loc_at(Loc base, const std::string& raw, size_t at)
{
    Loc l = base;
    l.col += 1;
    for (size_t i = 0; i < at && i < raw.size(); ++i)
    {
        if (raw[i] == '\n')
        {
            ++l.line;
            l.col = 1;
        }
        else
            ++l.col;
    }
    return l;
}

std::string escape_for_dump(const std::string& s)
{
    std::string out;
    for (char c : s)
    {
        switch (c)
        {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n";  break;
        case '\t': out += "\\t";  break;
        default:   out += c;      break;
        }
    }
    return out;
}

//-----------------------------------------------------------------------------
// The expression parser
//-----------------------------------------------------------------------------

class ExprParser
{
public:
    ExprParser(const std::vector<Token>& t, size_t at, Diags& d, QryFile& f)
        : t_(t)
        , i_(at)
        , d_(d)
        , f_(f)
    {
    }

    QExprPtr run()
    {
        QExprPtr e = ternary();
        return failed_ ? nullptr : e;
    }
    size_t at() const { return i_; }

private:
    const Token& cur() const { return t_[i_ < t_.size() ? i_ : t_.size() - 1]; }
    void         next() { if (i_ + 1 < t_.size()) ++i_; }
    bool         is_punct(const char* s) const { return cur().kind == Tok::Punct && cur().text == s; }

    void err(Loc loc, const std::string& m)
    {
        if (!failed_)
            d_.error(loc, m);
        failed_ = true;
    }

    QExprPtr make(QExprKind k, Loc loc)
    {
        QExprPtr e = std::make_shared<QExpr>();
        e->kind    = k;
        e->loc     = loc;
        return e;
    }

    QExprPtr ternary()
    {
        QExprPtr c = or_expr();
        if (!c || !is_punct("?"))
            return c;
        const Loc loc = cur().loc;
        // A cap on nesting: each level is a level of generated C++, and 800
        // took dilc 9 s (dilc review 2026-10-19). Nobody nests 64.
        if (++ternary_depth_ > 64)
        {
            err(loc, "`? :` nests more than 64 deep here; split the choice into properties set from C++");
            return nullptr;
        }
        next();
        QExprPtr a = ternary();
        if (!a)
            return nullptr;
        if (!is_punct(":"))
        {
            // `'it''s'`: SQL's doubled quote reads as two fragments here.
            if (cur().kind == Tok::String && i_ > 0 && t_[i_ - 1].kind == Tok::String)
                err(cur().loc, "two quoted fragments side by side: an SQL quote inside a '...' fragment "
                               "is written \\' (`'it\\'s'`), not doubled");
            else
                err(cur().loc, "a `? :` needs its `:` (a ? b : c)");
            return nullptr;
        }
        next();
        QExprPtr b = ternary();
        if (!b)
            return nullptr;
        --ternary_depth_;
        QExprPtr e = make(QExprKind::Ternary, loc);
        e->a  = c;
        e->b2 = a;
        e->c  = b;
        return e;
    }

    QExprPtr binary(const char* op, Loc loc, QExprPtr l, QExprPtr r)
    {
        QExprPtr e = make(QExprKind::Binary, loc);
        e->text    = op;
        e->a       = l;
        e->b2      = r;
        return e;
    }

    QExprPtr or_expr()
    {
        QExprPtr l = and_expr();
        while (l && (is_punct("||") || is_word_op(cur(), "or")))
        {
            const Loc loc = cur().loc;
            next();
            QExprPtr r = and_expr();
            if (!r)
                return nullptr;
            l = binary("||", loc, l, r);
        }
        return l;
    }

    QExprPtr and_expr()
    {
        QExprPtr l = cmp_expr();
        while (l && (is_punct("&&") || is_word_op(cur(), "and")))
        {
            const Loc loc = cur().loc;
            next();
            QExprPtr r = cmp_expr();
            if (!r)
                return nullptr;
            l = binary("&&", loc, l, r);
        }
        return l;
    }

    QExprPtr cmp_expr()
    {
        QExprPtr l = add_expr();
        if (!l)
            return nullptr;
        static const char* const ops[] = { "==", "!=", "<=", ">=", "<", ">" };
        for (const char* op : ops)
        {
            if (is_punct(op))
            {
                const Loc loc = cur().loc;
                next();
                QExprPtr r = add_expr();
                if (!r)
                    return nullptr;
                l = binary(op, loc, l, r);
                // No chains: `a < b < c` is a comparison of a bool with c.
                break;
            }
        }
        return l;
    }

    QExprPtr add_expr()
    {
        QExprPtr l = mul_expr();
        while (l && (is_punct("+") || is_punct("-")))
        {
            const char* op  = is_punct("+") ? "+" : "-";
            const Loc   loc = cur().loc;
            next();
            QExprPtr r = mul_expr();
            if (!r)
                return nullptr;
            l = binary(op, loc, l, r);
        }
        return l;
    }

    QExprPtr mul_expr()
    {
        QExprPtr l = unary();
        while (l && (is_punct("*") || is_punct("/") || is_punct("%")))
        {
            const char* op  = is_punct("*") ? "*" : is_punct("/") ? "/" : "%";
            const Loc   loc = cur().loc;
            next();
            QExprPtr r = unary();
            if (!r)
                return nullptr;
            l = binary(op, loc, l, r);
        }
        return l;
    }

    QExprPtr unary()
    {
        if (is_punct("!") || is_word_op(cur(), "not"))
        {
            const Loc loc = cur().loc;
            next();
            QExprPtr a = unary();
            if (!a)
                return nullptr;
            QExprPtr e = make(QExprKind::Unary, loc);
            e->text    = "!";
            e->a       = a;
            return e;
        }
        if (is_punct("-"))
        {
            const Loc loc = cur().loc;
            next();
            // `-9223372036854775808`: the digits read with their sign, as the
            // positive half of that number is not an int64.
            if (cur().kind == Tok::Number && cur().is_int && cur().unit == Unit::None)
            {
                QExprPtr e = make(QExprKind::Int, cur().loc);
                if (!qry_whole_number(cur(), true, e->i))
                {
                    err(cur().loc, "a whole number here is one a 64-bit int can hold");
                    return nullptr;
                }
                e->r = -cur().num;
                next();
                return e;
            }
            QExprPtr a = unary();
            if (!a)
                return nullptr;
            if (a->kind == QExprKind::Int && a->i != INT64_MIN)
            {
                a->i = -a->i;
                return a;
            }
            if (a->kind == QExprKind::Real)
            {
                a->r = -a->r;
                return a;
            }
            QExprPtr e = make(QExprKind::Unary, loc);
            e->text    = "-";
            e->a       = a;
            return e;
        }
        return primary();
    }

    QExprPtr primary()
    {
        const Token& t = cur();

        if (t.kind == Tok::Number)
        {
            if (t.unit != Unit::None)
            {
                err(t.loc, "a number in a .qry expression has no unit");
                return nullptr;
            }
            QExprPtr e = make(t.is_int ? QExprKind::Int : QExprKind::Real, t.loc);
            if (t.is_int && !qry_whole_number(t, false, e->i))
            {
                err(t.loc, "a whole number here is one a 64-bit int can hold");
                return nullptr;
            }
            e->r       = t.num;
            next();
            return e;
        }

        if (t.kind == Tok::String)
        {
            QExprPtr e = make(QExprKind::Str, t.loc);
            e->text    = t.text;
            std::string why;
            Loc         at;
            qry_parse_template(t.text, t.loc, /*holes*/ false, nullptr, f_, e->frag, &why, &at);
            e->frag_error     = why;
            e->frag_error_loc = at;
            next();
            return e;
        }

        if (is_punct("("))
        {
            next();
            QExprPtr e = ternary();
            if (!e)
                return nullptr;
            if (!is_punct(")"))
            {
                err(cur().loc, "expected ) to close the parenthesis");
                return nullptr;
            }
            next();
            return e;
        }

        if (t.kind == Tok::Ident)
        {
            const Loc         loc  = t.loc;
            const std::string name = t.text;

            if (name == "true" || name == "false")
            {
                QExprPtr e = make(QExprKind::Bool, loc);
                e->b       = name == "true";
                next();
                return e;
            }
            if (name == "null")
            {
                QExprPtr e = make(QExprKind::Null, loc);
                next();
                return e;
            }
            if (name == "and" || name == "or" || name == "not")
            {
                err(loc, "`" + name + "` is an operator here, and needs something on each side");
                return nullptr;
            }

            next();
            if (is_punct(".") )
            {
                next();
                if (cur().kind != Tok::Ident)
                {
                    err(cur().loc, "expected a name after the dot");
                    return nullptr;
                }
                QExprPtr e = make(QExprKind::Member, loc);
                e->text    = name;
                e->member  = cur().text;
                next();
                return e;
            }
            QExprPtr e = make(QExprKind::Name, loc);
            e->text    = name;
            return e;
        }

        if (t.kind == Tok::End)
            err(t.loc, "the expression ends where a value was expected");
        else
            err(t.loc, "expected a value: a property, a number, a string, true, false or null");
        return nullptr;
    }

    const std::vector<Token>& t_;
    size_t                    i_;
    Diags&                    d_;
    QryFile&                  f_;
    bool                      failed_ = false;
    int                       ternary_depth_ = 0;
};

} // namespace

namespace {

// How deep an expression's tree goes (parentheses add nothing).
int expr_depth(const QExpr& e)
{
    int d = 0;
    for (const QExprPtr* p : { &e.a, &e.b2, &e.c })
        if (*p)
            d = std::max(d, expr_depth(**p));
    return d + 1;
}

const int kMaxExprDepth = 128;

} // namespace

QExprPtr qry_parse_expr(const std::vector<Token>& toks, size_t from, size_t& to, Diags& d,
                        QryFile& f)
{
    ExprParser p(toks, from, d, f);
    QExprPtr   e = p.run();
    to           = p.at();
    // Each level is a level of generated C++ (and of work for every pass):
    // 20 000 `!` wrote C++ no compiler takes (256 brackets at most), and a
    // 5 000-term `+` took seconds (dilc review 2026-10-19).
    if (e && expr_depth(*e) > kMaxExprDepth)
    {
        d.error(e->loc, "this expression nests more than " + std::to_string(kMaxExprDepth) +
                            " operators deep, which the generated C++ cannot hold; split it, or compute "
                            "the value in C++ and set a property");
        return nullptr;
    }
    return e;
}

//-----------------------------------------------------------------------------
// SQL text with holes
//-----------------------------------------------------------------------------

namespace {

// The end of the `{{ ... }}` that starts at raw[open] (which is the first '{'):
// the offset of its closing "}}", or npos. A `}}` inside a quoted fragment does
// not close it.
size_t find_hole_end(const std::string& raw, size_t open)
{
    size_t i = open + 2;
    while (i < raw.size())
    {
        const char c = raw[i];

        // A quoted fragment: '...', "..." or \"...\" (whichever delimiter opened
        // it closes it).
        const bool esc_dq = c == '\\' && i + 1 < raw.size() && raw[i + 1] == '"';
        const bool esc_sq = c == '\\' && i + 1 < raw.size() && raw[i + 1] == '\'';
        if (c == '\'' || c == '"' || esc_dq || esc_sq)
        {
            const char q     = esc_dq ? '"' : esc_sq ? '\'' : c;
            const bool escd  = esc_dq || esc_sq;
            i += escd ? 2 : 1;
            while (i < raw.size())
            {
                if (raw[i] == '\\' && i + 1 < raw.size())
                {
                    // `\"` closes a `\"` fragment, and `\'` a `\'` one; anywhere
                    // else a backslash takes the next character with it.
                    if (escd && raw[i + 1] == q)
                    {
                        i += 2;
                        goto closed;
                    }
                    i += 2;
                    continue;
                }
                if (!escd && raw[i] == q)
                {
                    ++i;
                    goto closed;
                }
                ++i;
            }
            return std::string::npos;   // never closed
        closed:
            continue;
        }

        if (c == '}' && i + 1 < raw.size() && raw[i + 1] == '}')
            return i;
        ++i;
    }
    return std::string::npos;
}

// The hole's text with its fragment delimiters spelled the way the lexer reads
// a string: `\"x\"` and `\'x\'` become "x" and 'x', whose bodies stay as they
// are.
// `at[k]` is where out[k] came from in `s`, so a token's column is the one it
// was written at (each `\"` fragment used to shift the rest of the line one
// column left; dilc review 2026-10-19).
std::string normalize_hole(const std::string& s, std::vector<size_t>& at)
{
    std::string out;
    out.reserve(s.size());
    at.clear();
    at.reserve(s.size());
    auto put = [&](char ch, size_t from) {
        out += ch;
        at.push_back(from);
    };
    size_t i = 0;
    while (i < s.size())
    {
        const char c = s[i];
        const bool esc_dq = c == '\\' && i + 1 < s.size() && s[i + 1] == '"';
        const bool esc_sq = c == '\\' && i + 1 < s.size() && s[i + 1] == '\'';
        if (esc_dq || esc_sq)
        {
            const char q = esc_dq ? '"' : '\'';
            put(q, i);
            i += 2;
            while (i < s.size())
            {
                if (s[i] == '\\' && i + 1 < s.size())
                {
                    if (s[i + 1] == q)
                    {
                        put(q, i);
                        i += 2;
                        break;
                    }
                    put(s[i], i);
                    put(s[i + 1], i + 1);
                    i += 2;
                    continue;
                }
                put(s[i], i);
                ++i;
            }
            continue;
        }
        if (c == '\'' || c == '"')
        {
            put(c, i);
            ++i;
            while (i < s.size())
            {
                if (s[i] == '\\' && i + 1 < s.size())
                {
                    put(s[i], i);
                    put(s[i + 1], i + 1);
                    i += 2;
                    continue;
                }
                put(s[i], i);
                if (s[i++] == c)
                    break;
            }
            continue;
        }
        put(c, i);
        ++i;
    }
    at.push_back(s.size());   // one past the end, for the End token
    return out;
}

bool is_identifier(const std::string& s)
{
    return qry_is_identifier(s);
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r'))
        ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' || s[b - 1] == '\r'))
        --b;
    return s.substr(a, b - a);
}

} // namespace

bool qry_parse_template(const std::string& raw, Loc loc, bool holes, Diags* d, QryFile& f,
                        QTemplate& out, std::string* err, Loc* err_loc)
{
    out.clear();
    bool        ok = true;
    std::string text;
    Loc         text_loc = loc_at(loc, raw, 0);

    auto fail = [&](size_t at, const std::string& m) {
        const Loc l = loc_at(loc, raw, at);
        if (d)
            d->error(l, m);
        else if (err && err->empty())
        {
            *err = m;
            if (err_loc)
                *err_loc = l;
        }
        ok = false;
    };
    auto flush = [&]() {
        if (text.empty())
            return;
        QPiece p;
        p.kind = QPiece::Text;
        p.loc  = text_loc;
        p.text = text;
        out.push_back(std::move(p));
        text.clear();
    };

    size_t i = 0;
    while (i < raw.size())
    {
        const char c = raw[i];

        if (c == '\\' && i + 1 < raw.size())
        {
            const char n = raw[i + 1];
            if (text.empty())
                text_loc = loc_at(loc, raw, i);
            switch (n)
            {
            case 'n': text += '\n'; break;
            case 't': text += '\t'; break;
            case 'r': text += '\r'; break;
            case '0': text += '\0'; break;
            case '{': case '}': case '\\': case '"': case '\'':
                text += n;
                break;
            // Any other backslash is the SQL's own -- `LIKE '%\_%' ESCAPE '\'`,
            // `'C:\Users'` -- and stays: dropping it changed what the statement
            // means (dilc review 2026-10-19, user's decision).
            default:
                text += '\\';
                text += n;
                break;
            }
            i += 2;
            continue;
        }

        if (c == '{')
        {
            if (i + 1 < raw.size() && raw[i + 1] == '{')
            {
                if (!holes)
                {
                    fail(i, "a fragment cannot hold a {{ }}; the hole it sits in is the place "
                            "to branch");
                    return false;
                }
                const size_t end = find_hole_end(raw, i);
                if (end == std::string::npos)
                {
                    fail(i, "a {{ is never closed by a }}");
                    return false;
                }
                flush();

                const Loc           hole_loc = loc_at(loc, raw, i + 2);
                std::vector<size_t> back;
                const std::string   body = normalize_hole(raw.substr(i + 2, end - (i + 2)), back);

                Diags sub("");
                std::vector<Token> toks = lex(body, sub, /*multiline*/ true);
                // Where the tokens are in the .qry, not in the hole: each one's
                // offset in the body, back to its offset in `raw`, walked once.
                {
                    size_t walked = i + 2;
                    Loc    wl     = hole_loc;
                    for (Token& t : toks)
                    {
                        const size_t b    = t.begin < back.size() ? t.begin : back.size() - 1;
                        const size_t want = i + 2 + back[b];
                        if (want < walked)
                            continue;   // never: tokens come in order
                        for (; walked < want && walked < raw.size(); ++walked)
                        {
                            if (raw[walked] == '\n')
                            {
                                ++wl.line;
                                wl.col = 1;
                            }
                            else
                                ++wl.col;
                        }
                        t.loc.line = wl.line;
                        t.loc.col  = wl.col;
                    }
                }
                for (const Diag& e : sub.items())
                {
                    Loc l = e.loc;
                    if (l.line == 1)
                        l.col += hole_loc.col - 1;
                    l.line += hole_loc.line - 1;
                    if (d)
                        d->error(l, e.msg);
                    ok = false;
                }
                if (!ok)
                    return false;

                if (toks.size() <= 1)
                {
                    fail(i, "an empty {{ }}: it needs an expression that writes the text");
                    return false;
                }

                Diags* target = d;
                Diags  hold("");
                if (!target)
                    target = &hold;
                size_t   to = 0;
                QExprPtr e  = qry_parse_expr(toks, 0, to, *target, f);
                if (!e || (toks[to].kind != Tok::End))
                {
                    if (e && d)
                        d->error(toks[to].loc, "unexpected " +
                                                   (toks[to].kind == Tok::String
                                                        ? std::string("string")
                                                        : "`" + toks[to].text + "`") +
                                                   " in a {{ }}");
                    if (!d && err && err->empty())
                        *err = "a {{ }} does not read";
                    return false;
                }

                QPiece p;
                p.kind = QPiece::Hole;
                p.loc  = hole_loc;
                p.expr = e;
                p.id   = f.next_id++;
                out.push_back(std::move(p));

                i         = end + 2;
                text_loc  = loc_at(loc, raw, i);
                continue;
            }

            // {name} or {name:int}
            const size_t close = raw.find('}', i + 1);
            if (close == std::string::npos)
            {
                fail(i, "a { is never closed; a literal brace is written \\{");
                return false;
            }
            const std::string inner = trim(raw.substr(i + 1, close - i - 1));
            std::string       name  = inner;
            std::string       as;
            const size_t      colon = inner.find(':');
            if (colon != std::string::npos)
            {
                name = trim(inner.substr(0, colon));
                as   = trim(inner.substr(colon + 1));
            }
            // `{post.userId}`: a member of the instance.
            const size_t dot = name.find('.');
            const bool member_bind = dot != std::string::npos && is_identifier(name.substr(0, dot)) &&
                                     is_identifier(name.substr(dot + 1));
            if (!is_identifier(name) && !member_bind)
            {
                fail(i, "\"{" + inner + "}\" is not a bind: it holds a property's name (write "
                        "\\{ for a literal brace, {{ }} for a hole)");
                return false;
            }
            if (colon != std::string::npos && as.empty())
            {
                fail(i, "{" + name + ":}: after the colon comes how it is bound, `int` or `text` "
                        "(or leave the colon out)");
                return false;
            }
            if (!as.empty() && as != "int" && as != "text")
            {
                fail(i, "{" + name + ":" + as + "}: a bind is bound as `int` or `text`");
                return false;
            }
            flush();
            QPiece p;
            p.kind = QPiece::Bind;
            p.loc  = loc_at(loc, raw, i);
            p.text = name;
            p.as   = as;
            p.id   = f.next_id++;
            out.push_back(std::move(p));
            i        = close + 1;
            text_loc = loc_at(loc, raw, i);
            continue;
        }

        if (c == '}')
        {
            fail(i, "a lone } closes nothing here; a literal brace is written \\}");
            return false;
        }

        if (text.empty())
            text_loc = loc_at(loc, raw, i);
        text += c;
        ++i;
    }
    flush();
    return ok;
}

//-----------------------------------------------------------------------------
// The expression, back as text
//-----------------------------------------------------------------------------

std::string qry_expr_text(const QExpr& e)
{
    char buf[64];
    switch (e.kind)
    {
    case QExprKind::Int:
        snprintf(buf, sizeof(buf), "%lld", (long long)e.i);
        return buf;
    case QExprKind::Real:
        snprintf(buf, sizeof(buf), "%.17g", e.r);
        return buf;
    case QExprKind::Bool:  return e.b ? "true" : "false";
    case QExprKind::Null:  return "null";
    case QExprKind::Str:   return "\"" + escape_for_dump(unescape_plain(e.text)) + "\"";
    case QExprKind::Name:  return e.text;
    case QExprKind::Member: return e.text + "." + e.member;
    case QExprKind::Unary: return e.text + qry_expr_text(*e.a);
    case QExprKind::Binary:
        return "(" + qry_expr_text(*e.a) + " " + e.text + " " + qry_expr_text(*e.b2) + ")";
    case QExprKind::Ternary:
        return "(" + qry_expr_text(*e.a) + " ? " + qry_expr_text(*e.b2) + " : " +
               qry_expr_text(*e.c) + ")";
    }
    return "?";
}

//-----------------------------------------------------------------------------
// Types
//-----------------------------------------------------------------------------

namespace {

const QryProp* find_prop(const QScope& sc, const std::string& name)
{
    if (!sc.props)
        return nullptr;
    for (const QryProp& p : *sc.props)
        if (p.name == name)
            return &p;
    return nullptr;
}

const QryEnum* find_enum(const QScope& sc, const std::string& name)
{
    if (!sc.enums)
        return nullptr;
    for (const QryEnum& e : *sc.enums)
        if (e.name == name)
            return &e;
    return nullptr;
}

QTy ty_of_prop(const QryProp& p)
{
    QTy t;
    switch (p.type.kind)
    {
    case QType::Int:        t.k = QTy::Int;        break;
    case QType::Real:       t.k = QTy::Real;       break;
    case QType::Bool:       t.k = QTy::Bool;       break;
    case QType::String:     t.k = QTy::String;     break;
    case QType::IntList:    t.k = QTy::IntList;    break;
    case QType::RealList:   t.k = QTy::RealList;   break;
    case QType::StringList: t.k = QTy::StringList; break;
    case QType::Enum:       t.k = QTy::Enum; t.en = p.type.en; break;
    }
    t.optional = p.omit;
    return t;
}

const char* ty_name(const QTy& t)
{
    switch (t.k)
    {
    case QTy::Unknown: return "?";
    case QTy::Int:     return "an int";
    case QTy::Real:    return "a real";
    case QTy::Bool:    return "a bool";
    case QTy::String:  return "a string";
    case QTy::Null:    return "null";
    case QTy::Enum:    return "an enum";
    case QTy::IntList: return "a list<int>";
    case QTy::RealList: return "a list<real>";
    case QTy::StringList: return "a list<string>";
    case QTy::Native:  return "a member of the instance";
    }
    return "?";
}

bool numeric(const QTy& t) { return t.k == QTy::Int || t.k == QTy::Real; }

// The text an error names a name with, and the neighbours it could have been.
std::vector<std::string> names_in_scope(const QScope& sc)
{
    std::vector<std::string> v;
    if (sc.props)
        for (const QryProp& p : *sc.props)
            v.push_back(p.name);
    if (sc.has_table)
        v.push_back("table");
    return v;
}

// A condition: a bool, or a property that is optional (true when set) -- except
// an optional bool, which is its value.
bool condition_ok(const QExpr& e, const QScope& sc, QTy t, Diags* d, const char* what)
{
    if (t.k == QTy::Bool || t.k == QTy::Native)
        return true;
    if (e.kind == QExprKind::Name && t.optional)
        return true;
    if (t.k != QTy::Unknown && d)
        d->error(e.loc, std::string(what) + " needs a bool, and this is " + ty_name(t) +
                            (e.kind == QExprKind::Name
                                 ? "; compare it with something (`" + e.text + " != null` asks whether an optional property is set)"
                                 : ""));
    (void)sc;
    return false;
}

QTy fail_ty()
{
    return QTy();
}

} // namespace

bool qry_condition_ok(const QExpr& e, const QTy& t, Diags* d, const char* what)
{
    return condition_ok(e, QScope(), t, d, what);
}

std::string qry_int64_cxx(int64_t v)
{
    if (v == INT64_MIN)
        return "(-9223372036854775807 - 1)";
    char buf[32];
    snprintf(buf, sizeof(buf), "%lld", (long long)v);
    return buf;
}

std::string qry_real_text(double v)
{
    // The shortest spelling that reads back as the same double: what a hole
    // writes for a real literal, and what the build checks it as.
    char buf[64];
    for (int prec = 1; prec <= 17; ++prec)
    {
        snprintf(buf, sizeof(buf), "%.*g", prec, v);
        if (strtod(buf, nullptr) == v)
            break;
    }
    std::string s = buf;
    // `1e+20` is SQL too, but `5` would read as an integer: keep it a real.
    if (s.find_first_of(".eEn") == std::string::npos)
        s += ".0";
    return s;
}

QTy qry_type_of(const QExpr& e, const QScope& sc, Diags* d)
{
    QTy t;
    switch (e.kind)
    {
    case QExprKind::Int:  t.k = QTy::Int;    return t;
    case QExprKind::Real: t.k = QTy::Real;   return t;
    case QExprKind::Bool: t.k = QTy::Bool;   return t;
    case QExprKind::Str:  t.k = QTy::String; return t;
    case QExprKind::Null: t.k = QTy::Null;   return t;

    case QExprKind::Name:
    {
        if (const QryProp* p = find_prop(sc, e.text))
            return ty_of_prop(*p);
        if (e.text == "table" && sc.has_table)
        {
            t.k = QTy::String;
            return t;
        }
        if (const QryEnum* en = find_enum(sc, e.text))
        {
            // An enum with no values is refused by sema, which goes on to
            // type the holes: values[0] of it crashed dilc (review 2026-11-04g).
            if (d)
                d->error(e.loc, e.text + " is an enum; write one of its values, " + e.text + "." +
                                    (en->values.empty() ? std::string("Value") : en->values[0].name));
            return fail_ty();
        }
        if (d)
        {
            if (e.text == "table")
                d->error(e.loc, "`table` is not set here: this query says no `table:`, and neither "
                                "does its group");
            else
                d->error(e.loc, "there is no property called " + e.text +
                                    did_you_mean(e.text, names_in_scope(sc)));
        }
        return fail_ty();
    }

    case QExprKind::Member:
    {
        if (!sc.instance.empty() && e.text == sc.instance)
        {
            t.k = QTy::Native;
            return t;
        }
        if (const QryEnum* en = find_enum(sc, e.text))
        {
            for (const QryEnumValue& v : en->values)
                if (v.name == e.member)
                {
                    t.k  = QTy::Enum;
                    t.en = en->name;
                    return t;
                }
            if (d)
            {
                std::vector<std::string> names;
                for (const QryEnumValue& v : en->values)
                    names.push_back(v.name);
                d->error(e.loc, en->name + " has no value called " + e.member +
                                    did_you_mean(e.member, names));
            }
            return fail_ty();
        }
        if (const QryProp* p = find_prop(sc, e.text))
        {
            const QTy pt = ty_of_prop(*p);
            if (e.member == "length" &&
                (pt.k == QTy::String || pt.k == QTy::IntList || pt.k == QTy::RealList ||
                 pt.k == QTy::StringList))
            {
                t.k = QTy::Int;
                return t;
            }
            if (d)
            {
                if (e.member == "length")
                    d->error(e.loc, "`.length` is the length of a string or a list, and " + e.text +
                                        " is " + ty_name(pt));
                else
                    d->error(e.loc, e.text + " has no member called " + e.member +
                                        " (a string or a list has `length`; members of an "
                                        "instance arrive with `instance:`)");
            }
            return fail_ty();
        }
        if (d)
            d->error(e.loc, e.text + " is neither an enum nor a property" +
                                did_you_mean(e.text, names_in_scope(sc)));
        return fail_ty();
    }

    case QExprKind::Unary:
    {
        const QTy a = qry_type_of(*e.a, sc, d);
        if (a.k == QTy::Unknown)
            return fail_ty();
        if (e.text == "!")
        {
            if (!condition_ok(*e.a, sc, a, d, "`not`"))
                return fail_ty();
            t.k = QTy::Bool;
            return t;
        }
        if (a.k == QTy::Native)
        {
            t.k = QTy::Native;
            return t;
        }
        if (!numeric(a))
        {
            if (d)
                d->error(e.loc, "`-` needs a number, and this is " + std::string(ty_name(a)));
            return fail_ty();
        }
        t.k = a.k;
        return t;
    }

    case QExprKind::Binary:
    {
        const QTy a = qry_type_of(*e.a, sc, d);
        const QTy b = qry_type_of(*e.b2, sc, d);
        if (a.k == QTy::Unknown || b.k == QTy::Unknown)
            return fail_ty();
        const std::string& op = e.text;

        if (op == "&&" || op == "||")
        {
            const char* what = op == "&&" ? "`and`" : "`or`";
            if (!condition_ok(*e.a, sc, a, d, what) || !condition_ok(*e.b2, sc, b, d, what))
                return fail_ty();
            t.k = QTy::Bool;
            return t;
        }

        // A member of the instance is whatever the app's class says; the C++
        // compiler checks what is done with it.
        if (a.k == QTy::Native || b.k == QTy::Native)
        {
            const bool cmp = op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" ||
                             op == ">=";
            if ((a.k == QTy::Null && b.k == QTy::Null) ||
                ((a.k == QTy::Null || b.k == QTy::Null) && !cmp))
            {
                if (d)
                    d->error(e.loc, "`null` can only be compared, with == or !=");
                return fail_ty();
            }
            t.k = cmp ? QTy::Bool : QTy::Native;
            return t;
        }

        if (op == "==" || op == "!=")
        {
            if (a.k == QTy::Null || b.k == QTy::Null)
            {
                const QExpr& other = a.k == QTy::Null ? *e.b2 : *e.a;
                if (a.k == QTy::Null && b.k == QTy::Null)
                {
                    if (d)
                        d->error(e.loc, "`null " + op + " null` compares nothing");
                    return fail_ty();
                }
                // Only a property can be unset (a member of the instance took
                // the Native path above): `s.length`, `E.A` and `table` are
                // always there, and comparing them with null was a constant
                // (dilc review 2026-10-19).
                if (other.kind != QExprKind::Name || !find_prop(sc, other.text))
                {
                    if (d)
                        d->error(e.loc, "only a property can be compared with null" +
                                            std::string(other.kind == QExprKind::Name ||
                                                                other.kind == QExprKind::Member
                                                            ? ": `" + qry_expr_text(other) + "` always has a value"
                                                            : ""));
                    return fail_ty();
                }
                t.k = QTy::Bool;
                return t;
            }
            const bool same = a.k == b.k ? (a.k != QTy::Enum || a.en == b.en)
                                         : (numeric(a) && numeric(b));
            const bool is_list = a.k == QTy::IntList || a.k == QTy::RealList || a.k == QTy::StringList;
            if (!same || is_list)
            {
                if (d)
                    d->error(e.loc, "cannot compare " + std::string(ty_name(a)) + " with " +
                                        ty_name(b));
                return fail_ty();
            }
            t.k = QTy::Bool;
            return t;
        }

        if (op == "<" || op == "<=" || op == ">" || op == ">=")
        {
            const bool ok = (numeric(a) && numeric(b)) || (a.k == QTy::String && b.k == QTy::String);
            if (!ok)
            {
                if (d)
                    d->error(e.loc, "`" + op + "` compares two numbers or two strings, and these are " +
                                        ty_name(a) + " and " + ty_name(b));
                return fail_ty();
            }
            t.k = QTy::Bool;
            return t;
        }

        if (op == "+" && a.k == QTy::String && b.k == QTy::String)
        {
            t.k = QTy::String;
            return t;
        }
        if (op == "%")
        {
            if (a.k != QTy::Int || b.k != QTy::Int)
            {
                if (d)
                    d->error(e.loc, "`%` takes two ints");
                return fail_ty();
            }
            t.k = QTy::Int;
            return t;
        }
        if (numeric(a) && numeric(b))
        {
            t.k = (a.k == QTy::Real || b.k == QTy::Real) ? QTy::Real : QTy::Int;
            return t;
        }
        if (d)
            d->error(e.loc, "`" + op + "` needs two numbers" +
                                (op == "+" ? " or two strings" : "") + ", and these are " +
                                ty_name(a) + " and " + ty_name(b));
        return fail_ty();
    }

    case QExprKind::Ternary:
    {
        const QTy c = qry_type_of(*e.a, sc, d);
        const QTy a = qry_type_of(*e.b2, sc, d);
        const QTy b = qry_type_of(*e.c, sc, d);
        if (c.k == QTy::Unknown || a.k == QTy::Unknown || b.k == QTy::Unknown)
            return fail_ty();
        if (!condition_ok(*e.a, sc, c, d, "the condition of `? :`"))
            return fail_ty();
        if (a.k == QTy::Native || b.k == QTy::Native)
        {
            t.k = QTy::Native;
            return t;
        }
        if (a.k == b.k && (a.k != QTy::Enum || a.en == b.en))
        {
            t.k  = a.k;
            t.en = a.en;
            return t;
        }
        if (numeric(a) && numeric(b))
        {
            t.k = QTy::Real;
            return t;
        }
        if (d)
            d->error(e.loc, "the two sides of `? :` are " + std::string(ty_name(a)) + " and " +
                                ty_name(b) + "; they have to be the same kind of thing");
        return fail_ty();
    }
    }
    return fail_ty();
}

//-----------------------------------------------------------------------------
// What a hole can write
//-----------------------------------------------------------------------------

namespace {

const size_t kMaxAlts = 4096;

std::string alt_text_of(const QTemplate& p)
{
    std::string s;
    for (const QPiece& x : p)
        s += x.kind == QPiece::Text ? x.text : "{" + x.text + "}";
    return s;
}

QTemplate text_only(const std::string& s)
{
    QTemplate t;
    if (!s.empty())
    {
        QPiece p;
        p.kind = QPiece::Text;
        p.text = s;
        t.push_back(std::move(p));
    }
    return t;
}

bool alts_of(const QExpr& e, const QScope& sc, std::vector<QAlt>& out, std::string& why)
{
    switch (e.kind)
    {
    case QExprKind::Str:
        out.push_back(QAlt{ e.frag });
        return true;

    case QExprKind::Int:
    {
        char buf[32];
        snprintf(buf, sizeof(buf), "%lld", (long long)e.i);
        out.push_back(QAlt{ text_only(buf) });
        return true;
    }

    case QExprKind::Real:
        out.push_back(QAlt{ text_only(qry_real_text(e.r)) });
        return true;

    case QExprKind::Name:
    {
        if (e.text == "table" && sc.has_table && !find_prop(sc, "table"))
        {
            out.push_back(QAlt{ text_only(sc.table) });
            return true;
        }
        if (const QryProp* p = find_prop(sc, e.text))
        {
            if (p->type.kind == QType::Enum)
            {
                if (const QryEnum* en = find_enum(sc, p->type.en))
                {
                    for (const QryEnumValue& v : en->values)
                        out.push_back(QAlt{ text_only(v.name) });
                    return true;
                }
            }
            why = "`" + e.text + "` is " + (p->type.kind == QType::Int ? "an " : "a ") +
                  qtype_name(p->type.kind) +
                  " property the app fills in: the hole writes its value into the SQL as text, "
                  "unchecked at build time";
            return false;
        }
        why = "`" + e.text + "` is not known at build time";
        return false;
    }

    case QExprKind::Member:
    {
        if (const QryEnum* en = find_enum(sc, e.text))
        {
            out.push_back(QAlt{ text_only(e.member) });
            (void)en;
            return true;
        }
        why = "`" + e.text + "." + e.member + "` is not known at build time";
        return false;
    }

    case QExprKind::Ternary:
    {
        std::vector<QAlt> a, b;
        if (!alts_of(*e.b2, sc, a, why) || !alts_of(*e.c, sc, b, why))
            return false;
        std::set<std::string> seen;
        for (std::vector<QAlt>* v : { &a, &b })
            for (QAlt& x : *v)
                if (seen.insert(alt_text_of(x.pieces)).second)
                    out.push_back(std::move(x));
        return true;
    }

    case QExprKind::Binary:
    {
        // Arithmetic writes a number the app's values make: known at run time
        // only. (`2 + 3` used to list "2" then "3", as if it were text.)
        if (e.text != "+" || qry_type_of(e, sc, nullptr).k != QTy::String)
        {
            why = "`" + qry_expr_text(e) + "` is arithmetic: the hole writes the number it comes to, "
                  "which is not known at build time";
            return false;
        }
        std::vector<QAlt> a, b;
        if (!alts_of(*e.a, sc, a, why) || !alts_of(*e.b2, sc, b, why))
            return false;
        if (a.size() * b.size() > kMaxAlts)
        {
            why = "too many texts to list";
            return false;
        }
        for (const QAlt& x : a)
            for (const QAlt& y : b)
            {
                QAlt z = x;
                for (const QPiece& p : y.pieces)
                    z.pieces.push_back(p);
                out.push_back(std::move(z));
            }
        return true;
    }

    default:
        why = "`" + qry_expr_text(e) + "` is not text known at build time";
        return false;
    }
}

} // namespace

bool qry_hole_alts(const QExpr& e, const QScope& sc, std::vector<QAlt>& alts, std::string& why)
{
    alts.clear();
    if (!alts_of(e, sc, alts, why))
    {
        alts.clear();
        return false;
    }
    return true;
}

//-----------------------------------------------------------------------------
// C++ for a value
//-----------------------------------------------------------------------------

namespace {

std::string cxx_std_string(const std::string& s)
{
    std::string out = "std::string(\"";
    for (unsigned char c : s)
    {
        switch (c)
        {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (c < 0x20 || c >= 0x7f)
            {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\%03o", c);
                out += buf;
            }
            else
                out += (char)c;
        }
    }
    out += "\", ";
    out += std::to_string(s.size());
    out += ")";
    return out;
}

} // namespace

std::string qry_cxx_cond(const QExpr& e, const QScope& sc);

std::string qry_cxx_value(const QExpr& e, const QScope& sc)
{
    char buf[64];
    switch (e.kind)
    {
    case QExprKind::Int:
        // The least int64 has no literal of its own: `-9223372036854775808`
        // is a minus applied to an unsigned literal, C4146 (an error under
        // /sdl) -- dilc review 2026-11-04h.
        return "int64_t(" + qry_int64_cxx(e.i) + ")";
    case QExprKind::Real:
        snprintf(buf, sizeof(buf), "%.17g", e.r);
        return buf[0] ? std::string("double(") + buf + ")" : "0.0";
    case QExprKind::Bool: return e.b ? "true" : "false";
    case QExprKind::Null: return "nullptr";
    case QExprKind::Str:  return cxx_std_string(unescape_plain(e.text));

    case QExprKind::Name:
        if (find_prop(sc, e.text))
            return "::dil::sql::qry::val(" + e.text + "_)";
        if (e.text == "table")
            return cxx_std_string(sc.table);
        return e.text;

    case QExprKind::Member:
        if (!sc.instance.empty() && e.text == sc.instance)
            return "DIL_QRY_READ(" + e.text + ", " + qry_read_tokens(e.member) + ")";
        if (find_enum(sc, e.text))
            return e.text + "::" + e.member;
        return "::dil::sql::qry::len(" + e.text + "_)";

    case QExprKind::Unary:
        if (e.text == "!")
            return "(!" + qry_cxx_cond(*e.a, sc) + ")";
        // An int's minus wraps (dil_sql_qry.h ineg): -INT64_MIN is undefined.
        if (qry_type_of(*e.a, sc, nullptr).k == QTy::Int)
            return "::dil::sql::qry::ineg(" + qry_cxx_value(*e.a, sc) + ")";
        return "(-" + qry_cxx_value(*e.a, sc) + ")";

    case QExprKind::Binary:
    {
        const std::string& op = e.text;
        if (op == "&&" || op == "||")
            return "(" + qry_cxx_cond(*e.a, sc) + " " + op + " " + qry_cxx_cond(*e.b2, sc) + ")";

        if (op == "==" || op == "!=")
        {
            // Against null: is it set?
            const bool a_null = e.a->kind == QExprKind::Null;
            const bool b_null = e.b2->kind == QExprKind::Null;
            if (a_null || b_null)
            {
                const QExpr& other = a_null ? *e.b2 : *e.a;
                std::string  has;
                if (other.kind == QExprKind::Name && find_prop(sc, other.text))
                    has = other.text + "_.has_value()";
                else if (other.kind == QExprKind::Member && !sc.instance.empty() &&
                         other.text == sc.instance)
                    has = "::dil::sql::qry::map::is_set(DIL_QRY_READ(" + other.text + ", " +
                          qry_read_tokens(other.member) + "))";
                else
                    has = "true";
                return op == "==" ? "(!" + has + ")" : "(" + has + ")";
            }
        }

        if (op == "/" || op == "%")
        {
            const QTy a = qry_type_of(*e.a, sc, nullptr);
            const QTy b = qry_type_of(*e.b2, sc, nullptr);
            if (a.k == QTy::Int && b.k == QTy::Int)
                return std::string("::dil::sql::qry::") + (op == "/" ? "idiv" : "imod") + "(" +
                       qry_cxx_value(*e.a, sc) + ", " + qry_cxx_value(*e.b2, sc) + ")";
            if (op == "/")
                return "::dil::sql::qry::rdiv(" + qry_cxx_value(*e.a, sc) + ", " +
                       qry_cxx_value(*e.b2, sc) + ")";
        }

        // Int +, - and * wrap (dil_sql_qry.h): on int64_t the plain operators
        // are undefined past its range.
        if (op == "+" || op == "-" || op == "*")
        {
            const QTy a = qry_type_of(*e.a, sc, nullptr);
            const QTy b = qry_type_of(*e.b2, sc, nullptr);
            if (a.k == QTy::Int && b.k == QTy::Int)
                return std::string("::dil::sql::qry::") + (op == "+" ? "iadd" : op == "-" ? "isub" : "imul") +
                       "(" + qry_cxx_value(*e.a, sc) + ", " + qry_cxx_value(*e.b2, sc) + ")";
        }

        return "(" + qry_cxx_value(*e.a, sc) + " " + op + " " + qry_cxx_value(*e.b2, sc) + ")";
    }

    case QExprKind::Ternary:
    {
        const QTy t = qry_type_of(e, sc, nullptr);
        std::string a = qry_cxx_value(*e.b2, sc);
        std::string b = qry_cxx_value(*e.c, sc);
        if (t.k == QTy::Real)
        {
            a = "double(" + a + ")";
            b = "double(" + b + ")";
        }
        return "(" + qry_cxx_cond(*e.a, sc) + " ? " + a + " : " + b + ")";
    }
    }
    return "0";
}

bool qry_reads_instance(const QExpr& e, const QScope& sc)
{
    if (sc.instance.empty())
        return false;
    if (e.kind == QExprKind::Member && e.text == sc.instance)
        return true;
    for (const QExprPtr* p : { &e.a, &e.b2, &e.c })
        if (*p && qry_reads_instance(**p, sc))
            return true;
    return false;
}

// A condition: an optional property on its own is true when it is set, and
// everything else is the bool it already is.
std::string qry_cxx_cond(const QExpr& e, const QScope& sc)
{
    if (e.kind == QExprKind::Name)
    {
        if (const QryProp* p = find_prop(sc, e.text))
            if (p->omit && p->type.kind != QType::Bool)
                return e.text + "_.has_value()";
    }
    return qry_cxx_value(e, sc);
}

} // namespace dilc
