EDITS = [
(r'''#include "dil_qry_ast.h"

#include <ctype.h>''', r'''#include "dil_qry_ast.h"
#include "dil_cxx_names.h"

#include <ctype.h>'''),
(r'''bool is_identifier(const std::string& s)
{
    if (s.empty() || (s[0] >= '0' && s[0] <= '9'))
        return false;
    for (char c : s)
        if (!(isalnum((unsigned char)c) || c == '_'))
            return false;
    return true;
}

bool is_cxx_keyword(const std::string& s)
{
    static const char* const kWords[] = {
        "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "break",
        "case", "catch", "char", "char8_t", "char16_t", "char32_t", "class", "compl", "concept",
        "const", "consteval", "constexpr", "constinit", "const_cast", "continue", "co_await",
        "co_return", "co_yield", "decltype", "default", "delete", "do", "double", "dynamic_cast",
        "else", "enum", "explicit", "export", "extern", "false", "float", "for", "friend", "goto",
        "if", "inline", "int", "long", "mutable", "namespace", "new", "noexcept", "not", "not_eq",
        "nullptr", "operator", "or", "or_eq", "private", "protected", "public", "register",
        "reinterpret_cast", "requires", "return", "short", "signed", "sizeof", "static",
        "static_assert", "static_cast", "struct", "switch", "template", "this", "thread_local",
        "throw", "true", "try", "typedef", "typeid", "typename", "union", "unsigned", "using",
        "virtual", "void", "volatile", "wchar_t", "while", "xor", "xor_eq"
    };
    for (const char* w : kWords)
        if (s == w)
            return true;
    return false;
}

bool usable_member(const std::string& s)
{
    return is_identifier(s) && !is_cxx_keyword(s);
}''', r'''// The one keyword list every front end shares (dil_cxx_names.h).
bool is_cxx_keyword(const std::string& s)
{
    return ::dil::cxx::is_keyword(s);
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
}'''),
(r'''    const bool own_entity = q.entity.set && !q.entity_group_default;
    const bool implied    = q.entity.set && !q.returns.set &&
                         (own_entity ||
                          (q.checked.ran && q.checked.has_columns && !q.checked.columns.empty()));''', r'''    // A generated update, delete, insert or upsert that takes an `instance:` is
    // a writer: its `entity:` says what the instance is, not that rows come back
    // (dilc review 2026-10-19: the docs' own `instance:` + `where`/`set` blocks
    // were refused as "returns rows" unless the entity was a group default).
    const bool writer     = q.kind.set && q.kind.v != (int)QKind::Select && q.instance.set && !q.returning.set;
    const bool own_entity = q.entity.set && !q.entity_group_default && !writer;
    const bool implied    = q.entity.set && !q.returns.set && !writer &&
                         (own_entity ||
                          (q.checked.ran && q.checked.has_columns && !q.checked.columns.empty()));'''),
(r'''    m.fixed = checked && !q.checked.has_star;''', r'''    m.fixed = checked && !q.checked.has_star;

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
    }'''),
(r'''            if (!seen.insert(r.member).second)
                continue;
            QryQuery::GenMember g;''', r'''            // `on null` into the member dilc writes: the literal has to be one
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
            QryQuery::GenMember g;'''),
]
