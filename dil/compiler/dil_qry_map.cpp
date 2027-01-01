// dilc: what a query's rows go into.
//
// A query that returns rows (`returns: list` or `one`, or an `entity:` with no
// `returns:`) fills either the app's own class (`entity: native "app::Post"`) or
// a struct dilc writes from the columns the statement returns. Which column
// feeds which member is the `map` lines': `map natural` pairs a column with the
// member of its name (`map natural camel`: of its camelCase name), and
// `map column -> member` pairs one by hand, with `on null` and `via`. Lines run
// top to bottom; a later one wins over an earlier one for the same member; a
// column an explicit line names is not also taken by `map natural`.
//
// This pass turns the lines into a flat list of rules. For a query whose
// columns are known -- prepared, and no `*` in its select list -- the emitter
// writes each rule at the column's position. Otherwise the rules become a table
// the runtime matches against the statement's column names (dil_sql_qry.h).
//
// dilc does not parse the app's C++, so whether the entity has a member a
// `map natural` rule names is the C++ compiler's to say (setter, field, or
// neither -- and neither is not a mistake there); an explicit line has to find
// its member, and is a C++ error if it does not.

#include "dil_qry_ast.h"
#include "dil_cxx_names.h"

#include <ctype.h>

#include <algorithm>
#include <map>
#include <set>

namespace dilc {

namespace {

std::string lower_of(const std::string& s)
{
    std::string o = s;
    for (char& c : o)
        c = (char)tolower((unsigned char)c);
    return o;
}

std::string upper_of(const std::string& s)
{
    std::string o = s;
    for (char& c : o)
        c = (char)toupper((unsigned char)c);
    return o;
}

// The one list every front end shares (dil_cxx_names.h): why a name cannot be
// written into C++ as it is -- "a C++ keyword", a C macro (NULL), a type the
// generated code uses (size_t) -- or null.
const char* cxx_reserved(const std::string& s)
{
    return ::dil::cxx::why_reserved(s);
}
bool is_cxx_keyword(const std::string& s)
{
    return cxx_reserved(s) != nullptr;
}

bool usable_member(const std::string& s)
{
    return qry_is_identifier(s) && !is_cxx_keyword(s);
}

// What a literal is, in the words a message uses.
const char* literal_kind_name(QType k)
{
    switch (k)
    {
    case QType::Int:    return "an int";
    case QType::Real:   return "a real";
    case QType::Bool:   return "a bool";
    case QType::String: return "a string";
    case QType::Enum:   return "an enum value";
    default:            return "a list";
    }
}

const char* col_kind_name(QColType t)
{
    switch (t)
    {
    case QColType::Int:    return "an int";
    case QColType::Real:   return "a real";
    case QColType::Bool:   return "a bool";
    case QColType::String: return "a string";
    case QColType::Bytes:  return "bytes";
    }
    return "?";
}

// Whether an `on null` literal can stand in for a member of type `t` in a
// struct dilc writes: the same kind, or a whole number for a real.
bool on_null_fits(QType lit, QColType t)
{
    switch (t)
    {
    case QColType::Int:    return lit == QType::Int;
    case QColType::Real:   return lit == QType::Real || lit == QType::Int;
    case QColType::Bool:   return lit == QType::Bool;
    case QColType::String: return lit == QType::String;
    case QColType::Bytes:  return false;
    }
    return false;
}

} // namespace

std::string qry_camel(const std::string& s)
{
    std::string out;
    size_t      i = 0;
    while (i < s.size() && s[i] == '_')
        out += s[i++];
    bool started = false, up = false;
    for (; i < s.size(); ++i)
    {
        if (s[i] == '_')
        {
            up = started;
            continue;
        }
        out += (up ? (char)toupper((unsigned char)s[i]) : s[i]);
        started = true;
        up      = false;
    }
    return out;
}

bool qry_sets_before(const QryMapRuleOrder& a, const QryMapRuleOrder& b)
{
    if (a.natural != b.natural)
        return a.natural;
    if (a.natural)
        return a.column < b.column;
    if (a.order != b.order)
        return a.order < b.order;
    return a.column < b.column;
}

std::string qry_upper_camel(const std::string& member)
{
    std::string c = qry_camel(member);
    size_t      i = 0;
    while (i < c.size() && c[i] == '_')
        ++i;
    c = c.substr(i);
    if (c.empty())
        return "DilQryNone_";
    c[0] = (char)toupper((unsigned char)c[0]);
    return c;
}

std::string qry_write_tokens(const std::string& member)
{
    return member + ", " + qry_upper_camel(member);
}

std::string qry_read_tokens(const std::string& member)
{
    std::string lower = qry_camel(member);
    for (char& ch : lower)
        if (ch != '_')
        {
            ch = (char)tolower((unsigned char)ch);
            break;
        }
    if (lower == member)
        lower = "dil_qry_none_";   // the member's own getter is already tried
    return member + ", " + qry_upper_camel(member) + ", " + lower;
}

const char* qry_col_cxx(QColType t)
{
    switch (t)
    {
    case QColType::Int:    return "int64_t";
    case QColType::Real:   return "double";
    case QColType::Bool:   return "bool";
    case QColType::String: return "std::string";
    case QColType::Bytes:  return "std::vector<uint8_t>";
    }
    return "int64_t";
}

void qry_resolve_mapping(QryQuery& q, const QryMapContext& ctx, Diags& d)
{
    QryQuery::Mapping& m = q.mapping;
    m                    = QryQuery::Mapping();

    const QReturns ret = q.returns.set ? (QReturns)q.returns.v : QReturns::None;

    // An `entity:` of the block's own (or one it `use`s) says the query returns
    // rows. One a group hands down is a default, for the queries of the group
    // that do: with no `returns:`, the statement itself says whether it does.
    // A generated update, delete, insert or upsert that takes an `instance:` is
    // a writer: its `entity:` says what the instance is, not that rows come back
    // (dilc review 2026-10-19: the docs' own `instance:` + `where`/`set` blocks
    // were refused as "returns rows" unless the entity was a group default).
    const bool writer     = q.kind.set && q.kind.v != (int)QKind::Select && q.instance.set && !q.returning.set;
    const bool own_entity = q.entity.set && !q.entity_group_default && !writer;
    const bool implied    = q.entity.set && !q.returns.set && !writer &&
                         (own_entity ||
                          (q.checked.ran && q.checked.has_columns && !q.checked.columns.empty()));
    const bool rows = qreturns_is_rows(ret) || implied;

    // `list T` / `map K -> V`: values out of
    // the first columns, for C++ only. A group's `entity:` is a default they
    // ignore, as a scalar does.
    if (qreturns_is_values(ret))
    {
        const std::string what = "`returns: " + qreturns_text(q) + "` gives " +
                                 (ret == QReturns::Values ? "the first column of each row"
                                                          : "the first two columns of each row");
        if (own_entity)
            d.error(q.entity.loc, q.name + ": `entity:` says what rows go into, and " + what +
                                      ", not rows; take the `entity:` out, or say `returns: list`");
        if (!q.maps.empty())
            d.error(q.maps[0].loc, q.name + ": `map` says which column goes into which member, and " + what +
                                       " as values; take the `map` lines out");
        if (q.into_model.set)
            d.error(q.into_model.loc, q.name + ": `into model` takes rows, and " + what +
                                          ", which only C++ reads; say `returns: list` with an entity");
        const size_t need = ret == QReturns::Values ? 1 : 2;
        if (q.checked.ran && q.checked.has_columns && q.checked.columns.size() < need)
            d.error(q.returns.loc, q.name + ": " + what + ", and its statement returns " +
                                       std::to_string(q.checked.columns.size()) + " column" +
                                       (q.checked.columns.size() == 1 ? "" : "s") +
                                       (q.checked.columns.empty() ? " (an INSERT, UPDATE or DELETE has none "
                                                                    "unless it says RETURNING)"
                                                                  : ""));
        // The emitted run() expects the one column count the build saw, so the
        // forms have to agree -- as they have to for rows (dilc review pass 2,
        // 2026-10-18).
        if (q.checked.ran && !q.checked.columns_agree)
            d.error(q.returns.loc, q.name + ": " + what + ", and the forms its {{ }} holes write "
                                       "return different columns (" + q.checked.columns_differ +
                                       "); the emitted run() expects one shape, so make the forms "
                                       "alike");
        return;
    }

    // A scalar reads the first column by position, as values do: the forms
    // must agree on the columns (dilc review pass 2, 2026-10-18).
    if (qreturns_is_scalar(ret) && q.checked.ran && !q.checked.columns_agree)
    {
        d.error(q.returns.loc, q.name + ": `returns: " + qreturns_text(q) + "`, and the forms its "
                                   "{{ }} holes write return different columns (" +
                                   q.checked.columns_differ + "); the emitted run() expects one "
                                   "shape, so make the forms alike");
        return;
    }

    if (own_entity && !rows)
    {
        d.error(q.entity.loc, "`entity:` says what rows go into, and this query says `returns: " +
                                  std::string(qreturns_name(ret)) +
                                  "`, which returns none; use `returns: list` or `returns: one`, "
                                  "or take the `entity:` out");
        return;
    }
    if (!q.maps.empty() && !rows)
    {
        d.error(q.maps[0].loc, "`map` says how the columns of a row go into an entity, and this "
                               "query returns no rows: add `returns: list` or `returns: one`");
        return;
    }
    // `into model` puts the rows of a list into a model, which a scalar, an
    // `exists` or a single row has none of.
    if (q.into_model.set && (!rows || (qreturns_is_rows(ret) ? ret : QReturns::List) != QReturns::List))
    {
        d.error(q.into_model.loc, q.name + ": `into model` takes the rows of a list, and this query " +
                                      (rows ? "returns one row (`returns: one`)"
                                            : "returns no rows (`returns: " + std::string(qreturns_name(ret)) + "`)") +
                                      "; use `returns: list`");
        return;
    }
    if (q.into_model.set && q.entity.set && q.entity_boxed)
    {
        d.error(q.into_model.loc, q.name + ": `into model` copies each row into a model, and `boxed` "
                                      "rows are std::unique_ptr, which cannot be copied; take `boxed` "
                                      "off, or fill the model from C++");
        return;
    }
    if (q.model_key.set && !q.into_model.set)
        d.error(q.model_key.loc, q.name + ": `key` belongs to an `into model` line");
    if (!rows)
        return;

    m.rows      = true;
    m.shape     = qreturns_is_rows(ret) ? ret : QReturns::List;
    m.generated = !q.entity.set;
    m.entity    = q.entity.set ? q.entity.v : "Row";

    const Loc  at      = q.returns.set ? q.returns.loc : q.entity.loc;
    const bool checked = q.checked.ran && q.checked.has_columns;

    if (q.checked.ran)
    {
        if (q.checked.has_columns && q.checked.columns.empty())
        {
            d.error(at, q.name + " returns rows, and its statement returns no columns (an INSERT, "
                                 "UPDATE or DELETE has none unless it says RETURNING)");
            return;
        }
        if (!q.checked.columns_agree)
        {
            d.error(at, q.name + " returns rows, and the forms its {{ }} holes write return "
                                 "different columns (" + q.checked.columns_differ +
                                 "): a row payload has one shape. Make the forms alike, or say "
                                 "`unchecked` and map by name");
            return;
        }
    }
    if (m.generated && !checked)
    {
        d.error(at, q.name + " returns rows into a struct dilc writes from the columns of its "
                             "statement, and this query is not checked so dilc does not know them; "
                             "name the app's own class with `entity: native \"app::Row\"`");
        return;
    }
    m.fixed = checked && !q.checked.has_star;

    // A compound SELECT: SQLite reports the first arm's column for each result
    // column, so a type and a NULL another arm brings are invisible (dilc review
    // 2026-10-19, user's decision): every column says its type.
    if (checked && q.checked.compound)
    {
        bool said = false;
        for (const QryQuery::ResultCol& c : q.checked.columns)
            if (!c.has_suffix)
            {
                d.error(at, q.name + ": the column `" + c.name + "` of a compound SELECT (UNION, EXCEPT or "
                                     "INTERSECT) has no type of its own -- SQLite reports the first SELECT's "
                                     "column, whatever the others hold -- so say it: `AS \"" + c.name +
                                     ":int\"` (int, real, string, bool or bytes; add ? for one that may be "
                                     "NULL)");
                said = true;
            }
        if (said)
            return;
    }

    // ---- the names a rule can start from --------------------------------
    std::vector<std::string> names;   // spelled once, result columns first
    std::set<std::string>    have;
    if (checked)
        for (const QryQuery::ResultCol& c : q.checked.columns)
            if (have.insert(upper_of(c.name)).second)
                names.push_back(c.name);
    for (const std::string& n : ctx.known)
        if (have.insert(upper_of(n)).second)
            names.push_back(n);

    std::set<std::string> explicit_cols;
    for (const QryMap& mp : q.maps)
        if (mp.kind == QryMap::Column)
            explicit_cols.insert(upper_of(mp.column));

    std::vector<QryMap> lines = q.maps;
    if (lines.empty())
    {
        QryMap n;
        n.kind = QryMap::Natural;
        n.loc  = q.loc;
        lines.push_back(n);
    }

    bool bad = false;
    for (size_t li = 0; li < lines.size(); ++li)
    {
        const QryMap& mp = lines[li];
        if (mp.kind != QryMap::Column)
        {
            for (const std::string& n : names)
            {
                if (explicit_cols.count(upper_of(n)))
                    continue;
                const std::string member = mp.kind == QryMap::NaturalCamel ? qry_camel(n) : n;
                if (!usable_member(member))
                    continue;
                QryQuery::MapRule r;
                r.column  = lower_of(n);
                r.member  = member;
                r.natural = true;
                r.order   = (int)li;
                r.loc     = mp.loc;
                m.rules.push_back(std::move(r));
            }
            continue;
        }

        if (!usable_member(mp.member))
        {
            d.error(mp.loc, "`" + mp.member + "` cannot be a member's name: " +
                                (is_cxx_keyword(mp.member) ? std::string("it is ") + cxx_reserved(mp.member)
                                                           : std::string("it is not an identifier")));
            bad = true;
            continue;
        }
        if (m.fixed)
        {
            bool found = false;
            for (const QryQuery::ResultCol& c : q.checked.columns)
                found = found || upper_of(c.name) == upper_of(mp.column);
            if (!found)
            {
                std::vector<std::string> cols;
                for (const QryQuery::ResultCol& c : q.checked.columns)
                    cols.push_back(c.name);
                d.error(mp.loc, "`map " + mp.column + " -> " + mp.member + "`: the query returns no "
                                "column called " + mp.column + did_you_mean(mp.column, cols));
                bad = true;
                continue;
            }
        }
        if (mp.has_on_null && mp.on_null.kind == QType::Enum)
        {
            const QryEnum* e = nullptr;
            if (ctx.enums)
                for (const QryEnum& x : *ctx.enums)
                    if (x.name == mp.on_null_enum)
                        e = &x;
            bool ok = false;
            if (e)
                for (const QryEnumValue& v : e->values)
                    ok = ok || v.name == mp.on_null.text;
            if (!ok)
            {
                d.error(mp.loc, "`on null " + mp.on_null_enum + "." + mp.on_null.text + "`: " +
                                    (e ? mp.on_null_enum + " has no such value"
                                       : "there is no enum called " + mp.on_null_enum));
                bad = true;
                continue;
            }
        }
        if (m.generated && !mp.via.empty())
        {
            d.error(mp.loc, "`via` converts into a member of the app's own class, and this query has no "
                            "`entity:`, so dilc would have to guess the member's type; name the class "
                            "with `entity: native \"...\"`");
            bad = true;
            continue;
        }
        QryQuery::MapRule r;
        r.column       = lower_of(mp.column);
        r.member       = mp.member;
        r.order        = (int)li;
        r.has_on_null  = mp.has_on_null;
        r.on_null      = mp.on_null;
        r.on_null_enum = mp.on_null_enum;
        r.via          = mp.via;
        r.loc          = mp.loc;
        m.rules.push_back(std::move(r));
    }
    if (bad)
        return;

    std::map<std::string, int> member_ids;
    for (size_t i = 0; i < m.rules.size(); ++i)
    {
        QryQuery::MapRule& r = m.rules[i];
        r.slot               = (int)i;
        auto it              = member_ids.find(r.member);
        if (it == member_ids.end())
            it = member_ids.emplace(r.member, (int)member_ids.size()).first;
        r.member_id = it->second;
    }

    // ---- against the columns the build knows -----------------------------
    // Which rule lands on which column, with the ones that lose a member to a
    // later line taken out (the runtime does the same for a by-name query).
    struct Hit
    {
        int rule, column;
    };
    std::vector<Hit> hits;
    if (checked)
    {
        for (size_t ci = 0; ci < q.checked.columns.size(); ++ci)
            for (size_t ri = 0; ri < m.rules.size(); ++ri)
                if (m.rules[ri].column == lower_of(q.checked.columns[ci].name))
                    hits.push_back({ (int)ri, (int)ci });
        // Two result columns with one name -- `SELECT a.id, b.id` -- land on
        // one rule, and the later column quietly feeds the member. Said out
        // loud, naming both (dilc review pass 2, 2026-10-18).
        std::set<int> said_twice;
        for (size_t i = 0; i < hits.size(); ++i)
            for (size_t j = i + 1; j < hits.size(); ++j)
            {
                const QryQuery::MapRule& a = m.rules[hits[i].rule];
                const QryQuery::MapRule& b = m.rules[hits[j].rule];
                if (a.member_id != b.member_id || a.order != b.order ||
                    hits[i].column == hits[j].column || !said_twice.insert(a.member_id).second)
                    continue;
                d.warn(at, q.name + ": the statement returns a column called `" +
                               q.checked.columns[hits[i].column].name + "` twice (column " +
                               std::to_string(hits[i].column + 1) + " and column " +
                               std::to_string(hits[j].column + 1) + "), and " + a.member +
                               " takes the last one; alias one of them (`AS other_name`) if "
                               "both are wanted");
            }
        std::vector<Hit> kept;
        for (size_t i = 0; i < hits.size(); ++i)
        {
            const QryQuery::MapRule& a = m.rules[hits[i].rule];
            bool                     beaten = false;
            for (size_t j = 0; j < hits.size() && !beaten; ++j)
            {
                if (j == i)
                    continue;
                const QryQuery::MapRule& b = m.rules[hits[j].rule];
                if (b.member_id == a.member_id &&
                    (b.order > a.order || (b.order == a.order && hits[j].column > hits[i].column)))
                    beaten = true;
            }
            if (!beaten)
                kept.push_back(hits[i]);
        }
        hits = kept;
    }

    for (const Hit& h : hits)
    {
        m.hit_rules.push_back(h.rule);
        m.hit_at.push_back(h.column);
    }

    // ---- a struct dilc writes ---------------------------------------------
    if (m.generated)
    {
        std::set<std::string> seen;
        bool                  refused = false;

        // A column that is to be a member and has no name a member can have:
        // `count(*)`, `a || b`. (Where `map` lines say which columns go in,
        // the others are left out on purpose.)
        bool any_natural = q.maps.empty();
        for (const QryMap& mp : q.maps)
            any_natural = any_natural || mp.kind != QryMap::Column;
        if (any_natural)
            for (const QryQuery::ResultCol& c : q.checked.columns)
            {
                if (usable_member(c.name) || explicit_cols.count(upper_of(c.name)))
                    continue;
                d.error(at, q.name + ": the column `" + c.raw + "` cannot be a member of the struct "
                                    "dilc writes: " +
                                (is_cxx_keyword(c.name) ? std::string("it is ") + cxx_reserved(c.name)
                                                        : std::string("it is not an identifier")) +
                                ". Give it an alias that says its type: `AS \"name:int\"` (int, real, "
                                "string, bool or bytes; add ? for one that may be NULL), or map it "
                                "with a `map` line");
                refused = true;
            }
        for (const Hit& h : hits)
        {
            const QryQuery::MapRule&       r = m.rules[h.rule];
            const QryQuery::ResultCol&     c = q.checked.columns[h.column];
            if (!c.type_known)
            {
                d.error(at, q.name + ": the type of the column `" + c.name + "` is not known -- it is "
                                    "not a plain column of a table with a type -- so dilc cannot write "
                                    "a member for it. Say it in the query: `AS \"" + c.name +
                                    ":int\"` (int, real, string, bool or bytes; add ? for one that "
                                    "may be NULL), or use `entity: native`");
                refused = true;
                continue;
            }
            // `on null` into the member dilc writes: the literal has to be one
            // that type takes, or the .cpp holds on_null(std::string("none"))
            // read into an int64_t (dilc review 2026-10-19).
            if (r.has_on_null && !on_null_fits(r.on_null.kind, c.type))
            {
                d.error(r.loc, q.name + ": `map " + r.column + " -> " + r.member + " on null ...`: the member is " +
                                   col_kind_name(c.type) + ", and the `on null` value is " +
                                   literal_kind_name(r.on_null.kind));
                refused = true;
                continue;
            }
            if (!seen.insert(r.member).second)
                continue;
            QryQuery::GenMember g;
            g.name     = r.member;
            g.type     = c.type;
            g.optional = c.nullable && !r.has_on_null;
            m.members.push_back(std::move(g));
        }
        if (refused)
            return;
        if (m.members.empty())
            d.error(at, q.name + ": no column of the query goes into a member of the struct (the "
                                 "`map` lines take none of them)");

        // The key names a member of a row dilc wrote, so it is checked here; the
        // app's own class is the C++ compiler's to check.
        if (q.model_key.set)
        {
            bool found = false;
            std::vector<std::string> members;
            for (const QryQuery::GenMember& g : m.members)
            {
                found = found || g.name == q.model_key.v;
                members.push_back(g.name);
            }
            if (!found)
                d.error(q.model_key.loc, q.name + ": `key \"" + q.model_key.v + "\"` is not a member of the "
                                         "row dilc writes" + did_you_mean(q.model_key.v, members));
        }
    }
}

} // namespace dilc
