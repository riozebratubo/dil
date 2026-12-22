// dilc: the .qry parser.
//
// Recursive descent over the tokens the shared lexer produced. A .qry is
// blocks of `name: value` settings and keyword lines (`property`, `require`,
// `use`, and inside a Database `table`, `column`, `function`, `collation`),
// so like .req's this is a flat loop over keywords, with one exception: the
// conditions and holes, which dil_qry_expr.cpp reads.
//
// Errors are reported through Diags and the item is skipped to the next line
// that starts with a keyword, so one mistyped line does not cascade.

#include "dil_qry_ast.h"

#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <set>

namespace dilc {

const char* qcol_type_name(QColType t)
{
    switch (t)
    {
    case QColType::Int:    return "int";
    case QColType::Real:   return "real";
    case QColType::String: return "string";
    case QColType::Bool:   return "bool";
    case QColType::Bytes:  return "bytes";
    }
    return "?";
}

const char* qreturns_name(QReturns r)
{
    switch (r)
    {
    case QReturns::None:         return "none";
    case QReturns::ScalarInt:    return "scalar int";
    case QReturns::ScalarReal:   return "scalar real";
    case QReturns::ScalarString: return "scalar string";
    case QReturns::ScalarBool:   return "scalar bool";
    case QReturns::List:         return "list";
    case QReturns::One:          return "one";
    case QReturns::Exists:       return "exists";
    case QReturns::Changes:      return "changes";
    case QReturns::Values:       return "list T";
    case QReturns::Pairs:        return "map K -> V";
    }
    return "?";
}

const char* qkind_name(QKind k)
{
    switch (k)
    {
    case QKind::Select: return "select";
    case QKind::Insert: return "insert";
    case QKind::Update: return "update";
    case QKind::Upsert: return "upsert";
    case QKind::Delete: return "delete";
    }
    return "?";
}

bool qreturns_is_scalar(QReturns r)
{
    return r == QReturns::ScalarInt || r == QReturns::ScalarReal || r == QReturns::ScalarString ||
           r == QReturns::ScalarBool;
}

bool qreturns_is_rows(QReturns r)
{
    return r == QReturns::List || r == QReturns::One;
}

bool qreturns_is_values(QReturns r)
{
    return r == QReturns::Values || r == QReturns::Pairs;
}

std::string qreturns_text(const QryQuery& q)
{
    const QReturns r = q.returns.set ? (QReturns)q.returns.v : QReturns::None;
    if (r == QReturns::Values)
        return std::string("list ") + qcol_type_name(q.values_type) + (q.values_optional ? "?" : "");
    if (r == QReturns::Pairs)
        return std::string("map ") + qcol_type_name(q.values_key) + " -> " + qcol_type_name(q.values_type) +
               (q.values_optional ? "?" : "");
    return qreturns_name(r);
}

namespace {

// A string literal's escapes, which the lexer left alone.
std::string unescape(const std::string& raw)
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
        // Any other backslash is the SQL's own (`LIKE '%\_%' ESCAPE '\'`,
        // `'C:\Users'`): it stays (dilc review 2026-10-19, user's decision).
        default:
            out += '\\';
            out += c;
            break;
        }
    }
    return out;
}

// The keywords an item starts with, for finding the next one after an error.
bool starts_item(const std::string& s)
{
    static const char* const kWords[] = { "id",        "database", "table",   "query",   "returns",
                                          "unchecked", "use",      "property", "require", "source",
                                          "connection", "versions", "column",  "function", "collation",
                                          "force",     "Migration", "version", "sql",
                                          "ensure",    "Baseline",  "allow",
                                          "entity",    "map",     "kind",    "where",
                                          "set",       "order",   "limit",   "offset",
                                          "instance",  "instances", "conflict", "into",
                                          "returning", "unique" };
    for (const char* w : kWords)
        if (s == w)
            return true;
    return false;
}

class Parser
{
public:
    Parser(const std::vector<Token>& toks, Diags& d)
        : t_(toks)
        , d_(d)
    {
    }

    QryFile run()
    {
        QryFile f;
        f_ = &f;

        for (;;)
        {
            eat_semis();
            if (at_end())
                break;

            if (is_ident("native") && peek().kind == Tok::Raw)
            {
                next();
                NativeBlock nb;
                nb.line = cur().loc.line;
                nb.text = cur().text;
                f.natives.push_back(nb);
                if (!f.native.empty())
                    f.native += "\n";
                f.native += cur().text;
                next();
                continue;
            }

            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "a .qry is a list of blocks; expected a block name");
                next();
                continue;
            }

            if (is_ident("enum"))
            {
                parse_enum(f);
                continue;
            }

            if (is_ident("Database") && next_is_punct("{"))
            {
                const Loc loc = cur().loc;
                next();
                next();
                QryDatabase db;
                db.loc = loc;
                parse_database(db);
                f.databases.push_back(std::move(db));
                continue;
            }

            QryQuery q;
            q.loc  = cur().loc;
            q.name = cur().text;
            next();

            if (!eat_punct("{"))
            {
                err(q.loc, "expected { after the block name " + q.name);
                skip_to_block_end();
                continue;
            }

            std::vector<QryQuery> nested;
            parse_body(q, &nested, /*top*/ true);

            if (nested.empty())
            {
                f.queries.push_back(std::move(q));
                continue;
            }

            // A group: a namespace, and defaults for what is inside it.
            QryGroup g;
            g.loc      = q.loc;
            g.name     = q.name;
            g.database = q.database;
            g.table    = q.table;
            g.entity   = q.entity;
            g.entity_boxed = q.entity_boxed;
            if (!q.uses.empty() || !q.props.empty() || !q.requires.empty() || !q.maps.empty() ||
                q.id.set || q.sql_text.set || q.returns.set || q.unchecked || q.kind.set ||
                !q.wheres.empty() || !q.sets.empty() || q.where_all || q.order.set || q.limit.set ||
                q.offset.set || q.instance.set || q.conflict.set ||
                // `returning` and `into model` used to slip through here and
                // vanish silently (dilc review 2026-10-18).
                q.returning.set || q.into_model.set)
                err(q.loc, q.name + " holds blocks, so it is a group, and a group carries "
                                    "defaults only (`table:`, `database:` and `entity:`); put what "
                                    "queries share in a block of its own and `use` it");
            for (QryQuery& n : nested)
            {
                n.group = q.name;
                f.queries.push_back(std::move(n));
            }
            f.groups.push_back(std::move(g));
        }
        return f;
    }

private:
    //-- the token stream -----------------------------------------------------

    const Token& cur() const { return t_[i_ < t_.size() ? i_ : t_.size() - 1]; }
    const Token& peek(size_t n = 1) const
    {
        const size_t at = i_ + n;
        return t_[at < t_.size() ? at : t_.size() - 1];
    }
    bool at_end() const { return cur().kind == Tok::End; }
    void next() { if (i_ + 1 < t_.size()) ++i_; }

    bool is_ident(const char* s) const { return cur().kind == Tok::Ident && cur().text == s; }
    bool is_punct(const char* s) const { return cur().kind == Tok::Punct && cur().text == s; }
    bool next_is_punct(const char* s) const
    {
        return peek().kind == Tok::Punct && peek().text == s;
    }

    bool eat_ident(const char* s)
    {
        if (!is_ident(s))
            return false;
        next();
        return true;
    }
    bool eat_punct(const char* s)
    {
        if (!is_punct(s))
            return false;
        next();
        return true;
    }
    void eat_semis()
    {
        while (is_punct(";"))
            next();
    }

    void err(Loc loc, const std::string& msg) { d_.error(loc, msg); }

    void skip_item()
    {
        // Past whatever is at the cursor, then to the next thing that looks
        // like the start of an item, or the end of the block.
        // A nested block (`Name {`) is a place to stop too: walking into it
        // made its query the group's own and its `}` close the group (dilc
        // review 2026-10-19).
        if (!at_end() && !is_punct("}") && !(cur().kind == Tok::Ident && next_is_punct("{")))
        {
            if (is_punct("{"))
                skip_braced();
            else
                next();
        }
        for (;;)
        {
            while (!at_end() && !is_punct("}") && !is_punct(";") && !is_punct("{") &&
                   !(cur().kind == Tok::Ident && (starts_item(cur().text) || next_is_punct("{"))))
                next();
            // A `{` with no name before it opens nothing this parser reads: past it.
            if (!is_punct("{"))
                break;
            skip_braced();
        }
    }

    // From a `{` past its matching `}`.
    void skip_braced()
    {
        int depth = 0;
        while (!at_end())
        {
            if (is_punct("{"))
                ++depth;
            else if (is_punct("}") && --depth == 0)
            {
                next();
                return;
            }
            next();
        }
    }

    void skip_to_block_end()
    {
        int depth = 0;
        while (!at_end())
        {
            if (is_punct("{"))
                ++depth;
            else if (is_punct("}"))
            {
                if (depth == 0)
                    break;
                --depth;
            }
            next();
        }
        eat_punct("}");
    }

    //-- pieces ---------------------------------------------------------------

    bool string_value(std::string& out)
    {
        if (cur().kind != Tok::String)
        {
            err(cur().loc, "expected a quoted string");
            return false;
        }
        out = unescape(cur().text);
        next();
        return true;
    }

    // A `...` template string where SQL with binds goes: the lexer rewrites
    // its {x} into escaped braces, so every bind would be lost (dilc review
    // 2026-10-19). True (with the error) when it is one.
    bool backtick_sql(const char* what)
    {
        if (cur().kind != Tok::String || cur().quote != '`')
            return false;
        err(cur().loc, std::string(what) + " is written in \"...\" or '...': a `...` string reads its {x} "
                                           "as literal braces, so its binds would be lost");
        return true;
    }

    // A name written bare or quoted.
    bool name_value(std::string& out, const char* what)
    {
        if (cur().kind == Tok::Ident)
        {
            out = cur().text;
            next();
            return true;
        }
        if (cur().kind == Tok::String)
        {
            out = unescape(cur().text);
            next();
            return true;
        }
        err(cur().loc, std::string("expected ") + what);
        return false;
    }

    bool colon_after(const std::string& kw, Loc loc, const char* example)
    {
        if (eat_punct(":"))
            return true;
        err(loc, "a setting is written `" + kw + ": value`" + (example ? std::string(", such as ") + example : ""));
        return false;
    }

    template <class T>
    void set_once(QOpt<T>& into, const T& v, Loc loc, const std::string& kw)
    {
        if (into.set)
            err(loc, "`" + kw + ":` is said twice in this block (it was said on line " +
                         std::to_string(into.loc.line) + ")");
        into.put(v, loc);
    }

    //-- enum -----------------------------------------------------------------

    void parse_enum(QryFile& f)
    {
        QryEnum e;
        e.loc = cur().loc;
        next();   // enum
        if (cur().kind != Tok::Ident)
        {
            err(cur().loc, "expected the enum's name");
            skip_to_block_end();
            return;
        }
        e.name = cur().text;
        next();
        if (!eat_punct("{"))
        {
            err(e.loc, "expected { after enum " + e.name);
            skip_to_block_end();
            return;
        }

        int64_t nextv = 0;
        // The line the last value ended on, while no comma has come since:
        // two values need a comma or a line break between them (`enum E { A B
        // }` used to read as three values; dilc review 2026-10-19).
        int  last_line = -1;
        bool maxed     = false;   // nextv is past INT64_MAX
        for (;;)
        {
            eat_semis();
            if (at_end())
            {
                err(e.loc, "unterminated enum " + e.name);
                break;
            }
            if (eat_punct("}"))
                break;
            if (eat_punct(","))
            {
                last_line = -1;
                continue;
            }
            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "an enum holds names, separated by commas");
                next();
                continue;
            }
            if (last_line == cur().loc.line)
                err(cur().loc, "the values of an enum are separated by commas: `" + e.name +
                                   " { A, B }` (or one per line)");
            QryEnumValue v;
            v.loc  = cur().loc;
            v.name = cur().text;
            next();
            if (eat_punct("="))
            {
                bool    neg = eat_punct("-");
                int64_t n   = 0;
                if (cur().kind != Tok::Number || !cur().is_int)
                {
                    err(cur().loc, "an enum value's number is a whole number");
                    continue;
                }
                if (cur().unit != Unit::None)
                {
                    err(cur().loc, "an enum value's number has no unit");
                    next();
                    continue;
                }
                if (!qry_whole_number(cur(), neg, n))
                {
                    err(cur().loc, "an enum value's number is a whole number a 64-bit int can hold");
                    next();
                    continue;
                }
                nextv            = n;
                v.explicit_value = true;
                last_line        = cur().loc.line;
                next();
            }
            else
                last_line = v.loc.line;
            if (maxed && !v.explicit_value)
                err(v.loc, v.name + " has no number: the value before it is the largest a 64-bit int "
                                    "holds; give it one (`" + v.name + " = 0`)");
            v.value = nextv;
            maxed   = nextv == INT64_MAX;
            if (!maxed)
                ++nextv;
            e.values.push_back(std::move(v));
        }
        f.enums.push_back(std::move(e));
    }

    //-- properties -----------------------------------------------------------

    bool prop_type(QTypeRef& out)
    {
        if (cur().kind != Tok::Ident)
        {
            err(cur().loc, "expected a property type: int, real, bool, string, list<...> or an enum");
            return false;
        }
        const std::string s = cur().text;
        if (s == "list")
        {
            const Loc loc = cur().loc;
            next();
            if (!eat_punct("<") || cur().kind != Tok::Ident)
            {
                err(loc, "a list is written list<int>, list<real> or list<string>");
                return false;
            }
            const std::string e = cur().text;
            next();
            if (!eat_punct(">"))
            {
                err(loc, "expected > to close the list's type");
                return false;
            }
            if (e == "int")         out.kind = QType::IntList;
            else if (e == "real")   out.kind = QType::RealList;
            else if (e == "string") out.kind = QType::StringList;
            else
            {
                err(loc, "a list<" + e + "> is not one this layer binds: list<int>, list<real> or "
                             "list<string>");
                return false;
            }
            return true;
        }
        next();
        if (s == "int")         out.kind = QType::Int;
        else if (s == "real")   out.kind = QType::Real;
        else if (s == "bool")   out.kind = QType::Bool;
        else if (s == "string") out.kind = QType::String;
        else
        {
            out.kind = QType::Enum;   // sema checks that it is one
            out.en   = s;
        }
        return true;
    }

    bool literal(QType kind, const std::string& en, QLiteral& out)
    {
        out.kind = kind;
        switch (kind)
        {
        case QType::Int:
        case QType::Real:
        {
            const bool neg = eat_punct("-");
            if (cur().kind != Tok::Number)
            {
                err(cur().loc, std::string(kind == QType::Int ? "an int" : "a real") + " default is a number");
                return false;
            }
            if (kind == QType::Int && !cur().is_int)
            {
                err(cur().loc, "an int default is a whole number");
                return false;
            }
            if (cur().unit != Unit::None)
            {
                err(cur().loc, "a number here has no unit");
                return false;
            }
            char    buf[48];
            int64_t whole = 0;
            if (kind == QType::Int && !qry_whole_number(cur(), neg, whole))
            {
                // The double the lexer read wraps or rounds past here (dilc
                // review 2026-10-19; the .req parser refuses the same).
                err(cur().loc, "an int default is a whole number a 64-bit int can hold");
                return false;
            }
            if (kind == QType::Int)
                snprintf(buf, sizeof(buf), "%lld", (long long)whole);
            else
                snprintf(buf, sizeof(buf), "%.17g", neg ? -cur().num : cur().num);
            out.text = buf;
            next();
            return true;
        }
        case QType::Bool:
            if (is_ident("true") || is_ident("false"))
            {
                out.text = cur().text;
                next();
                return true;
            }
            err(cur().loc, "a bool default is true or false");
            return false;
        case QType::String:
            return string_value(out.text);
        case QType::Enum:
        {
            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "an enum default is one of its values: " + en + ".Value");
                return false;
            }
            const std::string first = cur().text;
            const Loc         loc   = cur().loc;
            next();
            if (!eat_punct(".") || cur().kind != Tok::Ident)
            {
                err(loc, "an enum default is written " + en + ".Value");
                return false;
            }
            if (first != en)
            {
                err(loc, "this property is a " + en + ", and " + first + " is not it");
                return false;
            }
            out.text = cur().text;
            next();
            return true;
        }
        default:
        {
            // A list.
            if (!eat_punct("["))
            {
                err(cur().loc, "a list default is a list: [1, 2]");
                return false;
            }
            const QType el = qtype_elem(kind);
            if (eat_punct("]"))
                return true;
            for (;;)
            {
                QLiteral one;
                if (!literal(el, en, one))
                    return false;
                out.items.push_back(one);
                if (eat_punct(","))
                    continue;
                if (eat_punct("]"))
                    return true;
                err(cur().loc, "expected , or ] in a list default");
                return false;
            }
        }
        }
        return false;
    }

    void parse_property(QryQuery& q)
    {
        QryProp p;
        p.loc = cur().loc;
        next();   // property

        if (!prop_type(p.type))
        {
            skip_item();
            return;
        }
        if (cur().kind != Tok::Ident)
        {
            err(cur().loc, "expected the property's name");
            skip_item();
            return;
        }
        p.name = cur().text;
        p.loc  = cur().loc;
        next();

        static const char* const kReserved[] = { "and", "or", "not", "true", "false", "null", "table" };
        for (const char* w : kReserved)
            if (p.name == w)
            {
                err(p.loc, "`" + p.name + "` cannot be a property's name in a .qry (it is a word "
                               "the expressions use)");
                skip_item();
                return;
            }

        const Loc colon_loc = cur().loc;
        if (eat_punct(":"))
        {
            // `property int x:` and the line ends: the next item is not the
            // default -- report the colon's line, and leave the item alone.
            if (at_end() || is_punct("}") ||
                (cur().loc.line != colon_loc.line &&
                 cur().kind == Tok::Ident && (starts_item(cur().text) || next_is_punct("{"))))
            {
                err(colon_loc, "`property " + (p.type.kind == QType::Enum ? p.type.en : std::string(qtype_name(p.type.kind))) + " " + p.name +
                                   ":` is followed by its default value, or `null` for one that may be "
                                   "left unset");
                return;
            }
            if (is_ident("null"))
            {
                p.omit = true;
                next();
            }
            else
            {
                p.has_default = true;
                if (!literal(p.type.kind, p.type.en, p.def))
                {
                    skip_item();
                    return;
                }
            }
        }
        q.props.push_back(std::move(p));
    }

    //-- require --------------------------------------------------------------

    void parse_require(QryQuery& q)
    {
        QryRequire r;
        r.loc = cur().loc;
        next();   // require

        size_t   from = i_;
        size_t   to   = i_;
        QExprPtr e    = qry_parse_expr(t_, from, to, d_, *f_);
        if (!e)
        {
            i_ = to;
            skip_item();
            return;
        }
        i_ = to;
        r.cond = e;
        r.text = qry_expr_text(*e);
        if (cur().kind != Tok::String)
        {
            err(cur().loc, "a `require` says why it failed: require <condition> \"<message>\"");
            skip_item();
            return;
        }
        r.message = unescape(cur().text);
        next();
        q.requires.push_back(std::move(r));
    }

    //-- map ------------------------------------------------------------------

    // `on null <literal>`: a number, a string, true/false or Enum.Value.
    bool on_null_literal(QryMap& m)
    {
        const bool neg    = is_punct("-");
        const Token& lead = neg ? peek() : cur();
        if (lead.kind == Tok::Number)
            return literal(lead.is_int ? QType::Int : QType::Real, "", m.on_null);
        if (neg)
        {
            err(cur().loc, "a `-` here goes before a number");
            return false;
        }
        if (cur().kind == Tok::String)
            return literal(QType::String, "", m.on_null);
        if (is_ident("true") || is_ident("false"))
            return literal(QType::Bool, "", m.on_null);
        if (cur().kind == Tok::Ident && peek().kind == Tok::Punct && peek().text == ".")
        {
            m.on_null_enum = cur().text;
            return literal(QType::Enum, m.on_null_enum, m.on_null);
        }
        err(cur().loc, "`on null` is followed by a value: a number, a string, true, false or "
                       "Enum.Value");
        return false;
    }

    // `column -> member [on null <value>] [via "app::Codec"]`
    bool parse_map_column(QryQuery& q)
    {
        QryMap m;
        m.kind = QryMap::Column;
        m.loc  = cur().loc;
        if (cur().kind != Tok::Ident && cur().kind != Tok::String)
        {
            err(cur().loc, "a `map` line is `map natural`, `map natural camel` or `map column -> "
                           "member`");
            return false;
        }
        m.column = cur().kind == Tok::String ? unescape(cur().text) : cur().text;
        next();
        if (!eat_punct("->"))
        {
            err(cur().loc, "expected -> after the column `" + m.column + "`: `map " + m.column +
                               " -> member`");
            return false;
        }
        if (cur().kind != Tok::Ident)
        {
            err(cur().loc, "expected the member the column goes into");
            return false;
        }
        m.member = cur().text;
        next();
        if (is_punct("."))
        {
            err(cur().loc, "`map " + m.column + " -> " + m.member + ".`...: a map target is one "
                               "member name; a nested member is not mapped -- map a member of the "
                               "entity itself, and fill the inner one from it in C++");
            return false;
        }
        bool has_via = false;
        for (;;)
        {
            if (is_ident("on") && peek().kind == Tok::Ident && peek().text == "null")
            {
                if (m.has_on_null)
                    err(cur().loc, "`on null` is said twice on this line");
                next();
                next();
                if (!on_null_literal(m))
                    return false;
                m.has_on_null = true;
                continue;
            }
            if (is_ident("via"))
            {
                if (has_via)
                    err(cur().loc, "`via` is said twice on this line");
                next();
                if (!string_value(m.via))
                    return false;
                if (m.via.empty())
                {
                    err(cur().loc, "`via` names a class: `via \"app::Codec\"`");
                    return false;
                }
                has_via = true;
                continue;
            }
            break;
        }
        q.maps.push_back(std::move(m));
        return true;
    }

    void parse_map(QryQuery& q, Loc loc)
    {
        if (is_ident("natural"))
        {
            QryMap m;
            m.loc  = loc;
            m.kind = QryMap::Natural;
            next();
            if (is_ident("camel"))
            {
                m.kind = QryMap::NaturalCamel;
                next();
            }
            q.maps.push_back(std::move(m));
            return;
        }
        if (eat_punct("{"))
        {
            for (;;)
            {
                eat_semis();
                if (at_end())
                {
                    err(loc, "unterminated `map {`");
                    return;
                }
                if (eat_punct("}"))
                    return;
                if (!parse_map_column(q))
                    skip_item();
            }
        }
        if (!parse_map_column(q))
            skip_item();
    }

    //-- generated statements -------------------------------------------------

    // `limit: 20` or `limit: count` (an int property).
    bool parse_limit_value(QryLimit& out, const std::string& kw)
    {
        if (cur().kind == Tok::Number)
        {
            if (!cur().is_int || cur().num < 0 || cur().unit != Unit::None)
            {
                err(cur().loc, "`" + kw + ":` is a whole number, zero or more, or an int property");
                return false;
            }
            if (!qry_whole_number(cur(), false, out.value))
            {
                err(cur().loc, "`" + kw + ":` is a whole number a 64-bit int can hold");
                return false;
            }
            next();
            return true;
        }
        if (cur().kind == Tok::Ident)
        {
            out.is_prop = true;
            out.prop    = cur().text;
            next();
            return true;
        }
        err(cur().loc, "`" + kw + ":` is a whole number, zero or more, or the name of an int property");
        return false;
    }

    // `where "cond" [when expr]` and `where all`.
    void parse_where(QryQuery& q, Loc loc)
    {
        if (is_ident("all"))
        {
            next();
            if (q.where_all)
                err(loc, "`where all` is said twice");
            q.where_all     = true;
            q.where_all_loc = loc;
            return;
        }
        if (cur().kind != Tok::String)
        {
            err(cur().loc, "`where` is `where \"user_id = {userId}\"`, with `when <condition>` after "
                           "it to make it conditional -- or `where all`");
            skip_item();
            return;
        }
        if (backtick_sql("a `where`"))
        {
            skip_item();
            return;
        }
        QryClause    c;
        const Token& s = cur();
        c.loc          = loc;
        c.text         = s.text;
        const bool ok  = qry_parse_template(s.text, s.loc, /*holes*/ false, &d_, *f_, c.frag, nullptr,
                                           nullptr);
        next();
        if (is_ident("when"))
        {
            next();
            size_t   from = i_;
            size_t   to   = i_;
            QExprPtr e    = qry_parse_expr(t_, from, to, d_, *f_);
            i_            = to;
            if (!e)
            {
                skip_item();
                return;
            }
            c.when      = e;
            c.when_text = qry_expr_text(*e);
        }
        if (ok)
            q.wheres.push_back(std::move(c));
    }

    // `set "text = {text}"`.
    void parse_set(QryQuery& q, Loc loc)
    {
        if (cur().kind != Tok::String)
        {
            err(cur().loc, "`set` is `set \"text = {text}\"`: an assignment, with binds");
            skip_item();
            return;
        }
        if (backtick_sql("a `set`"))
        {
            skip_item();
            return;
        }
        QryClause    c;
        const Token& s = cur();
        c.loc          = loc;
        c.text         = s.text;
        const bool ok  = qry_parse_template(s.text, s.loc, /*holes*/ false, &d_, *f_, c.frag, nullptr,
                                           nullptr);
        next();
        if (ok)
            q.sets.push_back(std::move(c));
    }

    // Everything a generated statement says. True when `kw` was one of them.
    bool parse_generated(QryQuery& q, const std::string& kw, Loc loc)
    {
        if (kw == "where")
        {
            parse_where(q, loc);
            return true;
        }
        if (kw == "set")
        {
            parse_set(q, loc);
            return true;
        }
        if (kw == "kind")
        {
            if (!colon_after(kw, loc, "`kind: select`"))
            {
                skip_item();
                return true;
            }
            const char* const kKinds[] = { "select", "insert", "update", "upsert", "delete" };
            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "`kind:` is select, insert, update, upsert or delete");
                skip_item();
                return true;
            }
            int which = -1;
            for (int i = 0; i < 5; ++i)
                if (cur().text == kKinds[i])
                    which = i;
            if (which < 0)
            {
                err(cur().loc, "\"" + cur().text + "\" is not a kind of statement to generate: select, "
                                   "insert, update, upsert or delete");
                skip_item();
                return true;
            }
            next();
            set_once(q.kind, which, loc, kw);
            q.has_query = true;
            return true;
        }
        if (kw == "order")
        {
            if (!colon_after(kw, loc, "`order: \"id DESC\"`"))
            {
                skip_item();
                return true;
            }
            if (cur().kind != Tok::String)
            {
                err(cur().loc, "`order:` is a quoted string of SQL: what follows ORDER BY");
                skip_item();
                return true;
            }
            if (backtick_sql("`order:`"))
            {
                skip_item();
                return true;
            }
            const Token& s = cur();
            QTemplate    tmpl;
            const bool   ok = qry_parse_template(s.text, s.loc, /*holes*/ true, &d_, *f_, tmpl, nullptr,
                                               nullptr);
            const std::string plain = unescape(s.text);
            next();
            set_once(q.order, plain, loc, kw);
            if (ok)
                q.order_tmpl = std::move(tmpl);
            else
                q.order_tmpl.clear();
            return true;
        }
        if (kw == "limit" || kw == "offset")
        {
            if (!colon_after(kw, loc, kw == "limit" ? "`limit: 20`" : "`offset: skip`"))
            {
                skip_item();
                return true;
            }
            QryLimit v;
            if (!parse_limit_value(v, kw))
            {
                skip_item();
                return true;
            }
            set_once(kw == "limit" ? q.limit : q.offset, v, loc, kw);
            return true;
        }
        if (kw == "instance" || kw == "instances")
        {
            if (!colon_after(kw, loc, "`instance: post`"))
            {
                skip_item();
                return true;
            }
            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "`" + kw + ":` names the row, as the `require` lines call it: `" + kw +
                                   ": post`");
                skip_item();
                return true;
            }
            if (q.instance.set)
                err(loc, "a query has one `instance:` or `instances:` (it was said on line " +
                             std::to_string(q.instance.loc.line) + ")");
            q.instance.put(cur().text, loc);
            q.instance_many = kw == "instances";
            next();
            // `instances: posts as post`: the row's own name.
            if (cur().kind == Tok::Ident && cur().text == "as")
            {
                const Loc as_loc = cur().loc;
                next();
                if (cur().kind != Tok::Ident)
                {
                    err(cur().loc, "`as` names one row, as the `require` lines and binds call it: `" + kw +
                                       ": " + q.instance.v + " as row`");
                    skip_item();
                    return true;
                }
                q.instance_as.put(cur().text, as_loc);
                next();
            }
            return true;
        }
        if (kw == "returning")
        {
            // `returning "id, created_at"`: no colon, as `where "..."` has none.
            const Loc at = loc;
            std::string v;
            if (cur().kind == Tok::Punct && cur().text == ":")
            {
                err(cur().loc, "`returning` takes no colon, as `where` and `set` do not: `returning \"id, created_at\"`");
                next();
            }
            if (!string_value(v))
            {
                skip_item();
                return true;
            }
            std::vector<std::string> cols;
            std::string              one;
            auto flush = [&]() {
                size_t a = 0, b = one.size();
                while (a < b && (one[a] == ' ' || one[a] == '\t'))
                    ++a;
                while (b > a && (one[b - 1] == ' ' || one[b - 1] == '\t'))
                    --b;
                if (b > a)
                    cols.push_back(one.substr(a, b - a));
                one.clear();
            };
            for (char c : v)
            {
                if (c == ',')
                    flush();
                else
                    one += c;
            }
            flush();
            if (cols.empty())
            {
                err(at, "`returning` names the columns a write hands back: `returning \"id, created_at\"`");
                return true;
            }
            if (q.returning.set)
                err(at, "a query has one `returning` line (it was said on line " +
                            std::to_string(q.returning.loc.line) + ")");
            q.returning.put(v, at);
            q.returning_cols = cols;
            return true;
        }
        if (kw == "conflict")
        {
            if (!colon_after(kw, loc, "`conflict: \"id\"`"))
            {
                skip_item();
                return true;
            }
            std::string v;
            if (!string_value(v))
            {
                skip_item();
                return true;
            }
            std::vector<std::string> cols;
            std::string              cur_col;
            auto flush = [&]() {
                size_t a = 0, b = cur_col.size();
                while (a < b && (cur_col[a] == ' ' || cur_col[a] == '\t'))
                    ++a;
                while (b > a && (cur_col[b - 1] == ' ' || cur_col[b - 1] == '\t'))
                    --b;
                if (b > a)
                    cols.push_back(cur_col.substr(a, b - a));
                cur_col.clear();
            };
            for (char c : v)
            {
                if (c == ',')
                    flush();
                else
                    cur_col += c;
            }
            flush();
            if (cols.empty())
            {
                err(loc, "`conflict:` names the columns a conflict is looked for on: `conflict: \"a, b\"`");
                return true;
            }
            set_once(q.conflict, v, loc, kw);
            q.conflict_cols = cols;
            return true;
        }
        return false;
    }

    //-- a block --------------------------------------------------------------

    void parse_body(QryQuery& q, std::vector<QryQuery>* nested, bool top)
    {
        for (;;)
        {
            eat_semis();
            if (at_end())
            {
                err(q.loc, "unterminated block " + q.name);
                return;
            }
            if (eat_punct("}"))
                return;

            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "expected a declaration inside " + q.name);
                skip_item();
                continue;
            }

            const std::string kw  = cur().text;
            const Loc         loc = cur().loc;

            // A block inside a block: `Name {`.
            if (next_is_punct("{") && !starts_item(kw))
            {
                if (!nested || !top)
                {
                    err(loc, "blocks nest one level: a group holds queries, and a query holds "
                             "no blocks");
                    next();
                    next();
                    skip_to_block_end();
                    continue;
                }
                QryQuery n;
                n.loc  = loc;
                n.name = kw;
                next();
                next();
                parse_body(n, nullptr, false);
                nested->push_back(std::move(n));
                continue;
            }

            next();

            if (kw == "into")
            {
                if (!eat_ident("model"))
                {
                    err(cur().loc, "`into` takes `model \"<C++ expression>\"`: into model "
                                   "\"app::recent_posts()\" key \"id\"");
                    skip_item();
                    continue;
                }
                std::string expr;
                if (!string_value(expr))
                {
                    skip_item();
                    continue;
                }
                if (expr.find_first_not_of(" \t") == std::string::npos)
                {
                    err(loc, "`into model` names the model as a C++ expression, and this one is empty");
                    continue;
                }
                set_once(q.into_model, expr, loc, "into");
                if (is_ident("key"))
                {
                    const Loc key_loc = cur().loc;
                    next();
                    std::string key;
                    if (!string_value(key))
                    {
                        skip_item();
                        continue;
                    }
                    if (!qry_is_identifier(key))
                    {
                        err(key_loc, "`key` names a member of the row: `key \"id\"`");
                        continue;
                    }
                    q.model_key.put(key, key_loc);
                }
                continue;
            }

            if (kw == "id")
            {
                if (!colon_after(kw, loc, "`id: getPosts`"))
                {
                    skip_item();
                    continue;
                }
                std::string v;
                if (!name_value(v, "an id"))
                {
                    skip_item();
                    continue;
                }
                set_once(q.id, v, loc, kw);
                continue;
            }

            if (kw == "database")
            {
                if (!colon_after(kw, loc, "`database: library`"))
                {
                    skip_item();
                    continue;
                }
                std::string v;
                if (!name_value(v, "the id of a Database"))
                {
                    skip_item();
                    continue;
                }
                set_once(q.database, v, loc, kw);
                continue;
            }

            if (kw == "table")
            {
                if (!colon_after(kw, loc, "`table: \"posts\"`"))
                {
                    skip_item();
                    continue;
                }
                std::string v;
                if (!name_value(v, "a table's name"))
                {
                    skip_item();
                    continue;
                }
                set_once(q.table, v, loc, kw);
                continue;
            }

            if (kw == "query")
            {
                if (!colon_after(kw, loc, "`query: \"SELECT ...\"`"))
                {
                    skip_item();
                    continue;
                }
                if (cur().kind != Tok::String)
                {
                    err(cur().loc, "a query is a quoted string of SQL");
                    skip_item();
                    continue;
                }
                if (backtick_sql("a query"))
                {
                    skip_item();
                    continue;
                }
                const Token& s = cur();
                QTemplate    tmpl;
                const bool   ok = qry_parse_template(s.text, s.loc, /*holes*/ true, &d_, *f_, tmpl,
                                                   nullptr, nullptr);
                std::string plain = unescape(s.text);
                next();
                if (q.sql_text.set)
                    err(loc, "`query:` is said twice in this block (it was said on line " +
                                 std::to_string(q.sql_text.loc.line) + ")");
                q.sql_text.put(plain, loc);
                q.has_query = true;
                if (ok)
                    q.tmpl = std::move(tmpl);
                else
                    q.tmpl.clear();
                continue;
            }

            if (kw == "returns")
            {
                if (!colon_after(kw, loc, "`returns: scalar int`"))
                {
                    skip_item();
                    continue;
                }
                if (cur().kind != Tok::Ident)
                {
                    err(cur().loc, "`returns:` is `list`, `one`, `exists`, `changes`, or `scalar` "
                                   "with a type");
                    skip_item();
                    continue;
                }
                const std::string shape = cur().text;
                const Loc         sloc  = cur().loc;
                next();

                // `list T[?]` and `map K -> V[?]`: `list`
                // alone is still rows.
                auto value_type = [&](QColType& t) {
                    if (cur().kind != Tok::Ident)
                        return false;
                    const std::string& n = cur().text;
                    if (n == "int")         t = QColType::Int;
                    else if (n == "real")   t = QColType::Real;
                    else if (n == "string") t = QColType::String;
                    else if (n == "bool")   t = QColType::Bool;
                    else if (n == "bytes")  t = QColType::Bytes;
                    else                    return false;
                    next();
                    return true;
                };
                if (shape == "list" && value_type(q.values_type))
                {
                    q.values_optional = eat_punct("?");
                    set_once(q.returns, (int)QReturns::Values, loc, kw);
                    continue;
                }
                // A word after `list` on the same line that is not the next
                // statement's keyword was meant as a value type: committing
                // rows and reporting the leftover word far away never named
                // `returns:` (dilc review 2026-10-18).
                static const std::set<std::string> kBlockKw = {
                    "allow",    "boxed",   "collation", "column",    "conflict", "connection",
                    "database", "ensure",  "entity",    "force",     "function", "id",
                    "instance", "instances", "into",    "kind",      "limit",    "map",
                    "offset",   "order",   "property",  "query",     "require",  "returning",
                    "returns",  "set",     "source",    "sql",       "table",    "unchecked",
                    "use",      "version", "versions",  "where",
                };
                if (shape == "list" && cur().kind == Tok::Ident && cur().loc.line == sloc.line &&
                    !kBlockKw.count(cur().text))
                {
                    err(cur().loc, "`returns: list " + cur().text + "`: `" + cur().text +
                                   "` is not a value type; `list` alone returns the rows, and "
                                   "`list int|real|string|bool|bytes` returns one column's values");
                    skip_item();
                    continue;
                }
                if (shape == "map")
                {
                    if (!value_type(q.values_key))
                    {
                        err(cur().loc, "`returns: map` takes a key and a value type: `map string -> "
                                       "string`, the first two columns (int, real, string, bool or bytes)");
                        skip_item();
                        continue;
                    }
                    if (eat_punct("?"))
                    {
                        err(sloc, "a map's key cannot be optional: a NULL key reads as the type's zero");
                        skip_item();
                        continue;
                    }
                    if (!eat_punct("->") || !value_type(q.values_type))
                    {
                        err(cur().loc, "`returns: map K -> V`: expected -> and the value's type (int, real, "
                                       "string, bool or bytes, with ? for one that may be NULL)");
                        skip_item();
                        continue;
                    }
                    q.values_optional = eat_punct("?");
                    set_once(q.returns, (int)QReturns::Pairs, loc, kw);
                    continue;
                }
                if (shape != "scalar")
                {
                    int r = -1;
                    if (shape == "list")         r = (int)QReturns::List;
                    else if (shape == "one")     r = (int)QReturns::One;
                    else if (shape == "exists")  r = (int)QReturns::Exists;
                    else if (shape == "changes") r = (int)QReturns::Changes;
                    else if (shape == "none")    r = (int)QReturns::None;
                    if (r < 0)
                    {
                        err(sloc, "`" + shape + "` is not a result shape; `returns:` is `list`, `one`, "
                                      "`exists`, `changes`, `none`, `scalar int`, `scalar real`, "
                                      "`scalar string`, `scalar bool`, `list T` or `map K -> V`");
                        skip_item();
                        continue;
                    }
                    set_once(q.returns, r, loc, kw);
                    continue;
                }
                if (cur().kind != Tok::Ident)
                {
                    err(cur().loc, "`scalar` takes a type: int, real, string or bool");
                    skip_item();
                    continue;
                }
                const std::string ty = cur().text;
                int               r  = -1;
                if (ty == "int")         r = (int)QReturns::ScalarInt;
                else if (ty == "real")   r = (int)QReturns::ScalarReal;
                else if (ty == "string") r = (int)QReturns::ScalarString;
                else if (ty == "bool")   r = (int)QReturns::ScalarBool;
                if (r < 0)
                {
                    err(cur().loc, "\"" + ty + "\" is not a scalar type: int, real, string or bool");
                    skip_item();
                    continue;
                }
                next();
                set_once(q.returns, r, loc, kw);
                continue;
            }

            if (kw == "entity")
            {
                if (!colon_after(kw, loc, "`entity: native \"app::Post\"`"))
                {
                    skip_item();
                    continue;
                }
                if (!eat_ident("native"))
                {
                    err(cur().loc, "`entity:` is `native \"app::Post\"`, the app's own class; leave "
                                   "it out and dilc writes a struct from the query's columns");
                    skip_item();
                    continue;
                }
                std::string v;
                if (!string_value(v))
                {
                    skip_item();
                    continue;
                }
                if (v.empty())
                {
                    err(loc, "`entity: native` names a class");
                    continue;
                }
                // `boxed`: each row on the heap, as std::unique_ptr<T>.
                const bool boxed = eat_ident("boxed");
                set_once(q.entity, v, loc, kw);
                q.entity_boxed = boxed;   // a second `entity:` is an error; it says the whole of it
                continue;
            }

            if (kw == "map")
            {
                parse_map(q, loc);
                continue;
            }

            if (parse_generated(q, kw, loc))
                continue;

            if (kw == "unchecked")
            {
                if (q.unchecked)
                    err(loc, "`unchecked` is said twice");
                q.unchecked     = true;
                q.unchecked_loc = loc;
                continue;
            }

            if (kw == "use")
            {
                if (cur().kind != Tok::Ident)
                {
                    err(cur().loc, "`use` names a block");
                    skip_item();
                    continue;
                }
                QryUse u;
                u.loc  = loc;
                u.name = cur().text;
                next();
                if (is_punct(".") && peek().kind == Tok::Ident)
                {
                    next();
                    u.name += "." + cur().text;
                    next();
                }
                q.uses.push_back(u);
                continue;
            }

            if (kw == "property")
            {
                --i_;   // parse_property eats the keyword itself
                parse_property(q);
                continue;
            }

            if (kw == "require")
            {
                --i_;
                parse_require(q);
                continue;
            }

            if (kw == "boxed")
            {
                err(loc, "`boxed` goes after the class an entity names -- `entity: native \"app::Post\" "
                         "boxed` -- and a query with no `entity:` fills a struct dilc writes, which is a "
                         "plain value");
                skip_item();
                continue;
            }

            err(loc, "`" + kw + "` is not something a query block declares (a block has `id:`, "
                         "`database:`, `table:`, `query:` or `kind:`, `returns:`, `entity:`, `map`, "
                         "`where`, `set`, `order:`, `limit:`, `offset:`, `instance:`, `conflict:`, "
                         "`unchecked`, `use`, `property` and `require`)");
            skip_item();
        }
    }

    //-- Database -------------------------------------------------------------

    void parse_migration(QryDatabase& db)
    {
        QryMigration m;
        m.loc = cur().loc;
        next();   // Migration
        if (!eat_punct("{"))
        {
            err(m.loc, "expected { after Migration");
            skip_item();
            return;
        }
        bool has_version = false, has_sql = false;
        for (;;)
        {
            eat_semis();
            if (at_end())
            {
                err(m.loc, "unterminated Migration");
                return;
            }
            if (eat_punct("}"))
                break;
            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "a Migration holds `version:`, `sql:` and `ensure column` lines");
                next();
                continue;
            }
            const std::string kw  = cur().text;
            const Loc         loc = cur().loc;
            if (kw == "ensure")
            {
                if (has_sql)
                    err(loc, "an `ensure column` goes before the migration's `sql:`: it runs first, "
                             "so the sql can use the column");
                QryEnsureColumn e;
                if (parse_ensure(e))
                    m.ensures.push_back(std::move(e));
                continue;
            }
            next();
            if (!eat_punct(":"))
            {
                err(loc, "a Migration's `" + kw + "` is written `" + kw + ": value`");
                continue;
            }
            if (kw == "version")
            {
                if (cur().kind != Tok::Number || !cur().is_int || cur().num < 1)
                {
                    err(cur().loc, "a migration's version is a whole number from 1");
                    next();
                    continue;
                }
                if (has_version)
                    err(loc, "a Migration has one version");
                if (!qry_whole_number(cur(), false, m.version))
                {
                    err(cur().loc, "a migration's version is a whole number a 64-bit int can hold");
                    next();
                    continue;
                }
                has_version = true;
                next();
            }
            else if (kw == "sql")
            {
                if (cur().kind != Tok::String)
                {
                    err(cur().loc, "a migration's `sql:` is a quoted string");
                    next();
                    continue;
                }
                if (has_sql)
                    err(loc, "a Migration has one `sql:`");
                m.sql   = unescape(cur().text);
                has_sql = true;
                next();
            }
            else
                err(loc, "a Migration holds `version:`, `sql:` and `ensure column` lines, not `" + kw + "`");
        }
        if (!has_version)
            err(m.loc, "a Migration needs a `version:`");
        if (!has_sql && m.ensures.empty())
            err(m.loc, "a Migration needs its `sql:` (or `ensure column` lines)");
        if (has_version && (has_sql || !m.ensures.empty()))
            db.migrations.push_back(std::move(m));
    }

    // `ensure column table.column "decl"`, the cursor on `ensure`.
    bool parse_ensure(QryEnsureColumn& e)
    {
        e.loc = cur().loc;
        next();   // ensure
        if (!eat_ident("column"))
        {
            err(cur().loc, "`ensure` is written `ensure column table.column \"TEXT DEFAULT ''\"`");
            skip_item();
            return false;
        }
        if (cur().kind != Tok::Ident || peek().kind != Tok::Punct || peek().text != "." ||
            peek(2).kind != Tok::Ident)
        {
            err(cur().loc, "`ensure column` names the column as table.column");
            skip_item();
            return false;
        }
        e.table = cur().text;
        next();
        next();   // .
        e.column = cur().text;
        next();
        if (cur().kind != Tok::String)
        {
            err(cur().loc, "after `ensure column " + e.table + "." + e.column +
                               "` comes its declaration, quoted: what ALTER TABLE ... ADD COLUMN " +
                               e.column + " is given, such as \"REAL DEFAULT 0\"");
            skip_item();
            return false;
        }
        e.decl = unescape(cur().text);
        next();
        return true;
    }

    // `Baseline { version: N; sql: "..."; allow extra column t.c }`.
    void parse_baseline(QryDatabase& db)
    {
        QryBaseline b;
        b.loc = cur().loc;
        next();   // Baseline
        if (!eat_punct("{"))
        {
            err(b.loc, "expected { after Baseline");
            skip_item();
            return;
        }
        bool has_version = false, has_sql = false;
        for (;;)
        {
            eat_semis();
            if (at_end())
            {
                err(b.loc, "unterminated Baseline");
                return;
            }
            if (eat_punct("}"))
                break;
            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "a Baseline holds `version:`, `sql:` and `allow extra` lines");
                next();
                continue;
            }
            const std::string kw  = cur().text;
            const Loc         loc = cur().loc;
            if (kw == "allow")
            {
                QryAllow a;
                if (parse_allow(a))
                    b.allows.push_back(std::move(a));
                continue;
            }
            if (kw == "ensure")
            {
                err(loc, "`ensure column` belongs in a Migration: a Baseline makes an empty file, "
                         "which has no columns to look for");
                skip_item();
                continue;
            }
            next();
            if (!eat_punct(":"))
            {
                err(loc, "a Baseline's `" + kw + "` is written `" + kw + ": value`");
                continue;
            }
            if (kw == "version")
            {
                if (cur().kind != Tok::Number || !cur().is_int || cur().num < 1)
                {
                    err(cur().loc, "a Baseline's version is a whole number from 1: the migration "
                                   "it stands for");
                    next();
                    continue;
                }
                if (has_version)
                    err(loc, "a Baseline has one version");
                if (!qry_whole_number(cur(), false, b.version))
                {
                    err(cur().loc, "a Baseline's version is a whole number a 64-bit int can hold");
                    next();
                    continue;
                }
                has_version = true;
                next();
            }
            else if (kw == "sql")
            {
                if (cur().kind != Tok::String)
                {
                    err(cur().loc, "a Baseline's `sql:` is a quoted string");
                    next();
                    continue;
                }
                if (has_sql)
                    err(loc, "a Baseline has one `sql:`");
                b.sql   = unescape(cur().text);
                has_sql = true;
                next();
            }
            else
                err(loc, "a Baseline holds `version:`, `sql:` and `allow extra` lines, not `" + kw + "`");
        }
        if (!has_version)
            err(b.loc, "a Baseline needs a `version:`, the migration whose schema it makes");
        if (!has_sql)
            err(b.loc, "a Baseline needs its `sql:`");
        if (db.has_baseline)
            err(b.loc, "a Database has one Baseline (the other is on line " +
                           std::to_string(db.baseline.loc.line) + ")");
        else if (has_version && has_sql)
        {
            db.baseline     = std::move(b);
            db.has_baseline = true;
        }
    }

    // `allow extra column t.c` / `allow extra index name` / `allow extra table t`.
    bool parse_allow(QryAllow& a)
    {
        a.loc = cur().loc;
        next();   // allow
        static const char* const kForm =
            "`allow` is written `allow extra column table.column`, `allow extra index name` or "
            "`allow extra table name`: something the migrated chain has and the Baseline does not";
        if (!eat_ident("extra") || cur().kind != Tok::Ident)
        {
            err(a.loc, kForm);
            skip_item();
            return false;
        }
        const std::string what = cur().text;
        next();
        if (cur().kind != Tok::Ident)
        {
            err(a.loc, kForm);
            skip_item();
            return false;
        }
        if (what == "column")
        {
            if (peek().kind != Tok::Punct || peek().text != "." || peek(2).kind != Tok::Ident)
            {
                err(cur().loc, "`allow extra column` names the column as table.column");
                skip_item();
                return false;
            }
            a.kind  = QryAllow::Column;
            a.table = cur().text;
            next();
            next();   // .
            a.name = cur().text;
            next();
            return true;
        }
        if (what == "index" || what == "table")
        {
            a.kind = what == "index" ? QryAllow::Index : QryAllow::Table;
            (what == "index" ? a.name : a.table) = cur().text;
            next();
            return true;
        }
        err(a.loc, kForm);
        skip_item();
        return false;
    }

    bool column_type(QColType& out)
    {
        if (cur().kind != Tok::Ident)
        {
            err(cur().loc, "expected a column type: int, real, string, bool or bytes");
            return false;
        }
        const std::string s = cur().text;
        if (s == "int")         out = QColType::Int;
        else if (s == "real")   out = QColType::Real;
        else if (s == "string") out = QColType::String;
        else if (s == "bool")   out = QColType::Bool;
        else if (s == "bytes")  out = QColType::Bytes;
        else
        {
            err(cur().loc, "\"" + s + "\" is not a column type: int, real, string, bool or bytes");
            return false;
        }
        next();
        return true;
    }

    void parse_table(QryDatabase& db)
    {
        QryTable t;
        t.loc = cur().loc;
        next();   // table
        if (cur().kind != Tok::Ident && cur().kind != Tok::String)
        {
            err(cur().loc, "expected the table's name");
            skip_to_block_end();
            return;
        }
        t.name = cur().kind == Tok::String ? unescape(cur().text) : cur().text;
        next();
        if (!eat_punct("{"))
        {
            err(t.loc, "expected { after table " + t.name);
            skip_to_block_end();
            return;
        }
        for (;;)
        {
            eat_semis();
            if (at_end())
            {
                err(t.loc, "unterminated table " + t.name);
                return;
            }
            if (eat_punct("}"))
                break;
            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "a table holds `column` lines, `source:`, `force` and `unchecked`");
                skip_item();
                continue;
            }
            const std::string kw  = cur().text;
            const Loc         loc = cur().loc;
            next();

            if (kw == "force")
            {
                t.force     = true;
                t.force_loc = loc;
                continue;
            }
            if (kw == "unchecked")
            {
                t.unchecked     = true;
                t.unchecked_loc = loc;
                continue;
            }
            if (kw == "source")
            {
                if (!colon_after(kw, loc, "`source: \"schema/app.db\"`"))
                {
                    skip_item();
                    continue;
                }
                std::string v;
                if (!string_value(v))
                {
                    skip_item();
                    continue;
                }
                set_once(t.source, v, loc, kw);
                continue;
            }
            if (kw == "column")
            {
                QryColumn c;
                c.loc = loc;
                if (!column_type(c.type))
                {
                    skip_item();
                    continue;
                }
                if (cur().kind != Tok::Ident && cur().kind != Tok::String)
                {
                    err(cur().loc, "expected the column's name");
                    skip_item();
                    continue;
                }
                c.name = cur().kind == Tok::String ? unescape(cur().text) : cur().text;
                c.loc  = cur().loc;
                next();
                for (;;)
                {
                    bool* attr = nullptr;
                    if (is_ident("key"))           attr = &c.key;
                    else if (is_ident("null"))     attr = &c.null;
                    else if (is_ident("default"))  attr = &c.has_default;
                    else if (is_ident("readonly")) attr = &c.readonly;
                    else if (is_ident("unique") && !next_is_punct("("))   attr = &c.unique;   // `unique (a, b)` is a line
                    else break;
                    if (*attr)
                        err(cur().loc, "`" + cur().text + "` is said twice on column " + c.name);
                    *attr = true;
                    next();
                }
                t.columns.push_back(std::move(c));
                continue;
            }
            if (kw == "unique")
            {
                // `unique (a, b)`: a UNIQUE index over those columns, which an
                // upsert's `conflict:` can name (dilc review 2026-10-19).
                QryUnique u;
                u.loc = loc;
                if (!eat_punct("("))
                {
                    err(loc, "`unique` in a table is `unique (a, b)`: the columns of a UNIQUE index "
                             "(one column says `unique` on its `column` line)");
                    skip_item();
                    continue;
                }
                bool ok = true;
                for (;;)
                {
                    if (cur().kind != Tok::Ident && cur().kind != Tok::String)
                    {
                        err(cur().loc, "`unique (a, b)` names columns of the table");
                        ok = false;
                        break;
                    }
                    u.columns.push_back(cur().kind == Tok::String ? unescape(cur().text) : cur().text);
                    next();
                    if (eat_punct(","))
                        continue;
                    if (eat_punct(")"))
                        break;
                    err(cur().loc, "expected , or ) in `unique (a, b)`");
                    ok = false;
                    break;
                }
                if (!ok)
                {
                    skip_item();
                    continue;
                }
                t.uniques.push_back(std::move(u));
                continue;
            }
            err(loc, "`" + kw + "` is not something a table declares (`column`, `unique`, `source:`, "
                         "`force`, `unchecked`)");
            skip_item();
        }
        db.tables.push_back(std::move(t));
    }

    void parse_database(QryDatabase& db)
    {
        for (;;)
        {
            eat_semis();
            if (at_end())
            {
                err(db.loc, "unterminated Database");
                return;
            }
            if (eat_punct("}"))
                return;
            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "expected a declaration inside Database");
                skip_item();
                continue;
            }
            const std::string kw  = cur().text;
            const Loc         loc = cur().loc;

            if (kw == "Migration" && next_is_punct("{"))
            {
                parse_migration(db);
                continue;
            }
            if (kw == "Baseline" && next_is_punct("{"))
            {
                parse_baseline(db);
                continue;
            }
            if (kw == "table")
            {
                parse_table(db);
                continue;
            }
            next();

            if (kw == "id")
            {
                if (!colon_after(kw, loc, "`id: library`"))
                {
                    skip_item();
                    continue;
                }
                std::string v;
                if (!name_value(v, "an id"))
                {
                    skip_item();
                    continue;
                }
                if (db.has_id)
                    err(loc, "a Database has one id");
                db.id     = v;
                db.id_loc = loc;
                db.has_id = true;
                continue;
            }
            if (kw == "connection")
            {
                if (!colon_after(kw, loc, "`connection: per_thread`"))
                {
                    skip_item();
                    continue;
                }
                if (cur().kind != Tok::Ident || (cur().text != "per_thread" && cur().text != "app"))
                {
                    err(cur().loc, "`connection:` is `app` (the default: run(db) takes the app's "
                                   "connection) or `per_thread`");
                    skip_item();
                    continue;
                }
                set_once(db.connection, cur().text, loc, kw);
                next();
                continue;
            }
            if (kw == "source")
            {
                if (!colon_after(kw, loc, "`source: \"schema/app.db\"`"))
                {
                    skip_item();
                    continue;
                }
                std::string v;
                if (!string_value(v))
                {
                    skip_item();
                    continue;
                }
                set_once(db.source, v, loc, kw);
                continue;
            }
            if (kw == "versions")
            {
                if (!colon_after(kw, loc, "`versions: table \"dil_schema\"`"))
                {
                    skip_item();
                    continue;
                }
                if (!eat_ident("table"))
                {
                    err(cur().loc, "`versions:` is `table \"name\"` (DIL's own table), or `table "
                                   "\"name\" column \"version\"` (the app's, read as its MAX); leave "
                                   "it out to keep the version in PRAGMA user_version");
                    skip_item();
                    continue;
                }
                std::string v;
                if (!string_value(v))
                {
                    skip_item();
                    continue;
                }
                set_once(db.versions_table, v, loc, kw);
                // `column "version"`: the table is the app's, the version its MAX.
                if (is_ident("column"))
                {
                    const Loc cloc = cur().loc;
                    next();
                    std::string c;
                    if (!string_value(c))
                    {
                        skip_item();
                        continue;
                    }
                    db.versions_column.put(c, cloc);
                }
                continue;
            }
            if (kw == "function")
            {
                QryFunction fn;
                fn.loc = loc;
                if (cur().kind != Tok::Ident)
                {
                    err(cur().loc, "expected the function's name: function name(2)");
                    skip_item();
                    continue;
                }
                fn.name = cur().text;
                next();
                if (!eat_punct("("))
                {
                    err(cur().loc, "a function is written function name(2): its number of "
                                   "arguments, or * for any");
                    skip_item();
                    continue;
                }
                if (eat_punct("*"))
                    fn.nargs = -1;
                else if (cur().kind == Tok::Number && cur().is_int)
                {
                    // SQLite takes at most 127 arguments (SQLITE_MAX_FUNCTION_ARG);
                    // `(int)1e12` used to wrap (dilc review 2026-10-19).
                    if (cur().num > 127 || cur().unit != Unit::None)
                    {
                        err(cur().loc, "a function takes 0 to 127 arguments, or * for any");
                        skip_item();
                        continue;
                    }
                    fn.nargs = (int)cur().num;
                    next();
                }
                else
                {
                    err(cur().loc, "the number of arguments, or * for any");
                    skip_item();
                    continue;
                }
                if (!eat_punct(")"))
                {
                    err(cur().loc, "expected ) after the number of arguments");
                    skip_item();
                    continue;
                }
                db.functions.push_back(std::move(fn));
                continue;
            }
            if (kw == "collation")
            {
                QryCollation c;
                c.loc = loc;
                if (cur().kind != Tok::Ident)
                {
                    err(cur().loc, "expected the collation's name");
                    skip_item();
                    continue;
                }
                c.name = cur().text;
                next();
                db.collations.push_back(std::move(c));
                continue;
            }
            err(loc, "`" + kw + "` is not something a Database declares (`id:`, `connection:`, "
                         "`source:`, `versions:`, `Migration`, `Baseline`, `table`, `function`, "
                         "`collation`)");
            skip_item();
        }
    }

    const std::vector<Token>& t_;
    size_t                    i_ = 0;
    Diags&                    d_;
    QryFile*                  f_ = nullptr;
};

} // namespace

QryFile qry_parse(const std::vector<Token>& toks, Diags& d)
{
    return Parser(toks, d).run();
}

} // namespace dilc
