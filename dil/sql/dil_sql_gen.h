// The text of the statements a .qry generates from a table's columns.
//
// A `kind: insert | upsert | update | delete` with no `set`/`where` lines is
// written from the columns a query pairs with its members or properties.
// Which columns there are can depend on the values
// (a key left out while it holds its default), so the statement is assembled at
// run time -- and dilc has to prepare every form it can come to at build time.
// Both go through the functions below, which is why this header has no
// dependency at all beyond <string> and <vector>: dilc includes it too, and a
// form dilc checked is the text the phone runs.
//
// Binds are numbered in the order the functions write them: for an update, the
// SET columns first and then the key's.
#pragma once

#include <string>
#include <vector>

namespace dil {
namespace sql {
namespace qry {
namespace gen {

// "name", with any quote in it doubled: an identifier that is safe to splice.
inline std::string quote(const std::string& ident)
{
    std::string o = "\"";
    for (char c : ident)
    {
        if (c == '"')
            o += '"';
        o += c;
    }
    return o + "\"";
}

namespace detail {

inline void join_names(std::string& out, const std::vector<std::string>& names)
{
    for (size_t i = 0; i < names.size(); ++i)
    {
        if (i)
            out += ", ";
        out += quote(names[i]);
    }
}

inline void join_marks(std::string& out, size_t from, size_t count)
{
    for (size_t i = 0; i < count; ++i)
    {
        if (i)
            out += ", ";
        out += '?';
        out += std::to_string(from + i);
    }
}

// `"a" = ?1, "b" = ?2` (a SET list), or with `sep` " AND " a condition; the
// marks start at `first`.
inline void join_assignments(std::string& out, const std::vector<std::string>& names, size_t first,
                             const char* sep = ", ")
{
    for (size_t i = 0; i < names.size(); ++i)
    {
        if (i)
            out += sep;
        out += quote(names[i]);
        out += " = ?";
        out += std::to_string(first + i);
    }
}

} // namespace detail

// INSERT INTO "t" ("a", "b") VALUES (?1, ?2); with no column at all, the row the
// database's own defaults make.
inline std::string insert_sql(const std::string& table, const std::vector<std::string>& cols)
{
    std::string s = "INSERT INTO " + quote(table);
    if (cols.empty())
        return s + " DEFAULT VALUES";
    s += " (";
    detail::join_names(s, cols);
    s += ") VALUES (";
    detail::join_marks(s, 1, cols.size());
    s += ")";
    return s;
}

// The same, and where a row with that key is already there, update it:
//   ... ON CONFLICT ("k") DO UPDATE SET "a" = excluded."a"
// Every written column is updated except the conflict target's and the table's
// own key (`keep`): a row found by another unique column keeps the key it has.
// When there is none left, the conflict does nothing. A `DEFAULT VALUES` insert
// has no place for the clause, so it stays a plain one.
inline std::string upsert_sql(const std::string& table, const std::vector<std::string>& cols,
                              const std::vector<std::string>& conflict,
                              const std::vector<std::string>& keep)
{
    std::string s = insert_sql(table, cols);
    if (cols.empty())
        return s;
    s += " ON CONFLICT (";
    detail::join_names(s, conflict);
    s += ")";
    std::string sets;
    for (const std::string& c : cols)
    {
        bool skip = false;
        for (const std::string& k : conflict)
            skip = skip || k == c;
        for (const std::string& k : keep)
            skip = skip || k == c;
        if (skip)
            continue;
        if (!sets.empty())
            sets += ", ";
        sets += quote(c) + " = excluded." + quote(c);
    }
    if (sets.empty())
        return s + " DO NOTHING";
    return s + " DO UPDATE SET " + sets;
}

// The same upsert for SQLite 3.22 -- Android 9's, the oldest an app built
// `SQLITE system` meets -- which has no ON CONFLICT clause (3.24).
// Same columns, same ?N numbering as upsert_sql(), so one set of binds serves:
//
//   * where the conflict updates nothing (DO NOTHING), one statement:
//       INSERT INTO "t" ("k", "a") SELECT ?1, ?2
//           WHERE NOT EXISTS (SELECT 1 FROM "t" WHERE "k" = ?1)
//     -- a NULL in the target never matches, as it never conflicts;
//   * otherwise two: `update_first` gets
//       UPDATE "t" SET "a" = ?2 WHERE "k" = ?1
//     and the INSERT returned is the plain one, run only when that UPDATE
//     changed no row. The runtime runs the pair in one savepoint, and binds
//     only the ?N the UPDATE has (a kept key need not be in it).
// `update_first` is left empty in the one-statement cases.
inline std::string upsert_sql_322(const std::string& table, const std::vector<std::string>& cols,
                                  const std::vector<std::string>& conflict,
                                  const std::vector<std::string>& keep, std::string& update_first)
{
    update_first.clear();
    if (cols.empty())
        return insert_sql(table, cols);

    auto mark = [&](const std::string& c) {
        for (size_t i = 0; i < cols.size(); ++i)
            if (cols[i] == c)
                return "?" + std::to_string(i + 1);
        return std::string("NULL");   // a target column the row does not write
    };
    std::string where;
    for (const std::string& k : conflict)
    {
        if (!where.empty())
            where += " AND ";
        where += quote(k) + " = " + mark(k);
    }

    std::string sets;
    for (const std::string& c : cols)
    {
        bool skip = false;
        for (const std::string& k : conflict)
            skip = skip || k == c;
        for (const std::string& k : keep)
            skip = skip || k == c;
        if (skip)
            continue;
        if (!sets.empty())
            sets += ", ";
        sets += quote(c) + " = " + mark(c);
    }

    if (sets.empty())
    {
        std::string s = "INSERT INTO " + quote(table) + " (";
        detail::join_names(s, cols);
        s += ") SELECT ";
        detail::join_marks(s, 1, cols.size());
        s += " WHERE NOT EXISTS (SELECT 1 FROM " + quote(table) + " WHERE " + where + ")";
        return s;
    }
    update_first = "UPDATE " + quote(table) + " SET " + sets + " WHERE " + where;
    return insert_sql(table, cols);
}

// UPDATE "t" SET "a" = ?1, "b" = ?2 WHERE "k" = ?3. Empty when there is nothing
// to set or nothing to say which row.
inline std::string update_sql(const std::string& table, const std::vector<std::string>& sets,
                              const std::vector<std::string>& keys)
{
    if (sets.empty() || keys.empty())
        return std::string();
    std::string s = "UPDATE " + quote(table) + " SET ";
    detail::join_assignments(s, sets, 1);
    s += " WHERE ";
    detail::join_assignments(s, keys, sets.size() + 1, " AND ");
    return s;
}

// DELETE FROM "t" WHERE "k" = ?1. Empty when there is nothing to say which row.
inline std::string delete_sql(const std::string& table, const std::vector<std::string>& keys)
{
    if (keys.empty())
        return std::string();
    std::string s = "DELETE FROM " + quote(table) + " WHERE ";
    detail::join_assignments(s, keys, 1, " AND ");
    return s;
}

} // namespace gen
} // namespace qry
} // namespace sql
} // namespace dil
