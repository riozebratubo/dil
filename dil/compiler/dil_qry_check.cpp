// dilc: the schema, in SQLite, and every query prepared against it.
//
// dilc links the same SQLite the device does, built with the same -D list
// (dil/sql/sqlite_defines.txt) so that what it refuses is what the phone would
// refuse -- json_extract() fails here as it would there. For each Database it
// builds the schema in memory: the migrations run in order, each in the
// transaction migrate() will give it, and every `table` description becomes a
// CREATE TABLE of just its described columns. Then:
//
//   * a described table with a `source` (a .db, opened read-only, or a .sql,
//     run into an empty database) is compared with it, by SQLite's affinity
//     rather than by the type's spelling;
//   * every query is prepared -- in every combination of the texts its {{ }}
//     holes can write, up to a cap -- so a misspelled column, a wrong table, a
//     syntax error or a wrong number of parameters is an error with the file
//     and the line, not a crash on somebody's phone;
//   * an enum bound with {x} is bound by the type of the column it is compared
//     with or written to, which is read off the SQL where its shape says so
//     and otherwise asked for (`{x:int}`, `{x:text}`).
//
// A query with `unchecked`, or with a hole that can write something no one
// knows (a string the app fills in), is not prepared; it keeps every check that
// needs no SQLite.

#include "dil_qry_ast.h"

#include "../sql/dil_sql_gen.h"   // the text of a column statement: shared with the runtime
#include "dilc_sqlite_api.h"
#include "sqlite3.h"               // the constants and types; the calls go through g_sqlite

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>

namespace dilc {

// The SQLite every query is prepared against (dilc_sqlite_api.h): the bundled
// one, or Android 9's for an app on the phone's own engine (--sqlite android).
// Set once, from the command line, before anything is checked.
static const DilcSqlite* g_sqlite = &dilc_sqlite_bundled;

bool qry_use_sqlite(const std::string& engine)
{
    if (engine == "bundled")
        g_sqlite = &dilc_sqlite_bundled;
    else if (engine == "android")
        g_sqlite = &dilc_sqlite_android;
    else
        return false;
    return true;
}

const char* qry_sqlite_version()
{
    return g_sqlite->version;
}

bool qry_sqlite_is_android()
{
    return g_sqlite == &dilc_sqlite_android;
}

} // namespace dilc

// Every SQLite call below, through the engine chosen above. The spelling stays
// SQLite's own, so the code reads as it always did.
#define sqlite3_open                 (::dilc::g_sqlite->open)
#define sqlite3_open_v2              (::dilc::g_sqlite->open_v2)
#define sqlite3_close                (::dilc::g_sqlite->close)
#define sqlite3_errmsg               (::dilc::g_sqlite->errmsg)
#define sqlite3_exec                 (::dilc::g_sqlite->exec)
#define sqlite3_free                 (::dilc::g_sqlite->free)
#define sqlite3_prepare_v2           (::dilc::g_sqlite->prepare_v2)
#define sqlite3_step                 (::dilc::g_sqlite->step)
#define sqlite3_finalize             (::dilc::g_sqlite->finalize)
#define sqlite3_bind_parameter_count (::dilc::g_sqlite->bind_parameter_count)
#define sqlite3_sql                  (::dilc::g_sqlite->sql)
#define sqlite3_column_count         (::dilc::g_sqlite->column_count)
#define sqlite3_column_name          (::dilc::g_sqlite->column_name)
#define sqlite3_column_table_name    (::dilc::g_sqlite->column_table_name)
#define sqlite3_column_origin_name   (::dilc::g_sqlite->column_origin_name)
#define sqlite3_column_type          (::dilc::g_sqlite->column_type)
#define sqlite3_column_int           (::dilc::g_sqlite->column_int)
#define sqlite3_column_int64         (::dilc::g_sqlite->column_int64)
#define sqlite3_column_text          (::dilc::g_sqlite->column_text)
#define sqlite3_create_function      (::dilc::g_sqlite->create_function)
#define sqlite3_create_collation     (::dilc::g_sqlite->create_collation)
#define sqlite3_result_null          (::dilc::g_sqlite->result_null)
#define sqlite3_table_column_metadata (::dilc::g_sqlite->table_column_metadata)

namespace dilc {

namespace {

namespace gen = ::dil::sql::qry::gen;

const size_t kMaxVariants = 64;

//-----------------------------------------------------------------------------
// A little SQL tokenizer: enough to see the shape of a statement
//-----------------------------------------------------------------------------

struct STok
{
    enum K { Ident, Str, Num, Punct, Param, Other };
    K           k = Other;
    std::string text;    // an identifier with its quotes taken off
    std::string up;      // upper-cased, for keywords
    int         param = 0;
    bool        quoted = false;
};

std::string upper_of(const std::string& s)
{
    std::string o = s;
    for (char& c : o)
        c = (char)toupper((unsigned char)c);
    return o;
}

std::vector<STok> sql_tokens(const std::string& s)
{
    std::vector<STok> out;
    size_t            i = 0;
    const size_t      n = s.size();
    while (i < n)
    {
        const char c = s[i];
        if (isspace((unsigned char)c))
        {
            ++i;
            continue;
        }
        if (c == '-' && i + 1 < n && s[i + 1] == '-')
        {
            while (i < n && s[i] != '\n')
                ++i;
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '*')
        {
            i += 2;
            while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/'))
                ++i;
            i = std::min(n, i + 2);
            continue;
        }
        STok t;
        if (c == '\'' || c == '"' || c == '`' || c == '[')
        {
            const char close = c == '[' ? ']' : c;
            std::string body;
            ++i;
            while (i < n)
            {
                if (s[i] == close)
                {
                    if (close != ']' && i + 1 < n && s[i + 1] == close)
                    {
                        body += close;
                        i += 2;
                        continue;
                    }
                    ++i;
                    break;
                }
                body += s[i++];
            }
            t.k      = c == '\'' ? STok::Str : STok::Ident;
            t.text   = body;
            t.up     = upper_of(body);
            t.quoted = true;
            out.push_back(t);
            continue;
        }
        if (isalpha((unsigned char)c) || c == '_')
        {
            size_t j = i;
            while (j < n && (isalnum((unsigned char)s[j]) || s[j] == '_' || s[j] == '$'))
                ++j;
            t.k    = STok::Ident;
            t.text = s.substr(i, j - i);
            t.up   = upper_of(t.text);
            out.push_back(t);
            i = j;
            continue;
        }
        if (isdigit((unsigned char)c))
        {
            size_t j = i;
            while (j < n && (isalnum((unsigned char)s[j]) || s[j] == '.'))
                ++j;
            t.k    = STok::Num;
            t.text = s.substr(i, j - i);
            out.push_back(t);
            i = j;
            continue;
        }
        if (c == '?')
        {
            size_t j = i + 1;
            while (j < n && isdigit((unsigned char)s[j]))
                ++j;
            t.k     = STok::Param;
            t.text  = s.substr(i, j - i);
            t.param = j > i + 1 ? atoi(s.substr(i + 1, j - i - 1).c_str()) : 0;
            out.push_back(t);
            i = j;
            continue;
        }
        if (c == ':' || c == '@' || c == '$')
        {
            size_t j = i + 1;
            while (j < n && (isalnum((unsigned char)s[j]) || s[j] == '_'))
                ++j;
            t.k    = STok::Other;
            t.text = s.substr(i, j - i);
            out.push_back(t);
            i = j;
            continue;
        }
        // Punctuation, two characters where SQL has them.
        t.k    = STok::Punct;
        t.text = std::string(1, c);
        if (i + 1 < n)
        {
            const std::string two = s.substr(i, 2);
            if (two == "<=" || two == ">=" || two == "<>" || two == "!=" || two == "==" ||
                two == "||")
                t.text = two;
        }
        i += t.text.size();
        t.up = t.text;
        out.push_back(t);
    }
    return out;
}

bool is_kw(const STok& t, const char* w)
{
    return t.k == STok::Ident && !t.quoted && t.up == w;
}
bool is_p(const STok& t, const char* w)
{
    return t.k == STok::Punct && t.text == w;
}

//-----------------------------------------------------------------------------
// Affinity
//-----------------------------------------------------------------------------

enum class Aff { Integer, Text, Blob, Real, Numeric, None };

// SQLite's rules for a declared type (section 3.1 of datatype3.html), with
// "no declared type" told apart from an explicit BLOB.
Aff affinity_of(const std::string& decl)
{
    const std::string u = upper_of(decl);
    if (u.empty())
        return Aff::None;
    if (u.find("INT") != std::string::npos)
        return Aff::Integer;
    if (u.find("CHAR") != std::string::npos || u.find("CLOB") != std::string::npos ||
        u.find("TEXT") != std::string::npos)
        return Aff::Text;
    if (u.find("BLOB") != std::string::npos)
        return Aff::Blob;
    if (u.find("REAL") != std::string::npos || u.find("FLOA") != std::string::npos ||
        u.find("DOUB") != std::string::npos)
        return Aff::Real;
    return Aff::Numeric;
}

const char* aff_name(Aff a)
{
    switch (a)
    {
    case Aff::Integer: return "INTEGER";
    case Aff::Text:    return "TEXT";
    case Aff::Blob:    return "BLOB";
    case Aff::Real:    return "REAL";
    case Aff::Numeric: return "NUMERIC";
    case Aff::None:    return "no type";
    }
    return "?";
}

// Whether a described column's type is what the source declares, by affinity.
bool type_matches(QColType t, Aff a)
{
    switch (t)
    {
    case QColType::Int:
    case QColType::Bool:   return a == Aff::Integer || a == Aff::Numeric;
    case QColType::Real:   return a == Aff::Real || a == Aff::Numeric;
    case QColType::String: return a == Aff::Text;
    case QColType::Bytes:  return a == Aff::Blob;
    }
    return false;
}

const char* sql_type_of(QColType t)
{
    switch (t)
    {
    case QColType::Int:    return "INTEGER";
    case QColType::Bool:   return "INTEGER";
    case QColType::Real:   return "REAL";
    case QColType::String: return "TEXT";
    case QColType::Bytes:  return "BLOB";
    }
    return "";
}

std::string quote_ident(const std::string& s)
{
    std::string o = "\"";
    for (char c : s)
    {
        if (c == '"')
            o += '"';
        o += c;
    }
    return o + "\"";
}

//-----------------------------------------------------------------------------
// The schema of one Database
//-----------------------------------------------------------------------------

struct ColInfo
{
    std::string name;
    std::string decl;
    Aff         aff = Aff::None;
    bool        notnull = false;
    bool        pk = false;
    int         pk_pos = 0;         // 1.. in the key's order, 0 for none
    bool        has_dflt = false;   // DEFAULT <something>
    int         hidden = 0;         // table_xinfo: 1 a virtual table's hidden column, 2 virtual and 3 stored generated
};

// Read-only view of a database file or a .sql's result.
struct SourceDb
{
    sqlite3*    db = nullptr;
    std::string error;
    int64_t     user_version = 0;
    ~SourceDb()
    {
        if (db)
            sqlite3_close(db);
    }
};

void stub_function(sqlite3_context* ctx, int, sqlite3_value**)
{
    sqlite3_result_null(ctx);
}

int stub_collation(void*, int an, const void* a, int bn, const void* b)
{
    const int n = an < bn ? an : bn;
    const int r = memcmp(a, b, (size_t)n);
    return r != 0 ? r : an - bn;
}

struct SchemaDb
{
    sqlite3*                                    db = nullptr;
    bool                                        ok = true;
    std::set<std::string>                       migrated;
    std::map<std::string, std::vector<ColInfo>> columns_cache;

    // With a Baseline this is the schema a fresh file gets
    // -- the Baseline, then the migrations after it -- and `chain` the one an
    // old file gets from the whole chain. Every query is prepared on both.
    std::unique_ptr<SchemaDb> chain;
    // Tables (upper-cased) whose columns the two order differently: no `*`
    // and no INSERT without a column list on them.
    std::set<std::string> order_differs;

    ~SchemaDb()
    {
        if (db)
            sqlite3_close(db);
    }

    // PRAGMA table_info, cached. Empty for a table that is not there.
    const std::vector<ColInfo>& columns(const std::string& table)
    {
        auto it = columns_cache.find(table);
        if (it != columns_cache.end())
            return it->second;
        std::vector<ColInfo> cols = read_columns(db, table);
        return columns_cache.emplace(table, std::move(cols)).first->second;
    }

    static std::vector<ColInfo> read_columns(sqlite3* d, const std::string& table)
    {
        std::vector<ColInfo> cols;
        // table_xinfo is 3.26's; on an older engine (Android 9's 3.22) the pragma
        // is unknown, which SQLite answers with no rows, not an error. table_info
        // has the same first six columns, and such an engine has no generated
        // columns for the seventh to tell of.
        const char* const    pragma = g_sqlite->version_number >= 3026000 ? "table_xinfo" : "table_info";
        const std::string    sql = std::string("PRAGMA ") + pragma + "(" + quote_ident(table) + ")";
        sqlite3_stmt*        st  = nullptr;
        if (sqlite3_prepare_v2(d, sql.c_str(), -1, &st, nullptr) != SQLITE_OK)
            return cols;
        while (sqlite3_step(st) == SQLITE_ROW)
        {
            ColInfo c;
            const unsigned char* n = sqlite3_column_text(st, 1);
            const unsigned char* t = sqlite3_column_text(st, 2);
            c.name    = n ? (const char*)n : "";
            c.decl    = t ? (const char*)t : "";
            c.aff     = affinity_of(c.decl);
            c.notnull  = sqlite3_column_int(st, 3) != 0;
            c.pk_pos   = sqlite3_column_int(st, 5);
            c.pk       = c.pk_pos != 0;
            c.has_dflt = sqlite3_column_type(st, 4) != SQLITE_NULL;
            c.hidden   = sqlite3_column_int(st, 6);
            cols.push_back(c);
        }
        sqlite3_finalize(st);
        return cols;
    }
};

// Under --sqlite android a syntax the bundled engine knows may be what is
// refused: what goes after SQLite's message to say which SQLite refused it,
// and why that one. Empty otherwise.
std::string engine_note()
{
    if (!qry_sqlite_is_android())
        return std::string();
    return " (SQLite " + std::string(qry_sqlite_version()) +
           ", the oldest an app built `SQLITE system` meets: Android 9's)";
}

std::string sql_error(sqlite3* db)
{
    return sqlite3_errmsg(db) + engine_note();
}

bool read_text_file(const std::string& path, std::string& out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

bool is_absolute_path(const std::string& p)
{
    if (p.empty())
        return false;
    if (p[0] == '/' || p[0] == '\\')
        return true;
    return p.size() > 2 && p[1] == ':' && (p[2] == '/' || p[2] == '\\');
}

std::string join_path(const std::string& dir, const std::string& p)
{
    if (dir.empty() || is_absolute_path(p))
        return p;
    return dir + "/" + p;
}

bool ends_with(const std::string& s, const char* suffix)
{
    const size_t n = strlen(suffix);
    if (s.size() < n)
        return false;
    for (size_t i = 0; i < n; ++i)
        if (tolower((unsigned char)s[s.size() - n + i]) != suffix[i])
            return false;
    return true;
}

// The URI that opens a file read-only, immutable: no lock file, no -wal or
// -shm written beside a database somebody else keeps.
std::string file_uri(const std::string& path)
{
    std::string p;
    for (char c : path)
    {
        if (c == '\\')
            p += '/';
        else if (c == '%')
            p += "%25";
        else if (c == '?')
            p += "%3f";
        else if (c == '#')
            p += "%23";
        else
            p += c;
    }
    if (!p.empty() && p[0] == '/')
        return "file://" + p + "?mode=ro&immutable=1";
    return "file:///" + p + "?mode=ro&immutable=1";
}

//-----------------------------------------------------------------------------
// The checker
//-----------------------------------------------------------------------------

class Checker
{
public:
    Checker(QryFile& f, Diags& d, const QrySemaOptions& opt)
        : f_(f)
        , d_(d)
        , opt_(opt)
    {
    }

    bool run()
    {
        for (QryDatabase& db : f_.databases)
            if (db.has_id)
                schema_for(db, /*report*/ true);

        for (QryQuery& q : f_.queries)
            if (q.has_query && q.db && (!q.tmpl.empty() || q.kind.set))
                check_query(q);

        return !d_.failed();
    }

private:
    //-- Databases ------------------------------------------------------------

    SchemaDb* schema_for(const QryDatabase& db, bool report)
    {
        auto it = schemas_.find(&db);
        if (it != schemas_.end())
            return it->second->ok ? it->second.get() : nullptr;

        std::unique_ptr<SchemaDb> s(new SchemaDb());
        Diags                     quiet("");
        Diags&                    out = report ? d_ : quiet;
        build(db, *s, out);
        SchemaDb* raw = s.get();
        schemas_[&db] = std::move(s);
        return raw->ok ? raw : nullptr;
    }

    void build(const QryDatabase& db, SchemaDb& s, Diags& out)
    {
        if (!open_schema(db, s, out))
            return;

        if (!db.has_baseline)
            replay(db, s, 0, out, nullptr, nullptr);
        else
        {
            // The chain an old file climbs...
            s.chain.reset(new SchemaDb());
            std::set<int64_t> chain_ran;
            if (open_schema(db, *s.chain, quiet_))
                replay(db, *s.chain, 0, out, &chain_ran, nullptr);
            else
                s.ok = false;

            // ...and what an empty file gets: the Baseline, then what follows it.
            QryMigration b;
            b.loc     = db.baseline.loc;
            b.version = db.baseline.version;
            b.sql     = db.baseline.sql;
            if (!step(db, s, b, "the Baseline", out))
                s.ok = false;
            else
                replay(db, s, db.baseline.version, out, nullptr, &chain_ran);

            if (!s.chain->ok)
                s.ok = false;
            else if (s.ok)
                prove(db, *s.chain, s, out);
        }

        // The tables the migrations made.
        read_migrated(s);
        if (s.chain)
            read_migrated(*s.chain);

        // The tables the file describes.
        for (const QryTable& t : db.tables)
        {
            if (s.migrated.count(t.name) || (s.chain && s.chain->migrated.count(t.name)))
            {
                out.error(t.loc, "table " + t.name + " is both created by a migration and described; "
                                 "a migrated table is described by its migrations, so drop the "
                                 "`table` block");
                s.ok = false;
                continue;
            }
            create_described(s, t, out);
            if (s.chain)
                create_described(*s.chain, t, quiet_);
        }

        // ...and each compared with its source.
        if (s.ok)
            compare_sources(db, s, out);
    }

    bool open_schema(const QryDatabase& db, SchemaDb& s, Diags& out)
    {
        if (sqlite3_open(":memory:", &s.db) != SQLITE_OK)
        {
            out.error(db.loc, "dilc could not open its in-memory SQLite");
            s.ok = false;
            return false;
        }

        // Android's own engine takes no SQL function or collation written in C++:
        // android.database.sqlite has no way to register one.
        if (qry_sqlite_is_android())
        {
            for (const QryFunction& fn : db.functions)
                out.error(db.loc, "function " + fn.name + ": an app built `SQLITE system` runs on Android's "
                                  "own SQLite, which cannot be given a function of the app's");
            for (const QryCollation& c : db.collations)
                out.error(db.loc, "collation " + c.name + ": an app built `SQLITE system` runs on Android's "
                                  "own SQLite, which cannot be given a collation of the app's");
        }

        // What the app registers on its own connection.
        for (const QryFunction& fn : db.functions)
            sqlite3_create_function(s.db, fn.name.c_str(), fn.nargs, SQLITE_UTF8, nullptr,
                                    stub_function, nullptr, nullptr);
        for (const QryCollation& c : db.collations)
            sqlite3_create_collation(s.db, c.name.c_str(), SQLITE_UTF8, nullptr, stub_collation);

        // `versions: table "..."` with no `column`: the table is DIL's own, and
        // migrate() creates it before anything else runs, on every device. The
        // replayed schema has it too, so a query can read it and a migration
        // that CREATEs one of that name fails here as it would there (dilc
        // review pass 2, 2026-10-18).
        if (db.versions_table.set && !db.versions_column.set)
        {
            const std::string make = "CREATE TABLE IF NOT EXISTS " + quote_ident(db.versions_table.v) +
                                     "(id INTEGER PRIMARY KEY CHECK (id = 1), version INTEGER NOT NULL)";
            char* msg = nullptr;
            if (sqlite3_exec(s.db, make.c_str(), nullptr, nullptr, &msg) != SQLITE_OK)
            {
                out.error(db.versions_table.loc, "the versions table " + db.versions_table.v +
                                                     " cannot be created: " + (msg ? msg : ""));
                sqlite3_free(msg);
                s.ok = false;
                return false;
            }
        }
        return true;
    }

    // The migrations after `from`, in order, each as migrate() runs it. `ran`
    // collects the versions that ran; `only` (after a Baseline) reports a
    // failure only for a migration the chain ran -- the chain reported the rest.
    void replay(const QryDatabase& db, SchemaDb& s, int64_t from, Diags& out, std::set<int64_t>* ran,
                const std::set<int64_t>* only)
    {
        for (const QryMigration& m : db.migrations)
        {
            if (m.version <= from)
                continue;
            const bool report = !only || only->count(m.version);
            const bool ok     = step(db, s, m, "migration " + std::to_string(m.version) +
                                                   (only ? " (on a file the Baseline made)" : ""),
                                     report ? out : quiet_);
            if (!ok)
                s.ok = false;
            else if (ran)
                ran->insert(m.version);
        }
    }

    // One migration (or the Baseline) in the transaction migrate() runs it in:
    // its `ensure column`s, its sql, and -- for an app-owned counter -- the
    // bump, which may have to make the table.
    bool step(const QryDatabase& db, SchemaDb& s, const QryMigration& m, const std::string& what,
              Diags& out)
    {
        if (!check_migration_text(m, what, out))
            return false;
        char* msg = nullptr;
        if (sqlite3_exec(s.db, "BEGIN", nullptr, nullptr, &msg) != SQLITE_OK)
        {
            out.error(m.loc, std::string("BEGIN failed: ") + (msg ? msg : ""));
            sqlite3_free(msg);
            return false;
        }
        auto fail = [&](Loc loc, const std::string& text) {
            out.error(loc, text);
            sqlite3_free(msg);
            msg = nullptr;
            sqlite3_exec(s.db, "ROLLBACK", nullptr, nullptr, nullptr);
            return false;
        };

        for (const QryEnsureColumn& e : m.ensures)
        {
            const std::vector<ColInfo> cols = SchemaDb::read_columns(s.db, e.table);
            if (cols.empty())
                return fail(e.loc, what + ": ensure column " + e.table + "." + e.column + ": there is no "
                                   "table " + e.table + " at this point of the chain");
            bool found = false;
            for (const ColInfo& c : cols)
                found = found || upper_of(c.name) == upper_of(e.column);
            if (found)
                continue;
            const std::string alter = "ALTER TABLE " + quote_ident(e.table) + " ADD COLUMN " +
                                      quote_ident(e.column) + " " + e.decl;
            // The file it is for has rows, and SQLite refuses some columns only
            // then (NOT NULL with no default, a default like CURRENT_TIMESTAMP):
            // the same ALTER on the table with a row in it, undone after.
            {
                bool notnull = false, dflt = false, bad_default = false;
                int  depth   = 0;
                const std::vector<STok> dtoks = sql_tokens(e.decl);
                for (size_t k = 0; k < dtoks.size(); ++k)
                {
                    if (is_p(dtoks[k], "("))
                        ++depth;
                    else if (is_p(dtoks[k], ")"))
                        --depth;
                    // Only the constraint NOT NULL, at constraint level: a
                    // CHECK may say NOT LIKE, which SQLite ADDs to a table
                    // with rows just fine (dilc review pass 2, 2026-10-18).
                    notnull = notnull || (depth == 0 && is_kw(dtoks[k], "NOT") &&
                                          k + 1 < dtoks.size() && is_kw(dtoks[k + 1], "NULL"));
                    if (!is_kw(dtoks[k], "DEFAULT"))
                        continue;
                    dflt = true;
                    // SQLite refuses these only on a table that has rows, and
                    // the probe INSERT below cannot always make one (another
                    // NOT NULL column with no default, WITHOUT ROWID): said
                    // textually too, so a non-constant default cannot pass
                    // dilc and then fail every user whose file has rows
                    // (dilc review 2026-10-18).
                    if (k + 1 < dtoks.size() &&
                        (is_p(dtoks[k + 1], "(") || is_kw(dtoks[k + 1], "CURRENT_TIME") ||
                         is_kw(dtoks[k + 1], "CURRENT_DATE") || is_kw(dtoks[k + 1], "CURRENT_TIMESTAMP")))
                        bad_default = true;
                }
                if (notnull && !dflt)
                    return fail(e.loc, what + ": ensure column " + e.table + "." + e.column + " is NOT NULL "
                                       "with no default, which SQLite cannot add to a table that has rows");
                if (bad_default)
                    return fail(e.loc, what + ": ensure column " + e.table + "." + e.column + ": a default "
                                       "of CURRENT_TIME, CURRENT_DATE, CURRENT_TIMESTAMP or a parenthesised "
                                       "expression cannot be ADDed to a table that has rows");
                std::string probe = "SAVEPOINT dilc_probe; INSERT INTO " + quote_ident(e.table) +
                                    " DEFAULT VALUES";
                if (sqlite3_exec(s.db, probe.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK &&
                    sqlite3_exec(s.db, alter.c_str(), nullptr, nullptr, &msg) != SQLITE_OK)
                {
                    const std::string why = msg ? msg : sql_error(s.db);
                    sqlite3_exec(s.db, "ROLLBACK TO dilc_probe; RELEASE dilc_probe", nullptr, nullptr, nullptr);
                    return fail(e.loc, what + ": ensure column " + e.table + "." + e.column + " does not run "
                                       "on a table with rows: " + why + engine_note() + " (" + alter + ")");
                }
                sqlite3_exec(s.db, "ROLLBACK TO dilc_probe; RELEASE dilc_probe", nullptr, nullptr, nullptr);
            }
            if (sqlite3_exec(s.db, alter.c_str(), nullptr, nullptr, &msg) != SQLITE_OK)
                return fail(e.loc, what + ": ensure column " + e.table + "." + e.column + " does not run: " +
                                       (msg ? msg + engine_note() : sql_error(s.db)) + " (" + alter + ")");
        }

        if (!m.sql.empty() && sqlite3_exec(s.db, m.sql.c_str(), nullptr, nullptr, &msg) != SQLITE_OK)
            return fail(m.loc, what + " does not run: " + (msg ? msg + engine_note() : sql_error(s.db)) +
                                   " (it runs inside a transaction of its own, so it says neither "
                                   "BEGIN nor COMMIT)");

        if (db.versions_column.set)
        {
            const std::string t = quote_ident(db.versions_table.v), c = quote_ident(db.versions_column.v);
            const std::string bump = "CREATE TABLE IF NOT EXISTS " + t + "(" + c + " INTEGER PRIMARY KEY); "
                                     "DELETE FROM " + t + "; INSERT INTO " + t + "(" + c + ") VALUES (" +
                                     std::to_string(m.version) + ")";
            if (sqlite3_exec(s.db, bump.c_str(), nullptr, nullptr, &msg) != SQLITE_OK)
                return fail(db.versions_column.loc,
                            what + ": its version cannot be recorded in " + db.versions_table.v + "." +
                                db.versions_column.v + ": " + (msg ? msg : sql_error(s.db)) +
                                " (a bump replaces the table's rows with one, its other columns "
                                "taking their defaults)");
        }
        else if (db.versions_table.set)
        {
            // DIL's own versions table: one row, REPLACEd -- the statement
            // migrate() runs (3.22, Android 9's, has no upsert).
            const std::string bump = "INSERT OR REPLACE INTO " + quote_ident(db.versions_table.v) +
                                     "(id, version) VALUES (1, " + std::to_string(m.version) + ")";
            if (sqlite3_exec(s.db, bump.c_str(), nullptr, nullptr, &msg) != SQLITE_OK)
                return fail(db.versions_table.loc,
                            what + ": its version cannot be recorded in " + db.versions_table.v +
                                ": " + (msg ? msg : sql_error(s.db)));
        }

        if (sqlite3_exec(s.db, "COMMIT", nullptr, nullptr, &msg) != SQLITE_OK)
            return fail(m.loc, what + " leaves the transaction it runs in unable to commit: " +
                                   (msg ? msg : "") + " (does it say COMMIT or ROLLBACK itself?)");
        return true;
    }

    //-- the Baseline's proof ------------------------------

    // SQL text compared without its spacing, comments or keyword case.
    static std::string normal_sql(const std::string& sql)
    {
        std::string o;
        for (const STok& t : sql_tokens(sql))
        {
            if (!o.empty())
                o += ' ';
            if (t.k == STok::Str)
            {
                o += '\'';
                for (char c : t.text)
                    o += c == '\'' ? std::string("''") : std::string(1, c);
                o += '\'';
            }
            else if (t.k == STok::Ident)
                o += t.up;
            else
                o += t.text;
        }
        return o;
    }

    struct ColFact
    {
        std::string name, decl, dflt;   // decl and dflt normalized; dflt "" for none
        bool        notnull = false;
        int         pk      = 0;
        int         hidden  = 0;        // table_xinfo: 2 a VIRTUAL generated column, 3 a STORED one
        // Read off the CREATE TABLE text, which table_info does not show (dilc
        // review 2026-10-19): COLLATE, the column's CHECKs, GENERATED's expression.
        std::string collate, checks, generated;
    };
    struct TableFact
    {
        std::string            name;    // as the schema spells it
        std::vector<ColFact>   cols;
        bool                   autoinc = false, without_rowid = false, strict = false;
        std::set<std::string>  fks;     // one line per foreign key
        std::set<std::string>  keys;    // the UNIQUE and PRIMARY KEY constraints' indexes
        std::set<std::string>  checks;  // the table's own CHECK constraints, normalized
    };

    // What a CREATE TABLE's text says that the pragmas do not: per column its
    // COLLATE, CHECK and GENERATED expression; the table's CHECKs; STRICT.
    struct TableText
    {
        struct Col
        {
            std::string collate, checks, generated;
        };
        std::map<std::string, Col> cols;   // by upper-cased name
        std::set<std::string>      checks;
        bool                       strict = false;
    };
    static TableText table_text(const std::string& sql)
    {
        TableText               out;
        const std::vector<STok> t = sql_tokens(sql);
        size_t                  open = 0;
        while (open < t.size() && !is_p(t[open], "("))
            ++open;
        if (open >= t.size())
            return out;
        // The items between the outer parentheses, split at depth-1 commas.
        int    depth = 0;
        size_t start = open + 1, close = t.size();
        std::vector<std::pair<size_t, size_t>> items;
        for (size_t i = open; i < t.size(); ++i)
        {
            if (is_p(t[i], "("))
                ++depth;
            else if (is_p(t[i], ")"))
            {
                if (--depth == 0)
                {
                    items.emplace_back(start, i);
                    close = i;
                    break;
                }
            }
            else if (depth == 1 && is_p(t[i], ","))
            {
                items.emplace_back(start, i);
                start = i + 1;
            }
        }
        for (size_t i = close; i < t.size(); ++i)
            out.strict = out.strict || is_kw(t[i], "STRICT");
        auto span = [&](size_t a, size_t b) {
            std::string o;
            for (size_t i = a; i < b; ++i)
                o += (o.empty() ? "" : " ") + (t[i].k == STok::Ident && !t[i].quoted ? t[i].up
                                               : t[i].k == STok::Str ? "'" + t[i].text + "'" : t[i].text);
            return o;
        };
        // The parenthesised group that opens at t[i]: one past its `)`.
        auto group_end = [&](size_t i, size_t b) {
            int d = 0;
            for (size_t k = i; k < b; ++k)
            {
                if (is_p(t[k], "("))
                    ++d;
                else if (is_p(t[k], ")") && --d == 0)
                    return k + 1;
            }
            return b;
        };
        for (const auto& it : items)
        {
            const size_t a = it.first, b = it.second;
            if (a >= b)
                continue;
            const STok& first = t[a];
            if (!first.quoted && (is_kw(first, "CONSTRAINT") || is_kw(first, "PRIMARY") || is_kw(first, "UNIQUE") ||
                                  is_kw(first, "CHECK") || is_kw(first, "FOREIGN")))
            {
                for (size_t k = a; k < b; ++k)
                    if (is_kw(t[k], "CHECK") && k + 1 < b && is_p(t[k + 1], "("))
                    {
                        const size_t e = group_end(k + 1, b);
                        out.checks.insert(span(k + 1, e));
                        k = e - 1;
                    }
                continue;
            }
            TableText::Col c;
            for (size_t k = a + 1; k < b; ++k)
            {
                if (is_kw(t[k], "COLLATE") && k + 1 < b)
                    c.collate = upper_of(t[k + 1].text);
                else if (is_kw(t[k], "CHECK") && k + 1 < b && is_p(t[k + 1], "("))
                {
                    const size_t e = group_end(k + 1, b);
                    c.checks += (c.checks.empty() ? "" : "; ") + span(k + 1, e);
                    k = e - 1;
                }
                else if (is_kw(t[k], "AS") && k + 1 < b && is_p(t[k + 1], "("))
                {
                    const size_t e = group_end(k + 1, b);
                    c.generated = span(k + 1, e);
                    for (size_t g = e; g < b; ++g)
                        if (is_kw(t[g], "STORED") || is_kw(t[g], "VIRTUAL"))
                            c.generated += " " + t[g].up;
                    k = e - 1;
                }
            }
            out.cols[upper_of(first.text)] = c;
        }
        return out;
    }
    struct IndexFact
    {
        std::string name, table, shape;
    };
    struct Facts
    {
        std::map<std::string, TableFact>   tables;    // by upper-cased name
        std::map<std::string, IndexFact>   indexes;
        std::map<std::string, std::string> others;    // "view V" / "trigger T" -> normalized sql
        std::map<std::string, TableText>   texts;     // what each table's CREATE says
    };

    template <class F>
    static void each_row(sqlite3* d, const std::string& sql, F f)
    {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(d, sql.c_str(), -1, &st, nullptr) != SQLITE_OK)
            return;
        while (sqlite3_step(st) == SQLITE_ROW)
            f(st);
        sqlite3_finalize(st);
    }
    static std::string text_at(sqlite3_stmt* st, int i)
    {
        const unsigned char* t = sqlite3_column_text(st, i);
        return t ? (const char*)t : "";
    }

    // An index's columns, in order, with DESC and collation; and its partial WHERE.
    static std::string index_shape(sqlite3* d, const std::string& name, bool unique, const std::string& sql)
    {
        std::string cols;
        each_row(d, "PRAGMA index_xinfo(" + quote_ident(name) + ")", [&](sqlite3_stmt* st) {
            if (sqlite3_column_int(st, 5) == 0)   // not a key column (the rowid at the end)
                return;
            if (!cols.empty())
                cols += ", ";
            const int cid = sqlite3_column_int(st, 1);
            cols += cid == -2 ? std::string("<expression>") : upper_of(text_at(st, 2));
            if (sqlite3_column_int(st, 3))
                cols += " DESC";
            const std::string coll = upper_of(text_at(st, 4));
            if (!coll.empty() && coll != "BINARY")
                cols += " COLLATE " + coll;
        });
        std::string shape = std::string(unique ? "UNIQUE " : "") + "(" + cols + ")";
        // The partial index's WHERE: what follows the last top-level WHERE.
        const std::vector<STok> t = sql_tokens(sql);
        int    depth = 0;
        size_t where = t.size();
        for (size_t i = 0; i < t.size(); ++i)
        {
            if (is_p(t[i], "("))
                ++depth;
            else if (is_p(t[i], ")"))
                --depth;
            else if (depth == 0 && is_kw(t[i], "WHERE"))
                where = i;
        }
        if (where < t.size())
        {
            std::string w;
            for (size_t i = where; i < t.size(); ++i)
                w += (w.empty() ? "" : " ") + (t[i].k == STok::Ident ? t[i].up : t[i].text);
            shape += " " + w;
        }
        return shape;
    }

    static Facts facts_of(sqlite3* d)
    {
        Facts f;
        each_row(d, "SELECT type, name, sql FROM sqlite_master WHERE name NOT LIKE 'sqlite_%'",
                 [&](sqlite3_stmt* st) {
                     const std::string type = text_at(st, 0), name = text_at(st, 1), sql = text_at(st, 2);
                     if (type == "table")
                     {
                         TableFact t;
                         t.name = name;
                         for (const STok& k : sql_tokens(sql))
                             t.autoinc = t.autoinc || is_kw(k, "AUTOINCREMENT");
                         // Anywhere past the closing ')': `WITHOUT ROWID, STRICT`
                         // read as not-WITHOUT-ROWID when it was not the last
                         // pair of tokens (dilc review 2026-10-18).
                         const std::vector<STok> toks = sql_tokens(sql);
                         for (size_t k = 1; k < toks.size(); ++k)
                             t.without_rowid = t.without_rowid ||
                                               (is_kw(toks[k - 1], "WITHOUT") && is_kw(toks[k], "ROWID"));
                         const TableText& tt = f.texts[upper_of(name)] = table_text(sql);
                         t.strict = tt.strict;
                         t.checks = tt.checks;
                         f.tables[upper_of(name)] = std::move(t);
                     }
                     else if (type == "view" || type == "trigger")
                         f.others[type + " " + upper_of(name)] = normal_sql(sql);
                 });
        for (auto& kv : f.tables)
        {
            TableFact& t = kv.second;
            // table_xinfo, not table_info: a generated column shows (hidden 2/3).
            // 3.22 has no table_xinfo (nor generated columns): table_info then.
            const TableText& tt = f.texts[kv.first];
            bool xinfo = false;
            auto col_row = [&](sqlite3_stmt* st) {
                xinfo = true;
                ColFact c;
                c.name    = text_at(st, 1);
                c.decl    = normal_sql(text_at(st, 2));
                c.notnull = sqlite3_column_int(st, 3) != 0;
                if (sqlite3_column_type(st, 4) != SQLITE_NULL)
                    c.dflt = normal_sql(text_at(st, 4));
                c.pk     = sqlite3_column_int(st, 5);
                c.hidden = sqlite3_column_count(st) > 6 ? sqlite3_column_int(st, 6) : 0;
                auto tc  = tt.cols.find(upper_of(c.name));
                if (tc != tt.cols.end())
                {
                    c.collate   = tc->second.collate;
                    c.checks    = tc->second.checks;
                    c.generated = tc->second.generated;
                }
                if (c.collate == "BINARY")
                    c.collate.clear();
                t.cols.push_back(std::move(c));
            };
            each_row(d, "PRAGMA table_xinfo(" + quote_ident(t.name) + ")", col_row);
            if (!xinfo)
                each_row(d, "PRAGMA table_info(" + quote_ident(t.name) + ")", col_row);
            // Foreign keys, one line each (a key of several columns is several rows).
            struct Fk
            {
                std::string from, to, rest;
            };
            std::map<int, Fk> fk;
            each_row(d, "PRAGMA foreign_key_list(" + quote_ident(t.name) + ")", [&](sqlite3_stmt* st) {
                const int id = sqlite3_column_int(st, 0);
                Fk&       k  = fk[id];
                k.from += (k.from.empty() ? "" : ", ") + upper_of(text_at(st, 3));
                k.to += (k.to.empty() ? "" : ", ") + upper_of(text_at(st, 4));
                k.rest = upper_of(text_at(st, 2)) + " ON UPDATE " + text_at(st, 5) + " ON DELETE " +
                         text_at(st, 6) + (text_at(st, 7) == "NONE" ? "" : " MATCH " + text_at(st, 7));
            });
            for (auto& l : fk)
            {
                const std::string rest = l.second.rest;
                const size_t      sp   = rest.find(' ');
                t.fks.insert("(" + l.second.from + ") REFERENCES " + rest.substr(0, sp) + "(" + l.second.to +
                             ")" + rest.substr(sp));
            }
            // The table's indexes: the ones CREATE INDEX made are facts of their own.
            each_row(d, "PRAGMA index_list(" + quote_ident(t.name) + ")", [&](sqlite3_stmt* st) {
                const std::string name = text_at(st, 1), origin = text_at(st, 3);
                const bool        unique = sqlite3_column_int(st, 2) != 0;
                std::string sql;
                // The name goes in escaped: a quote inside it silently emptied
                // the lookup, and that index's shape dropped out of the proof
                // on both sides (dilc review 2026-10-18).
                std::string esc = name;
                for (size_t qp = 0; (qp = esc.find('\'', qp)) != std::string::npos; qp += 2)
                    esc.insert(qp, 1, '\'');
                each_row(d, "SELECT sql FROM sqlite_master WHERE type = 'index' AND name = '" + esc + "'",
                         [&](sqlite3_stmt* s2) { sql = text_at(s2, 0); });
                const std::string shape = index_shape(d, name, unique, sql);
                if (origin == "c")
                    f.indexes[upper_of(name)] = IndexFact{ name, t.name, shape };
                else
                    t.keys.insert((origin == "pk" ? "PRIMARY KEY " : "") + shape);
            });
        }
        return f;
    }

    // The schema an old file climbs to and the one a fresh file gets have to
    // be the same, but for what the Baseline allows: things only the chain has.
    void prove(const QryDatabase& db, SchemaDb& chain, SchemaDb& base, Diags& out)
    {
        const Facts       a = facts_of(chain.db), b = facts_of(base.db);
        const QryBaseline& bl = db.baseline;
        const Loc         at = bl.loc;
        bool              ok = true;
        auto differ = [&](const std::string& what) {
            out.error(at, "the Baseline and the migrations differ: " + what);
            ok = false;
        };
        auto allowed = [&](QryAllow::Kind k, const std::string& table, const std::string& name) {
            for (const QryAllow& x : bl.allows)
                if (x.kind == k && upper_of(x.table) == upper_of(table) && upper_of(x.name) == upper_of(name))
                {
                    x.used = true;
                    return true;
                }
            return false;
        };
        const std::string old_file = "the migrations give an old file ";
        const std::string fresh    = "the Baseline gives a fresh file ";

        for (const auto& kv : a.tables)
        {
            const TableFact& ta = kv.second;
            auto             it = b.tables.find(kv.first);
            if (it == b.tables.end())
            {
                if (!allowed(QryAllow::Table, ta.name, ""))
                    differ(old_file + "a table " + ta.name + ", and the Baseline makes none (`allow extra "
                           "table " + ta.name + "` if that is meant)");
                continue;
            }
            const TableFact& tb = it->second;
            for (const ColFact& ca : ta.cols)
            {
                const ColFact* cb = nullptr;
                for (const ColFact& c : tb.cols)
                    if (upper_of(c.name) == upper_of(ca.name))
                        cb = &c;
                if (!cb)
                {
                    if (!allowed(QryAllow::Column, ta.name, ca.name))
                        differ(old_file + "a column " + ta.name + "." + ca.name + ", and the Baseline's " +
                               ta.name + " has none (`allow extra column " + ta.name + "." + ca.name +
                               "` if that is meant)");
                    else if (ca.notnull && ca.dflt.empty())
                        differ("the extra column " + ta.name + "." + ca.name + " is NOT NULL with no "
                               "default, so an INSERT written for a fresh file fails on an old one");
                    // An allowed extra still changes the table's width and the
                    // columns' positions on an old file: `SELECT *` read by
                    // position, and an INSERT without a column list, are not
                    // safe on it (dilc review 2026-10-18).
                    base.order_differs.insert(kv.first);
                    continue;
                }
                const std::string col = ta.name + "." + ca.name;
                if (ca.decl != cb->decl)
                    differ(col + " is declared `" + ca.decl + "` by the migrations and `" + cb->decl +
                           "` by the Baseline");
                if (ca.dflt != cb->dflt)
                    differ(col + "'s default is " + (ca.dflt.empty() ? "none" : ca.dflt) +
                           " by the migrations and " + (cb->dflt.empty() ? "none" : cb->dflt) +
                           " by the Baseline");
                if (ca.notnull != cb->notnull)
                    differ(col + " is " + (ca.notnull ? "" : "not ") + "NOT NULL by the migrations and " +
                           (cb->notnull ? "" : "not ") + "by the Baseline");
                if (ca.pk != cb->pk)
                    differ(col + " is " + (ca.pk ? "column " + std::to_string(ca.pk) + " of the primary key"
                                                 : "not in the primary key") +
                           " by the migrations and " +
                           (cb->pk ? "column " + std::to_string(cb->pk) + " of it" : "not in it") +
                           " by the Baseline");
                // What table_info does not show: matching and UNIQUE follow the
                // collation, a CHECK refuses rows on one side only, a generated
                // column is computed on one side only (dilc review 2026-10-19).
                if (ca.collate != cb->collate)
                    differ(col + " is COLLATE " + (ca.collate.empty() ? "BINARY" : ca.collate) +
                           " by the migrations and COLLATE " + (cb->collate.empty() ? "BINARY" : cb->collate) +
                           " by the Baseline");
                if (ca.checks != cb->checks)
                    differ(col + "'s CHECK is " + (ca.checks.empty() ? "none" : "(" + ca.checks + ")") +
                           " by the migrations and " + (cb->checks.empty() ? "none" : "(" + cb->checks + ")") +
                           " by the Baseline");
                if (ca.hidden != cb->hidden || ca.generated != cb->generated)
                    differ(col + " is " + (ca.generated.empty() ? "a plain column" : "GENERATED AS " + ca.generated) +
                           " by the migrations and " +
                           (cb->generated.empty() ? "a plain column" : "GENERATED AS " + cb->generated) +
                           " by the Baseline");
            }
            for (const ColFact& cb : tb.cols)
            {
                bool found = false;
                for (const ColFact& c : ta.cols)
                    found = found || upper_of(c.name) == upper_of(cb.name);
                if (!found)
                    differ(fresh + "a column " + tb.name + "." + cb.name + " that the migrations never add");
            }
            // The order of the columns both have.
            std::vector<std::string> oa, ob;
            for (const ColFact& c : ta.cols)
                for (const ColFact& d : tb.cols)
                    if (upper_of(c.name) == upper_of(d.name))
                        oa.push_back(upper_of(c.name));
            for (const ColFact& c : tb.cols)
                for (const ColFact& d : ta.cols)
                    if (upper_of(c.name) == upper_of(d.name))
                        ob.push_back(upper_of(c.name));
            if (oa != ob)
                base.order_differs.insert(kv.first);

            if (ta.autoinc != tb.autoinc)
                differ(ta.name + " is " + (ta.autoinc ? "" : "not ") + "AUTOINCREMENT by the migrations and " +
                       (tb.autoinc ? "" : "not ") + "by the Baseline");
            if (ta.without_rowid != tb.without_rowid)
                differ(ta.name + " is " + (ta.without_rowid ? "" : "not ") + "WITHOUT ROWID by the migrations "
                       "and " + (tb.without_rowid ? "is" : "is not") + " by the Baseline");
            if (ta.strict != tb.strict)
                differ(ta.name + " is " + (ta.strict ? "" : "not ") + "STRICT by the migrations and " +
                       (tb.strict ? "is" : "is not") + " by the Baseline");
            auto sets = [&](const std::set<std::string>& x, const std::set<std::string>& y, const char* what) {
                for (const std::string& v : x)
                    if (!y.count(v))
                        differ(old_file + ta.name + "'s " + what + " " + v + ", which the Baseline's lacks");
                for (const std::string& v : y)
                    if (!x.count(v))
                        differ(fresh + tb.name + "'s " + what + " " + v + ", which the migrations' lacks");
            };
            sets(ta.fks, tb.fks, "foreign key");
            sets(ta.keys, tb.keys, "key constraint");
            sets(ta.checks, tb.checks, "CHECK constraint");
        }
        for (const auto& kv : b.tables)
            if (!a.tables.count(kv.first))
                differ(fresh + "a table " + kv.second.name + " that the migrations never make");

        for (const auto& kv : a.indexes)
        {
            auto it = b.indexes.find(kv.first);
            if (it == b.indexes.end())
            {
                if (!allowed(QryAllow::Index, "", kv.second.name))
                    differ(old_file + "an index " + kv.second.name + ", and the Baseline makes none "
                           "(`allow extra index " + kv.second.name + "` if that is meant)");
                continue;
            }
            if (upper_of(kv.second.table) != upper_of(it->second.table) || kv.second.shape != it->second.shape)
                differ("the index " + kv.second.name + " is " + kv.second.table + " " + kv.second.shape +
                       " by the migrations and " + it->second.table + " " + it->second.shape +
                       " by the Baseline");
        }
        for (const auto& kv : b.indexes)
            if (!a.indexes.count(kv.first))
                differ(fresh + "an index " + kv.second.name + " that the migrations never make");

        for (const auto& kv : a.others)
        {
            auto it = b.others.find(kv.first);
            if (it == b.others.end())
                differ(old_file + "a " + kv.first + " that the Baseline does not make");
            else if (it->second != kv.second)
                differ("the " + kv.first + " is not the same in the migrations and in the Baseline");
        }
        for (const auto& kv : b.others)
            if (!a.others.count(kv.first))
                differ(fresh + "a " + kv.first + " that the migrations never make");

        for (const QryAllow& x : bl.allows)
            if (!x.used)
                out.warn(x.loc, "this `allow` line allows nothing: " +
                                    std::string(x.kind == QryAllow::Column ? "the column " + x.table + "." + x.name
                                                : x.kind == QryAllow::Index ? "the index " + x.name
                                                                            : "the table " + x.table) +
                                    " is not something the migrations have and the Baseline lacks");
        if (!ok)
            base.ok = false;
    }

    static void read_migrated(SchemaDb& s)
    {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(s.db,
                               "SELECT name FROM sqlite_master WHERE type IN ('table','view') "
                               "AND name NOT LIKE 'sqlite_%'",
                               -1, &st, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(st) == SQLITE_ROW)
            {
                const unsigned char* n = sqlite3_column_text(st, 0);
                if (n)
                    s.migrated.insert((const char*)n);
            }
            sqlite3_finalize(st);
        }
    }

    // A migration cannot hold what SQLite refuses inside a transaction, or what
    // it silently ignores there.
    bool check_migration_text(const QryMigration& m, const std::string& what, Diags& out)
    {
        // SQLite 3.22 (Android 9's) reads a bare TRUE or FALSE after DEFAULT as
        // a name -- the text 'TRUE' -- where a newer engine reads 1 or 0; the
        // two files would hold different defaults (dilc review 2026-10-19).
        if (qry_sqlite_is_android())
        {
            auto bool_default = [&](const std::string& sql, Loc at) {
                const std::vector<STok> t = sql_tokens(sql);
                for (size_t i = 0; i + 1 < t.size(); ++i)
                    if (is_kw(t[i], "DEFAULT") && !t[i + 1].quoted &&
                        (is_kw(t[i + 1], "TRUE") || is_kw(t[i + 1], "FALSE")))
                    {
                        out.error(at, what + " says DEFAULT " + t[i + 1].up + ", which SQLite 3.22 (Android 9's, "
                                             "for an app built `SQLITE system`) reads as the text '" +
                                             t[i + 1].up + "' and newer engines as " +
                                             (is_kw(t[i + 1], "TRUE") ? "1" : "0") + ": write DEFAULT " +
                                             (is_kw(t[i + 1], "TRUE") ? "1" : "0"));
                        return false;
                    }
                return true;
            };
            for (const QryEnsureColumn& e : m.ensures)
                if (!bool_default(e.decl, e.loc))
                    return false;
            if (!bool_default(m.sql, m.loc))
                return false;
        }
        const std::vector<STok> toks = sql_tokens(m.sql);
        for (size_t i = 0; i < toks.size(); ++i)
        {
            if (is_kw(toks[i], "VACUUM"))
            {
                out.error(m.loc, what + " holds VACUUM, which SQLite refuses inside a transaction, and "
                                        "every migration runs in one");
                return false;
            }
            if (is_kw(toks[i], "PRAGMA") && i + 1 < toks.size() &&
                (toks[i + 1].up == "JOURNAL_MODE" || toks[i + 1].up == "FOREIGN_KEYS" ||
                 toks[i + 1].up == "MAIN" || toks[i + 1].up == "TEMP"))
            {
                size_t j = i + 1;
                if (toks[j].up == "MAIN" || toks[j].up == "TEMP")
                    j += 2;   // schema '.' name
                if (j < toks.size() && toks[j].up == "JOURNAL_MODE")
                {
                    out.error(m.loc, what + " sets PRAGMA journal_mode, which does nothing inside a "
                                            "transaction, and every migration runs in one");
                    return false;
                }
                // Just as dead: SQLite ignores it inside a transaction, and
                // migrate() turns foreign keys off around each step and back on
                // after (dilc review 2026-10-19).
                if (j < toks.size() && toks[j].up == "FOREIGN_KEYS")
                {
                    out.error(m.loc, what + " sets PRAGMA foreign_keys, which does nothing inside a "
                                            "transaction, and every migration runs in one (migrate() turns "
                                            "foreign keys off around each step itself; the app turns them on "
                                            "when it opens the database)");
                    return false;
                }
            }
        }
        return true;
    }

    void create_described(SchemaDb& s, const QryTable& t, Diags& out)
    {
        std::string sql = "CREATE TABLE " + quote_ident(t.name) + " (";
        std::string keys;
        for (size_t i = 0; i < t.columns.size(); ++i)
        {
            const QryColumn& c = t.columns[i];
            if (i)
                sql += ", ";
            sql += quote_ident(c.name) + " " + sql_type_of(c.type);
            if (c.key)
                keys += (keys.empty() ? "" : ", ") + quote_ident(c.name);
        }
        if (!keys.empty())
            sql += ", PRIMARY KEY (" + keys + ")";
        // `unique` on a column and `unique (a, b)` lines: UNIQUE constraints an
        // upsert's `conflict:` can name (dilc review 2026-10-19).
        for (const QryColumn& c : t.columns)
            if (c.unique)
                sql += ", UNIQUE (" + quote_ident(c.name) + ")";
        for (const QryUnique& u : t.uniques)
        {
            std::string cols;
            for (const std::string& c : u.columns)
                cols += (cols.empty() ? "" : ", ") + quote_ident(c);
            sql += ", UNIQUE (" + cols + ")";
        }
        sql += ")";
        char* msg = nullptr;
        if (sqlite3_exec(s.db, sql.c_str(), nullptr, nullptr, &msg) != SQLITE_OK)
        {
            out.error(t.loc, "table " + t.name + " cannot be created from its description: " +
                                 (msg ? msg : ""));
            sqlite3_free(msg);
            s.ok = false;
        }
    }

    // A source table's UNIQUE indexes (not partial, not on an expression), each
    // as its columns upper-cased and sorted.
    static std::vector<std::vector<std::string>> unique_sets(sqlite3* h, const std::string& table,
                                                             std::vector<std::string>* names = nullptr)
    {
        std::vector<std::vector<std::string>> out;
        std::vector<std::string>              idx;
        each_row(h, "PRAGMA index_list(" + quote_ident(table) + ")", [&](sqlite3_stmt* st) {
            // seq, name, unique, origin, partial
            if (sqlite3_column_int(st, 2) && !sqlite3_column_int(st, 4) && text_at(st, 3) != "pk")
                idx.push_back(text_at(st, 1));
        });
        for (const std::string& i : idx)
        {
            std::vector<std::string> cols;
            bool                     expr = false;
            each_row(h, "PRAGMA index_info(" + quote_ident(i) + ")", [&](sqlite3_stmt* st) {
                const std::string n = text_at(st, 2);
                if (n.empty())
                    expr = true;
                else
                    cols.push_back(n);
            });
            if (expr || cols.empty())
                continue;
            out.push_back(cols);
            if (names)
                names->push_back(i);
        }
        return out;
    }

    static std::vector<std::string> upper_sorted(std::vector<std::string> v)
    {
        for (std::string& x : v)
            x = upper_of(x);
        std::sort(v.begin(), v.end());
        return v;
    }

    // The source's unique indexes onto the described table (dilc review
    // 2026-10-19, user's decision): an upsert on one of them is valid on the
    // device. One over a column the description leaves out is skipped.
    void copy_unique_indexes(SchemaDb& s, const QryTable& t, sqlite3* src, int& made)
    {
        std::set<std::vector<std::string>> have;
        for (const auto& u : unique_sets(s.db, t.name))
            have.insert(upper_sorted(u));
        for (const auto& u : unique_sets(src, t.name))
        {
            bool described = true;
            for (const std::string& c : u)
            {
                bool found = false;
                for (const QryColumn& dc : t.columns)
                    found = found || upper_of(dc.name) == upper_of(c);
                described = described && found;
            }
            if (!described || !have.insert(upper_sorted(u)).second)
                continue;
            std::string cols;
            for (const std::string& c : u)
                cols += (cols.empty() ? "" : ", ") + quote_ident(c);
            const std::string make = "CREATE UNIQUE INDEX " + quote_ident("dilc_src_" + std::to_string(made++)) +
                                     " ON " + quote_ident(t.name) + " (" + cols + ")";
            sqlite3_exec(s.db, make.c_str(), nullptr, nullptr, nullptr);
            if (s.chain)
                sqlite3_exec(s.chain->db, make.c_str(), nullptr, nullptr, nullptr);
        }
    }

    //-- sources --------------------------------------------------------------

    SourceDb* load_source(const std::string& path, Loc loc, Diags& out)
    {
        auto it = sources_.find(path);
        if (it != sources_.end())
            return it->second->db ? it->second.get() : nullptr;

        std::unique_ptr<SourceDb> s(new SourceDb());
        if (ends_with(path, ".sql"))
        {
            std::string text;
            if (!read_text_file(path, text))
                s->error = "cannot read " + path;
            else if (sqlite3_open(":memory:", &s->db) != SQLITE_OK)
                s->error = "cannot open an in-memory database";
            else
            {
                char* msg = nullptr;
                if (sqlite3_exec(s->db, text.c_str(), nullptr, nullptr, &msg) != SQLITE_OK)
                {
                    s->error = path + " does not run: " + (msg ? msg : "");
                    sqlite3_free(msg);
                    sqlite3_close(s->db);
                    s->db = nullptr;
                }
            }
        }
        else
        {
            if (sqlite3_open_v2(file_uri(path).c_str(), &s->db,
                                SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, nullptr) != SQLITE_OK)
            {
                s->error = "cannot open " + path + " (" + (s->db ? sql_error(s->db) : "?") + ")";
                if (s->db)
                    sqlite3_close(s->db);
                s->db = nullptr;
            }
            else
            {
                // Opening is lazy: this is what finds out it is not a database.
                sqlite3_stmt* st = nullptr;
                if (sqlite3_prepare_v2(s->db, "SELECT count(*) FROM sqlite_master", -1, &st,
                                       nullptr) != SQLITE_OK ||
                    sqlite3_step(st) != SQLITE_ROW)
                {
                    s->error = path + " is not a SQLite database (" + sql_error(s->db) + ")";
                    if (st)
                        sqlite3_finalize(st);
                    sqlite3_close(s->db);
                    s->db = nullptr;
                }
                else
                    sqlite3_finalize(st);
            }
        }

        if (s->db)
        {
            sqlite3_stmt* st = nullptr;
            if (sqlite3_prepare_v2(s->db, "PRAGMA user_version", -1, &st, nullptr) == SQLITE_OK &&
                sqlite3_step(st) == SQLITE_ROW)
                s->user_version = sqlite3_column_int64(st, 0);
            if (st)
                sqlite3_finalize(st);
        }

        SourceDb* raw = s.get();
        const bool ok = raw->db != nullptr;
        if (!ok)
            out.error(loc, raw->error);
        sources_[path] = std::move(s);
        return ok ? raw : nullptr;
    }

    void compare_sources(const QryDatabase& db, SchemaDb& s, Diags& out)
    {
        int64_t max_version = 0;
        for (const QryMigration& m : db.migrations)
            max_version = std::max(max_version, m.version);

        for (const QryTable& t : db.tables)
        {
            const QOpt<std::string>& src = t.source.set ? t.source : db.source;
            if (!src.set)
                continue;
            const std::string path = join_path(db.dir, src.v);
            SourceDb*         sd   = load_source(path, src.loc, out);
            if (!sd)
            {
                s.ok = false;
                continue;
            }

            // A version the migrations do not account for: the database is
            // someone else's, and its counter is theirs.
            if (!db.migrations.empty() && !db.versions_table.set && sd->user_version > max_version)
            {
                out.error(src.loc, "the source " + src.v + " is at user_version " +
                                       std::to_string(sd->user_version) + ", which this Database's "
                                       "migrations (up to " + std::to_string(max_version) +
                                       ") do not account for; a database another program owns "
                                       "wants `versions: table \"...\"` so the migrations keep "
                                       "their count of their own");
                s.ok = false;
            }

            const std::vector<ColInfo> have = SchemaDb::read_columns(sd->db, t.name);
            // Kept only when the source has the table: with `force` on a missing
            // one, has_rowid() asked the source and called it WITHOUT ROWID.
            if (!have.empty())
                source_cols_[&t] = SourceCols{ have, sd->db };
            auto report = [&](const std::string& msg) {
                if (t.force)
                {
                    if (!t.unchecked)
                        out.warn(t.loc, msg + " (forced: `force` turns this into a warning)");
                }
                else
                {
                    out.error(t.loc, msg + "; fix the description, or say `force` to make it a "
                                           "warning");
                    s.ok = false;
                }
            };

            if (have.empty())
            {
                report("the source " + src.v + " has no table called " + t.name);
                continue;
            }
            copy_unique_indexes(s, t, sd->db, unique_made_);
            // A `unique` the description says and the source does not have: the
            // device would take the duplicate the build expects to conflict.
            {
                std::set<std::vector<std::string>> src_sets;
                for (const auto& u : unique_sets(sd->db, t.name))
                    src_sets.insert(upper_sorted(u));
                std::vector<std::string> pk;
                for (const ColInfo& h : have)
                    if (h.pk)
                        pk.push_back(h.name);
                if (!pk.empty())
                    src_sets.insert(upper_sorted(pk));
                auto check = [&](const std::vector<std::string>& cols, const std::string& said) {
                    if (!src_sets.count(upper_sorted(cols)))
                        report("table " + t.name + " says " + said + ", and the source has no unique index "
                               "over exactly those columns");
                };
                for (const QryColumn& c : t.columns)
                    if (c.unique)
                        check({ c.name }, "`unique` on " + c.name);
                for (const QryUnique& u : t.uniques)
                {
                    std::string list;
                    for (const std::string& c : u.columns)
                        list += (list.empty() ? "" : ", ") + c;
                    check(u.columns, "`unique (" + list + ")`");
                }
            }
            for (const QryColumn& c : t.columns)
            {
                const ColInfo* found = nullptr;
                for (const ColInfo& h : have)
                    if (upper_of(h.name) == upper_of(c.name))
                        found = &h;
                if (!found)
                {
                    report("table " + t.name + " describes a column " + c.name +
                           ", and the source has none");
                    continue;
                }
                if (found->aff == Aff::None)
                {
                    if (!t.unchecked)
                        out.warn(c.loc, "the column " + t.name + "." + c.name + " is declared with no "
                                        "type in the source, so any type matches; the description "
                                        "is all that says it is " + qcol_type_name(c.type) +
                                        " (`unchecked` on the table silences this)");
                    continue;
                }
                if (!type_matches(c.type, found->aff))
                    report("table " + t.name + " describes " + c.name + " as " +
                           qcol_type_name(c.type) + ", and the source declares it " +
                           (found->decl.empty() ? "" : found->decl + ", which is ") +
                           aff_name(found->aff));
            }
        }
    }

    //-- queries --------------------------------------------------------------

    struct Rendered
    {
        std::string                sql;
        std::vector<const QPiece*> binds;   // in the order of ?1, ?2, ...
        // Where each Text piece starts in `sql`: an SQL error's place, mapped
        // back to the .qry (dilc review 2026-10-19).
        std::vector<std::pair<size_t, const QPiece*>> texts;
    };

    // Text and Bind pieces only; a Hole is the caller's to fill. The pointer a
    // bind keeps is to the piece it was given, so it must not be a temporary.
    static void render_piece(const QPiece& p, Rendered& r)
    {
        if (p.kind == QPiece::Text)
        {
            r.texts.push_back({ r.sql.size(), &p });
            r.sql += p.text;
        }
        else if (p.kind == QPiece::Bind)
        {
            r.binds.push_back(&p);
            r.sql += "?" + std::to_string(r.binds.size());
        }
    }

    static void render_pieces(const QTemplate& pieces, Rendered& r)
    {
        for (const QPiece& p : pieces)
            render_piece(p, r);
    }

    // Every bind an enum property has without a suffix: the pieces that need
    // their column found.
    void collect_enum_binds(const QryQuery& q, const QExpr& e, std::vector<const QPiece*>& out)
    {
        switch (e.kind)
        {
        case QExprKind::Str:
            for (const QPiece& p : e.frag)
                if (needs_column(q, p))
                    out.push_back(&p);
            break;
        case QExprKind::Ternary:
            collect_enum_binds(q, *e.b2, out);
            collect_enum_binds(q, *e.c, out);
            break;
        case QExprKind::Binary:
            if (e.text == "+")
            {
                collect_enum_binds(q, *e.a, out);
                collect_enum_binds(q, *e.b2, out);
            }
            break;
        default:
            break;
        }
    }

    static const QryProp* prop_of(const QryQuery& q, const std::string& name)
    {
        for (const QryProp& p : q.props)
            if (p.name == name)
                return &p;
        return nullptr;
    }

    bool needs_column(const QryQuery& q, const QPiece& p)
    {
        if (p.kind != QPiece::Bind || !p.as.empty())
            return false;
        const QryProp* prop = prop_of(q, p.text);
        return prop && prop->type.kind == QType::Enum;
    }

    // The tables a rendered statement names, with their aliases.
    struct TableRef
    {
        std::string name, alias;
    };

    static std::vector<TableRef> tables_of(const std::vector<STok>& t)
    {
        std::vector<TableRef> out;
        for (size_t i = 0; i < t.size(); ++i)
        {
            const bool from = is_kw(t[i], "FROM");
            if (!(from || is_kw(t[i], "JOIN") || is_kw(t[i], "UPDATE") || is_kw(t[i], "INTO")))
                continue;
            size_t j = i + 1;
            for (;;)
            {
                if (j < t.size() && is_kw(t[j], "OR"))   // UPDATE OR REPLACE t
                    j += 2;
                if (j >= t.size() || t[j].k != STok::Ident)
                    break;
                TableRef r;
                r.name = t[j].text;
                ++j;
                if (j + 1 < t.size() && is_p(t[j], ".") && t[j + 1].k == STok::Ident)
                {
                    r.name = t[j + 1].text;   // schema.table
                    j += 2;
                }
                if (j < t.size() && is_kw(t[j], "AS"))
                    ++j;
                static const char* const kStop[] = { "WHERE", "JOIN", "LEFT", "RIGHT", "INNER",
                                                     "CROSS", "NATURAL", "ON", "USING", "GROUP",
                                                     "ORDER", "LIMIT", "SET", "VALUES", "SELECT",
                                                     "FULL", "OUTER", "HAVING", "WINDOW", "UNION",
                                                     "EXCEPT", "INTERSECT", "RETURNING", "DEFAULT",
                                                     "OFFSET", "INDEXED", "NOT" };
                if (j < t.size() && t[j].k == STok::Ident)
                {
                    bool stop = false;
                    if (!t[j].quoted)
                        for (const char* w : kStop)
                            stop = stop || t[j].up == w;
                    if (!stop)
                    {
                        r.alias = t[j].text;
                        ++j;
                    }
                }
                out.push_back(r);
                if (from && j < t.size() && is_p(t[j], ","))
                {
                    ++j;
                    continue;
                }
                break;
            }
        }
        return out;
    }

    struct ColRef
    {
        bool        known = false;
        std::string qual, name;
        std::string table;   // the table it is written to, when that is certain (UPDATE ... SET, INSERT INTO)
    };

    // What column each ?N is compared with or written to, where the statement
    // has one of the plain shapes.
    static std::map<int, ColRef> bind_columns(const std::vector<STok>& t)
    {
        std::map<int, ColRef> out;

        auto col_before = [&](size_t at, ColRef& c) {
            // t[at] is the token right before an operator: an identifier, maybe
            // qualified.
            if (at >= t.size() || t[at].k != STok::Ident)
                return false;
            c.name = t[at].text;
            if (at >= 2 && is_p(t[at - 1], ".") && t[at - 2].k == STok::Ident)
                c.qual = t[at - 2].text;
            c.known = true;
            return true;
        };

        auto is_cmp = [&](const STok& x) {
            return x.k == STok::Punct && (x.text == "=" || x.text == "==" || x.text == "!=" ||
                                          x.text == "<>" || x.text == "<" || x.text == ">" ||
                                          x.text == "<=" || x.text == ">=");
        };

        // The SET list of the statement's own UPDATE: an assignment there names
        // a column of the UPDATE's table, whatever a subquery elsewhere reads
        // (dilc review 2026-10-19: `SET state = {st} WHERE id IN (SELECT ...
        // FROM u WHERE state = ...)` looked `state` up in both tables).
        std::string upd_table;
        size_t      set_from = t.size(), set_to = t.size();
        {
            int depth = 0;
            for (size_t k = 0; k < t.size(); ++k)
            {
                if (is_p(t[k], "("))
                    ++depth;
                else if (is_p(t[k], ")"))
                    --depth;
                else if (depth == 0 && is_kw(t[k], "UPDATE"))
                {
                    size_t j = k + 1;
                    if (k > 0 && is_kw(t[k - 1], "DO"))
                    {
                        // ON CONFLICT ... DO UPDATE SET: the INSERT's table.
                        for (size_t b = 0; b + 1 < k; ++b)
                            if (is_kw(t[b], "INTO") && t[b + 1].k == STok::Ident)
                            {
                                upd_table = t[b + 1].text;
                                if (b + 3 < k && is_p(t[b + 2], ".") && t[b + 3].k == STok::Ident)
                                    upd_table = t[b + 3].text;
                                break;
                            }
                    }
                    else
                    {
                        if (j < t.size() && is_kw(t[j], "OR"))
                            j += 2;
                        if (j < t.size() && t[j].k == STok::Ident)
                        {
                            upd_table = t[j].text;
                            if (j + 2 < t.size() && is_p(t[j + 1], ".") && t[j + 2].k == STok::Ident)
                                upd_table = t[j + 2].text;
                        }
                    }
                    int d2 = 0;
                    for (size_t m = j; m < t.size(); ++m)
                    {
                        if (is_p(t[m], "("))
                            ++d2;
                        else if (is_p(t[m], ")"))
                            --d2;
                        else if (d2 == 0 && set_from == t.size() && is_kw(t[m], "SET"))
                            set_from = m;
                        else if (d2 == 0 && set_from != t.size() &&
                                 (is_kw(t[m], "WHERE") || is_kw(t[m], "FROM") || is_kw(t[m], "RETURNING") ||
                                  is_kw(t[m], "ORDER") || is_kw(t[m], "LIMIT")))
                        {
                            set_to = m;
                            break;
                        }
                    }
                    break;
                }
            }
        }
        auto in_set = [&](size_t i) {
            if (upd_table.empty() || i <= set_from || i >= set_to)
                return false;
            int depth = 0;   // at the SET list's own level, not inside a value's parentheses
            for (size_t k = set_from; k < i; ++k)
            {
                if (is_p(t[k], "("))
                    ++depth;
                else if (is_p(t[k], ")"))
                    --depth;
            }
            return depth == 0;
        };

        for (size_t i = 0; i < t.size(); ++i)
        {
            if (t[i].k != STok::Param || t[i].param <= 0)
                continue;
            ColRef c;

            // column <op> ?N
            if (i >= 2 && is_cmp(t[i - 1]) && col_before(i - 2, c))
            {
                if (t[i - 1].text == "=" && c.qual.empty() && in_set(i))
                    c.table = upd_table;
                out[t[i].param] = c;
                continue;
            }
            // ?N <op> column
            if (i + 2 < t.size() && is_cmp(t[i + 1]))
            {
                ColRef r;
                size_t k = i + 2;
                if (t[k].k == STok::Ident)
                {
                    // qualified?  a.b
                    if (k + 2 < t.size() && is_p(t[k + 1], ".") && t[k + 2].k == STok::Ident)
                    {
                        r.qual = t[k].text;
                        r.name = t[k + 2].text;
                    }
                    else
                        r.name = t[k].text;
                    r.known = true;
                    out[t[i].param] = r;
                    continue;
                }
            }
            // column [NOT] IN ( ... ?N ... )
            {
                int    depth = 0;
                size_t j     = i;
                bool   found = false;
                while (j > 0)
                {
                    --j;
                    if (is_p(t[j], ")"))
                        ++depth;
                    else if (is_p(t[j], "("))
                    {
                        if (depth == 0)
                        {
                            found = true;
                            break;
                        }
                        --depth;
                    }
                    else if (depth == 0 && !(t[j].k == STok::Param || is_p(t[j], ",")))
                        break;
                }
                if (found && j >= 1 && is_kw(t[j - 1], "IN"))
                {
                    size_t at = j >= 2 && is_kw(t[j - 2], "NOT") ? j - 3 : j - 2;
                    if (j >= 2 && col_before(at, c))
                    {
                        out[t[i].param] = c;
                        continue;
                    }
                }
            }
            // col BETWEEN ?N AND ?M
            if (i >= 2 && is_kw(t[i - 1], "BETWEEN") && col_before(i - 2, c))
            {
                out[t[i].param] = c;
                continue;
            }
            if (i >= 4 && is_kw(t[i - 1], "AND") && t[i - 2].k == STok::Param &&
                is_kw(t[i - 3], "BETWEEN") && col_before(i - 4, c))
            {
                out[t[i].param] = c;
                continue;
            }
        }

        // INSERT ... INTO t (a, b) VALUES (?1, ?2), (?3, ?4)
        for (size_t i = 0; i < t.size(); ++i)
        {
            if (!is_kw(t[i], "INTO"))
                continue;
            size_t      j = i + 1;
            std::string into;
            if (j < t.size() && t[j].k == STok::Ident)
            {
                into = t[j].text;
                ++j;
            }
            if (j + 1 < t.size() && is_p(t[j], ".") && t[j + 1].k == STok::Ident)
            {
                into = t[j + 1].text;
                j += 2;
            }
            if (j >= t.size() || !is_p(t[j], "("))
                continue;
            std::vector<std::string> cols;
            ++j;
            while (j < t.size() && !is_p(t[j], ")"))
            {
                if (t[j].k == STok::Ident)
                    cols.push_back(t[j].text);
                ++j;
            }
            ++j;
            if (j >= t.size() || !is_kw(t[j], "VALUES"))
                continue;
            ++j;
            while (j < t.size() && is_p(t[j], "("))
            {
                ++j;
                size_t idx = 0;
                int    depth = 0;
                bool   only_param = true;   // this element is exactly one ?N
                const STok* param = nullptr;
                size_t      count = 0;
                while (j < t.size() && !(depth == 0 && is_p(t[j], ")")))
                {
                    if (is_p(t[j], "("))
                        ++depth;
                    else if (is_p(t[j], ")"))
                        --depth;
                    if (depth == 0 && is_p(t[j], ","))
                    {
                        if (only_param && param && idx < cols.size())
                        {
                            ColRef r;
                            r.known = true;
                            r.name  = cols[idx];
                            r.table = into;
                            out[param->param] = r;
                        }
                        ++idx;
                        only_param = true;
                        param      = nullptr;
                        count      = 0;
                    }
                    else
                    {
                        ++count;
                        if (t[j].k == STok::Param && count == 1)
                            param = &t[j];
                        else
                            only_param = false;
                    }
                    ++j;
                }
                if (only_param && param && idx < cols.size())
                {
                    ColRef r;
                    r.known = true;
                    r.name  = cols[idx];
                    r.table = into;
                    out[param->param] = r;
                }
                ++j;   // the ')'
                if (j < t.size() && is_p(t[j], ","))
                    ++j;
                else
                    break;
            }
        }
        return out;
    }

    // -1: cannot tell; 0: an integer column; 1: a text column.
    int enum_binding_of(SchemaDb& s, const std::vector<TableRef>& tabs, const ColRef& c)
    {
        if (!c.known)
            return -1;
        std::set<int> seen;
        // The table it is written to, when the statement says: only that one.
        std::vector<TableRef> only;
        if (!c.table.empty())
        {
            TableRef r;
            r.name = c.table;
            only.push_back(r);
        }
        for (const TableRef& t : c.table.empty() ? tabs : only)
        {
            if (!c.qual.empty() && upper_of(c.qual) != upper_of(t.alias.empty() ? t.name : t.alias) &&
                upper_of(c.qual) != upper_of(t.name))
                continue;
            for (const ColInfo& col : s.columns(t.name))
            {
                if (upper_of(col.name) != upper_of(c.name))
                    continue;
                if (col.aff == Aff::Integer || col.aff == Aff::Numeric)
                    seen.insert(0);
                else if (col.aff == Aff::Text)
                    seen.insert(1);
                else
                    seen.insert(-1);
            }
        }
        if (seen.size() != 1)
            return -1;
        return *seen.begin();
    }

    // Works out, for each enum bind in a rendered statement, whether it binds
    // as an int or as text. False (after an error) when it cannot.
    void type_binds(QryQuery& q, SchemaDb& s, const Rendered& r, std::set<int>& done,
                    std::set<int>& reported)
    {
        bool any = false;
        for (const QPiece* b : r.binds)
            any = any || needs_column(q, *b);
        if (!any)
            return;

        const std::vector<STok>     toks = sql_tokens(r.sql);
        const std::vector<TableRef> tabs = tables_of(toks);
        const std::map<int, ColRef> cols = bind_columns(toks);

        for (size_t n = 0; n < r.binds.size(); ++n)
        {
            const QPiece* b = r.binds[n];
            if (!needs_column(q, *b))
                continue;
            auto ci = cols.find((int)n + 1);
            const int as = ci == cols.end() ? -1 : enum_binding_of(s, tabs, ci->second);
            if (as < 0)
            {
                if (reported.insert(b->id).second)
                    d_.error(b->loc, "{" + b->text + "} is an enum, and it binds as the integer or "
                                     "the name by the type of the column it meets; here that "
                                     "column is not one this build can tell -- say " + "{" + b->text +
                                     ":int} or {" + b->text + ":text}");
                continue;
            }
            auto had = q.checked.bind_as.find(b->id);
            if (had != q.checked.bind_as.end() && had->second != as)
            {
                if (reported.insert(b->id).second)
                    d_.error(b->loc, "{" + b->text + "} meets an integer column in one form of this "
                                     "query and a text column in another; say {" + b->text +
                                     ":int} or {" + b->text + ":text}");
                continue;
            }
            q.checked.bind_as[b->id] = as;
            done.insert(b->id);
        }
    }

    // A list property's {bind} writes one ?N per element at run time -- and a
    // no-row subquery for none -- which reads as SQL only as the whole list of
    // an IN (...). Anywhere else (`a = {xs}`), two elements make `a = ?,?`, a
    // syntax error on the phone (dilc review pass 2, 2026-10-18).
    void check_list_binds(const QryQuery& q, const Rendered& r, std::set<int>& reported)
    {
        bool any = false;
        for (const QPiece* b : r.binds)
        {
            const QryProp* p = prop_of(q, b->text);
            any = any || (p && qtype_is_list(p->type.kind));
        }
        if (!any)
            return;
        const std::vector<STok> t = sql_tokens(r.sql);
        for (size_t i = 0; i < t.size(); ++i)
        {
            if (t[i].k != STok::Param || t[i].param <= 0 || (size_t)t[i].param > r.binds.size())
                continue;
            const QPiece*  b = r.binds[(size_t)t[i].param - 1];
            const QryProp* p = prop_of(q, b->text);
            if (!p || !qtype_is_list(p->type.kind))
                continue;
            const bool alone = i >= 2 && is_p(t[i - 1], "(") && is_kw(t[i - 2], "IN") &&
                               i + 1 < t.size() && is_p(t[i + 1], ")");
            if (!alone && reported.insert(b->id).second)
                d_.error(b->loc, "{" + b->text + "} is " + qry_a(qtype_name(p->type.kind)) +
                                     ", and a list binds inside IN (...), alone between the parens "
                                     "-- at run time it becomes one mark per element, which is SQL "
                                     "nowhere else: write `IN ({" + b->text + "})`");
        }
    }

    //-- generated statements -------------------------------------------------
    //
    // `kind:` with no `query:`. A select, and an update or delete that says
    // `set`, `where` or `limit:`, are *fragment statements*: dilc writes the SQL
    // text around the lines the block gave and the ordinary template pipeline
    // (holes, variants, binds) takes over. Everything else -- insert, upsert,
    // and an update or delete with neither -- is a *column statement*, written
    // at run time from the columns the block's `map` lines pair with the
    // members of an instance (or with its properties); which columns there are
    // can depend on the values, so this pass checks every form (plan.cols and
    // dil/sql/dil_sql_gen.h, which the runtime uses for the same text).

    // A column a statement can name.
    struct GCol
    {
        std::string name;
        Aff         aff         = Aff::None;
        bool        key         = false;
        bool        has_default = false;   // the database fills it
        bool        readonly    = false;   // generated: read, never written
        bool        notnull     = false;   // NOT NULL
    };

    struct TableInfo
    {
        bool                     exists = false;
        std::string              name;
        std::vector<GCol>        cols;          // in the table's order, a virtual table's hidden ones left out
        std::vector<std::string> pk;            // the key's columns, in the key's order
        bool                     without_rowid = false;
        bool                     rowid_alias   = false;   // one integer key, which the database fills
    };

    // Whether `target` names the table's key or a whole unique index of it, as an
    // ON CONFLICT clause needs -- asked of the schema here because the 3.22 form
    // of an upsert (--sqlite android) has no such clause for SQLite to refuse.
    // Compared as sets, without regard to case; a partial index or one on an
    // expression does not count, as it does not for ON CONFLICT without a WHERE.
    static bool unique_target(sqlite3* h, const TableInfo& ti, const std::vector<std::string>& target,
                              std::string* why = nullptr)
    {
        std::set<std::string> want;
        for (const std::string& c : target)
            want.insert(upper_of(c));
        std::set<std::string> key;
        for (const std::string& c : ti.pk)
            key.insert(upper_of(c));
        // The PRIMARY KEY is a fine target too -- but one implemented as an
        // index (a TEXT key's sqlite_autoindex) is in the list below and gets
        // the same collation check: `PRIMARY KEY (a COLLATE NOCASE)` over a
        // BINARY column is as unfaithful as the unique-index case, and the old
        // fast path returned before looking (dilc review pass 2, 2026-10-18).
        // A key with no index of its own (the rowid alias) is answered after
        // the scan.
        const bool is_pk = !want.empty() && key == want;

        std::vector<std::string> indexes;
        const std::string list = "PRAGMA index_list(" + quote_ident(ti.name) + ")";
        sqlite3_stmt*     st   = nullptr;
        if (sqlite3_prepare_v2(h, list.c_str(), -1, &st, nullptr) == SQLITE_OK)
        {
            // seq, name, unique, origin, partial
            while (sqlite3_step(st) == SQLITE_ROW)
                if (sqlite3_column_int(st, 2) && !sqlite3_column_int(st, 4))
                {
                    const unsigned char* n = sqlite3_column_text(st, 1);
                    if (n)
                        indexes.push_back((const char*)n);
                }
        }
        if (st)
            sqlite3_finalize(st);

        bool index_matched = false;   // some index has exactly the target's columns
        for (const std::string& idx : indexes)
        {
            // index_xinfo, not index_info: the collation each column is
            // indexed under matters too (dilc review 2026-10-18).
            const std::string info = "PRAGMA index_xinfo(" + quote_ident(idx) + ")";
            std::set<std::string>                            cols;
            std::vector<std::pair<std::string, std::string>> colls;   // column -> index collation
            bool                                             expr = false;
            st = nullptr;
            if (sqlite3_prepare_v2(h, info.c_str(), -1, &st, nullptr) == SQLITE_OK)
            {
                // seqno, cid, name (NULL for an expression), desc, coll, key
                while (sqlite3_step(st) == SQLITE_ROW)
                {
                    if (!sqlite3_column_int(st, 5))
                        continue;   // rowid tail, not one of the index's own
                    const unsigned char* n  = sqlite3_column_text(st, 2);
                    const unsigned char* co = sqlite3_column_text(st, 4);
                    if (n)
                    {
                        cols.insert(upper_of((const char*)n));
                        colls.push_back({ (const char*)n, co ? upper_of((const char*)co) : "BINARY" });
                    }
                    else
                        expr = true;
                }
            }
            if (st)
                sqlite3_finalize(st);
            if (expr || cols != want)
                continue;
            index_matched = true;
            // `CREATE UNIQUE INDEX i ON t(name COLLATE NOCASE)` over a BINARY
            // column: the rewrite's UPDATE compares with the COLUMN's
            // collation, so real ON CONFLICT would update where the rewrite
            // inserts a duplicate. Faithful only when they agree.
            bool agree = true;
            for (const auto& ic : colls)
            {
                const char* col_coll = nullptr;
                if (sqlite3_table_column_metadata(h, nullptr, ti.name.c_str(), ic.first.c_str(),
                                                  nullptr, &col_coll, nullptr, nullptr,
                                                  nullptr) != SQLITE_OK)
                    continue;
                const std::string cc = upper_of(col_coll ? col_coll : "BINARY");
                if (cc != ic.second)
                {
                    agree = false;
                    if (why)
                        *why = "the unique index " + idx + " collates " + ic.first + " " + ic.second +
                               " while the column compares " + cc + ", and the 3.22 rewrite's UPDATE "
                               "uses the column's; declare the collation on the COLUMN, or target "
                               "the PRIMARY KEY";
                }
            }
            if (agree)
                return true;
        }
        // The key with no index of its own to collate differently: the rowid
        // alias, or one the engine does not list. A key whose index was in the
        // scan and disagreed stays refused.
        return is_pk && !index_matched;
    }

    static bool has_rowid(sqlite3* h, const std::string& table)
    {
        const std::string sql = "SELECT rowid FROM " + quote_ident(table) + " LIMIT 0";
        sqlite3_stmt*     st  = nullptr;
        const int         rc  = sqlite3_prepare_v2(h, sql.c_str(), -1, &st, nullptr);
        if (st)
            sqlite3_finalize(st);
        return rc == SQLITE_OK;
    }

    // What the schema, the description and the source together say of a table.
    TableInfo table_info(const QryQuery& q, SchemaDb& s, const std::string& table)
    {
        TableInfo                   ti;
        const std::vector<ColInfo>& have = s.columns(table);
        if (have.empty())
            return ti;
        ti.exists = true;
        ti.name   = table;

        const QryTable* dt = nullptr;
        for (const QryTable& t : q.db->tables)
            if (upper_of(t.name) == upper_of(table))
                dt = &t;
        const SourceCols* src = nullptr;
        if (dt)
        {
            auto it = source_cols_.find(dt);
            if (it != source_cols_.end())
                src = &it->second;
        }
        ti.without_rowid = !has_rowid(src && src->db ? src->db : s.db, table);

        std::vector<std::pair<int, std::string>> keyed;
        std::string                              key_decl;
        for (size_t i = 0; i < have.size(); ++i)
        {
            const ColInfo& c = have[i];
            if (c.hidden == 1)
                continue;
            GCol g;
            g.name        = c.name;
            g.aff         = c.aff;
            g.key         = c.pk;
            g.has_default = c.has_dflt;
            g.readonly    = c.hidden == 2 || c.hidden == 3;
            g.notnull     = c.notnull;
            int         pos  = c.pk_pos ? c.pk_pos : 0;
            std::string decl = c.decl;
            if (dt)
                for (const QryColumn& dc : dt->columns)
                    if (upper_of(dc.name) == upper_of(c.name))
                    {
                        g.key         = g.key || dc.key;
                        g.has_default = g.has_default || dc.has_default;
                        g.readonly    = g.readonly || dc.readonly;
                    }
            if (src)
                for (const ColInfo& sc : src->cols)
                    if (upper_of(sc.name) == upper_of(c.name))
                    {
                        g.key         = g.key || sc.pk;
                        g.has_default = g.has_default || sc.has_dflt;
                        g.notnull     = g.notnull || sc.notnull;   // the description carries none
                        g.readonly    = g.readonly || sc.hidden == 2 || sc.hidden == 3;
                        if (sc.pk_pos)
                            pos = sc.pk_pos;
                        decl = sc.decl;
                    }
            if (g.key)
            {
                keyed.push_back({ pos ? pos : 1000 + (int)i, g.name });
                key_decl = decl;
            }
            ti.cols.push_back(std::move(g));
        }
        std::stable_sort(keyed.begin(), keyed.end(),
                         [](const std::pair<int, std::string>& a, const std::pair<int, std::string>& b) {
                             return a.first < b.first;
                         });
        for (const auto& k : keyed)
            ti.pk.push_back(k.second);

        // A table's one INTEGER PRIMARY KEY is its rowid: the database gives it a
        // value when a row goes in without one.
        if (ti.pk.size() == 1 && !ti.without_rowid && upper_of(key_decl) == "INTEGER")
        {
            ti.rowid_alias = true;
            for (GCol& g : ti.cols)
                if (g.key)
                    g.has_default = true;
        }
        return ti;
    }

    static const GCol* find_col(const TableInfo& ti, const std::string& name)
    {
        for (const GCol& c : ti.cols)
            if (upper_of(c.name) == upper_of(name))
                return &c;
        return nullptr;
    }

    std::vector<std::string> col_names(const TableInfo& ti) const
    {
        std::vector<std::string> v;
        for (const GCol& c : ti.cols)
            v.push_back(c.name);
        return v;
    }

    // -- the template pieces of a fragment statement --

    struct PieceWriter
    {
        QryFile&  f;
        Loc       loc;
        QTemplate out;

        void text(const std::string& s)
        {
            if (s.empty())
                return;
            if (!out.empty() && out.back().kind == QPiece::Text)
            {
                out.back().text += s;
                return;
            }
            QPiece p;
            p.kind = QPiece::Text;
            p.loc  = loc;
            p.text = s;
            out.push_back(std::move(p));
        }
        void copy(const QTemplate& t)
        {
            for (const QPiece& p : t)
            {
                if (p.kind == QPiece::Text)
                    text(p.text);
                else
                    out.push_back(p);
            }
        }
        void bind(const std::string& prop, Loc l)
        {
            QPiece p;
            p.kind = QPiece::Bind;
            p.loc  = l;
            p.text = prop;
            p.id   = f.next_id++;
            out.push_back(std::move(p));
        }
        static QTemplate text_piece(const std::string& s, Loc l)
        {
            QTemplate t;
            if (!s.empty())
            {
                QPiece p;
                p.kind = QPiece::Text;
                p.loc  = l;
                p.text = s;
                t.push_back(std::move(p));
            }
            return t;
        }
        static QExprPtr str_expr(const QTemplate& frag, const std::string& raw, Loc l)
        {
            QExprPtr e = std::make_shared<QExpr>();
            e->kind    = QExprKind::Str;
            e->loc     = l;
            e->text    = raw;
            e->frag    = frag;
            return e;
        }
        // {{ cond ? yes : no }}
        void hole(const QExprPtr& cond, const QTemplate& yes, const std::string& yes_raw,
                  const QTemplate& no, const std::string& no_raw, Loc l)
        {
            QExprPtr t = std::make_shared<QExpr>();
            t->kind    = QExprKind::Ternary;
            t->loc     = l;
            t->a       = cond;
            t->b2      = str_expr(yes, yes_raw, l);
            t->c       = str_expr(no, no_raw, l);
            QPiece p;
            p.kind = QPiece::Hole;
            p.loc  = l;
            p.expr = t;
            p.id   = f.next_id++;
            out.push_back(std::move(p));
        }
    };

    QExprPtr name_expr(const std::string& name, Loc l) const
    {
        QExprPtr e = std::make_shared<QExpr>();
        e->kind    = QExprKind::Name;
        e->loc     = l;
        e->text    = name;
        return e;
    }

    static QTemplate wrap(const std::string& before, const QTemplate& mid, const std::string& after, Loc l)
    {
        QTemplate t = PieceWriter::text_piece(before, l);
        for (const QPiece& p : mid)
            t.push_back(p);
        if (!after.empty())
        {
            QTemplate a = PieceWriter::text_piece(after, l);
            t.push_back(a[0]);
        }
        return t;
    }

    // A `limit:` / `offset:` value as the pieces after its keyword: a number is
    // text, a property a bind -- and an optional property that is not set leaves
    // the clause out (`LIMIT NULL` is an error in SQLite), or `fallback` in its
    // place.
    void write_limit(PieceWriter& w, const QryQuery& q, const QOpt<QryLimit>& l, const char* kw,
                     const std::string& fallback)
    {
        const std::string kwt = std::string(" ") + kw + " ";
        if (!l.v.is_prop)
        {
            w.text(kwt + std::to_string(l.v.value));
            return;
        }
        const QryProp* p = prop_of(q, l.v.prop);
        if (p && p->omit)
        {
            QTemplate yes = PieceWriter::text_piece(kwt, l.loc);
            QPiece    b;
            b.kind = QPiece::Bind;
            b.loc  = l.loc;
            b.text = l.v.prop;
            b.id   = f_.next_id++;
            yes.push_back(b);
            w.hole(name_expr(l.v.prop, l.loc), yes, kwt + "{" + l.v.prop + "}",
                   PieceWriter::text_piece(fallback, l.loc), fallback, l.loc);
            return;
        }
        w.text(kwt);
        w.bind(l.v.prop, l.loc);
    }

    // ` WHERE (a) AND (b) {{ ... }}`: the `where` lines that always apply, then
    // the ones with a `when`, each behind its own hole. With only conditional
    // lines the WHERE is `WHERE 1`, so the first one that is taken has an AND to
    // follow.
    // The member a column of the instance's row is read from: an explicit
    // `map col -> member`, else the column's own name (or its camelCase under
    // `map natural camel`).
    static std::string member_for(const QryQuery& q, const std::string& col)
    {
        bool camel = false;
        for (const QryMap& m : q.maps)
        {
            if (m.kind == QryMap::NaturalCamel)
                camel = true;
            if (m.kind == QryMap::Column && upper_of(m.column) == upper_of(col))
                return m.member;
        }
        return camel ? qry_camel(col) : col;
    }

    void write_where(PieceWriter& w, const QryQuery& q, const TableInfo* ti = nullptr)
    {
        // An update or delete given a row and no `where`: the row's key finds
        // it, read off the instance.
        const QKind kind = q.kind.set ? (QKind)q.kind.v : QKind::Select;
        if (ti && q.instance.set && q.wheres.empty() && !q.where_all &&
            (kind == QKind::Update || kind == QKind::Delete))
        {
            if (ti->pk.empty())
            {
                d_.error(q.kind.loc, "a generated " + std::string(qkind_name(kind)) + " given a row and no "
                                         "`where` finds it by the table's key, and " + ti->name +
                                         " has none; say `where` lines");
                return;
            }
            w.text(" WHERE ");
            for (size_t i = 0; i < ti->pk.size(); ++i)
            {
                if (i)
                    w.text(" AND ");
                w.text(gen::quote(ti->pk[i]) + " = ");
                w.bind(q.row_name() + "." + member_for(q, ti->pk[i]), q.kind.loc);
            }
            return;
        }
        std::vector<const QryClause*> always, cond;
        for (const QryClause& c : q.wheres)
            (c.when ? cond : always).push_back(&c);
        if (!always.empty())
        {
            w.text(" WHERE ");
            for (size_t i = 0; i < always.size(); ++i)
            {
                if (i)
                    w.text(" AND ");
                w.text("(");
                w.copy(always[i]->frag);
                w.text(")");
            }
        }
        else if (!cond.empty())
            w.text(" WHERE 1");
        for (const QryClause* c : cond)
            w.hole(c->when, wrap(" AND (", c->frag, ")", c->loc), " AND (" + c->text + ")",
                   QTemplate(), "", c->loc);
    }

    // ` RETURNING "id", "created_at"`, or "" when the block says none; a column
    // the table lacks is an error.
    std::string returning_clause(const QryQuery& q, const TableInfo& ti)
    {
        if (!q.returning.set)
            return std::string();
        std::string s;
        for (const std::string& n : q.returning_cols)
        {
            const GCol* c = n == "*" ? nullptr : find_col(ti, n);
            if (n != "*" && !c)
            {
                d_.error(q.returning.loc, "`returning \"" + q.returning.v + "\"`: table " + ti.name +
                                              " has no column called " + n + did_you_mean(n, col_names(ti)));
                return std::string();
            }
            s += (s.empty() ? " RETURNING " : ", ") + (c ? gen::quote(c->name) : std::string("*"));
        }
        return s;
    }

    // The statement a fragment kind comes to, written into `q.tmpl`.
    bool generate_fragment(QryQuery& q, const TableInfo& ti)
    {
        const QKind kind = (QKind)q.kind.v;
        PieceWriter w{ f_, q.kind.loc, QTemplate() };

        if (kind == QKind::Select)
        {
            std::string cols;
            for (size_t i = 0; i < ti.cols.size(); ++i)
                cols += (i ? ", " : "") + gen::quote(ti.cols[i].name);
            w.text("SELECT " + cols + " FROM " + gen::quote(ti.name));
            write_where(w, q, &ti);
            if (q.order.set)
            {
                w.text(" ORDER BY ");
                w.copy(q.order_tmpl);
            }
            const QReturns r = (QReturns)q.returns.v;
            if (q.limit.set)
                write_limit(w, q, q.limit, "LIMIT", q.offset.set ? " LIMIT -1" : "");
            else if (q.offset.set)
                w.text(" LIMIT -1");
            else if (r == QReturns::One || r == QReturns::Exists)
                w.text(" LIMIT 1");
            if (q.offset.set)
                write_limit(w, q, q.offset, "OFFSET", "");
        }
        else if (kind == QKind::Update || kind == QKind::Delete)
        {
            if (kind == QKind::Update)
            {
                w.text("UPDATE " + gen::quote(ti.name) + " SET ");
                for (size_t i = 0; i < q.sets.size(); ++i)
                {
                    if (i)
                        w.text(", ");
                    w.copy(q.sets[i].frag);
                }
            }
            else
                w.text("DELETE FROM " + gen::quote(ti.name));

            if (!q.limit.set)
                write_where(w, q, &ti);
            else
            {
                // A generated update or delete has no LIMIT of its own to lean on:
                // the rows are picked by a sub-select, on the rowid (or the key of
                // a WITHOUT ROWID table).
                std::string key = "rowid";
                if (ti.without_rowid)
                {
                    if (ti.pk.size() != 1)
                    {
                        d_.error(q.limit.loc, "`limit:` on a " + std::string(qkind_name(kind)) +
                                                  " of table " + ti.name + ", which is WITHOUT ROWID and has " +
                                                  (ti.pk.empty() ? "no key" : "a key of several columns") +
                                                  ", has no row to pick by; use `where` instead");
                        return false;
                    }
                    key = gen::quote(ti.pk[0]);
                }
                w.text(" WHERE " + key + " IN (SELECT " + key + " FROM " + gen::quote(ti.name));
                write_where(w, q, &ti);
                if (q.order.set)
                {
                    w.text(" ORDER BY ");
                    w.copy(q.order_tmpl);
                }
                write_limit(w, q, q.limit, "LIMIT", "");
                w.text(")");
                q.plan.limit_form = true;
            }
            const std::string ret = returning_clause(q, ti);
            if (!ret.empty())
                w.text(ret);
        }
        q.tmpl = std::move(w.out);

        const size_t before = d_.items().size();
        qry_check_template(q, f_, d_);
        return d_.items().size() == before;
    }

    // -- a column statement --

    bool enum_literal_ok(const QryMap& mp)
    {
        if (!mp.has_on_null || mp.on_null.kind != QType::Enum)
            return true;
        const QryEnum* e = nullptr;
        for (const QryEnum& x : f_.enums)
            if (x.name == mp.on_null_enum)
                e = &x;
        bool ok = false;
        if (e)
            for (const QryEnumValue& v : e->values)
                ok = ok || v.name == mp.on_null.text;
        if (!ok)
            d_.error(mp.loc, "`on null " + mp.on_null_enum + "." + mp.on_null.text + "`: " +
                                 (e ? mp.on_null_enum + " has no such value"
                                    : "there is no enum called " + mp.on_null_enum));
        return ok;
    }

    // The SQL of one form of a column statement, from the columns it writes.
    // Under --sqlite android an upsert is 3.22's (gen::upsert_sql_322), which may
    // be two statements: the UPDATE run first goes to `update_first`.
    static std::string column_sql(QKind kind, const TableInfo& ti, const std::vector<const GenCol*>& used,
                                  const std::vector<std::string>& conflict, std::string& update_first)
    {
        update_first.clear();
        std::vector<std::string> values, keys, table_keys;
        for (const GenCol* g : used)
        {
            (g->key ? keys : values).push_back(g->column);
            if (g->table_key)
                table_keys.push_back(g->column);
        }
        switch (kind)
        {
        case QKind::Insert: return gen::insert_sql(ti.name, values);
        case QKind::Upsert:
            return qry_sqlite_is_android()
                       ? gen::upsert_sql_322(ti.name, values, conflict, table_keys, update_first)
                       : gen::upsert_sql(ti.name, values, conflict, table_keys);
        case QKind::Update: return gen::update_sql(ti.name, values, keys);
        case QKind::Delete: return gen::delete_sql(ti.name, keys);
        default:            return std::string();
        }
    }

    bool generate_columns(QryQuery& q, const TableInfo& ti, SchemaDb& s)
    {
        const QKind kind = (QKind)q.kind.v;
        const bool  inst = q.instance.set;
        const Loc   at   = q.kind.loc;
        const std::string what = std::string("a generated ") + qkind_name(kind);
        const size_t errors_before = d_.items().size();

        // How the map lines read: `map natural` (nothing at all means natural),
        // and the explicit ones.
        bool                      natural = q.maps.empty(), camel = false;
        std::vector<const QryMap*> explicit_maps;
        for (const QryMap& m : q.maps)
        {
            if (m.kind == QryMap::Natural)
                natural = true;
            else if (m.kind == QryMap::NaturalCamel)
                natural = camel = true;
            else
                explicit_maps.push_back(&m);
        }

        std::map<std::string, const QryMap*> explicit_of;   // upper column -> its line
        for (const QryMap* m : explicit_maps)
        {
            const GCol* c = find_col(ti, m->column);
            if (!c)
            {
                d_.error(m->loc, "`map " + m->column + " -> " + m->member + "`: table " + ti.name +
                                     " has no column called " + m->column +
                                     did_you_mean(m->column, col_names(ti)));
                continue;
            }
            if (c->readonly)
            {
                d_.error(m->loc, "`map " + m->column + " -> " + m->member + "`: " + c->name +
                                     " is a generated column, which is read and never written");
                continue;
            }
            if (!inst && !prop_of(q, m->member))
            {
                std::vector<std::string> names;
                for (const QryProp& p : q.props)
                    names.push_back(p.name);
                d_.error(m->loc, "`map " + m->column + " -> " + m->member + "`: " + q.name +
                                     " has no property called " + m->member + " to take the value from" +
                                     did_you_mean(m->member, names));
                continue;
            }
            enum_literal_ok(*m);
            auto it = explicit_of.find(upper_of(c->name));
            if (it != explicit_of.end() && it->second->member != m->member)
            {
                d_.error(m->loc, "the column " + c->name + " is mapped to " + it->second->member +
                                     " (line " + std::to_string(it->second->loc.line) + ") and to " +
                                     m->member + ": a column that is written takes its value from one");
                continue;
            }
            explicit_of[upper_of(c->name)] = m;
        }

        // Which columns say which row (an update or a delete).
        const bool by_key = kind == QKind::Update || kind == QKind::Delete;
        if (by_key && ti.pk.empty())
        {
            d_.error(at, what + " with no `where` finds its row by the table's key, and " + ti.name +
                             " has none (a `key` on a column, or a PRIMARY KEY); say `where` lines, or "
                             "`where all`");
            return false;
        }

        std::vector<GenCol> cols;
        for (const GCol& c : ti.cols)
        {
            if (c.readonly)
                continue;
            GenCol g;
            g.loc    = at;
            g.column = c.name;
            g.key       = by_key && c.key;
            g.table_key = c.key;
            if (kind == QKind::Delete && !g.key)
                continue;   // a delete writes nothing: only the key says which row
            auto ex  = explicit_of.find(upper_of(c.name));
            if (ex != explicit_of.end())
            {
                const QryMap& m = *ex->second;
                g.member       = m.member;
                g.loc          = m.loc;
                g.has_on_null  = m.has_on_null;
                g.on_null      = m.on_null;
                g.on_null_enum = m.on_null_enum;
                g.via          = m.via;
            }
            else if (natural)
            {
                g.member = camel ? qry_camel(c.name) : c.name;
                if (inst)
                    g.natural = true;
                else if (!prop_of(q, g.member))
                {
                    if (g.key)
                    {
                        d_.error(at, what + " finds its row by " + c.name + ", the table's key, and has "
                                         "no property called " + g.member + " for it (or a `map " +
                                         c.name + " -> ...` line)");
                        return false;
                    }
                    continue;   // no property for it: the database fills it
                }
            }
            else
            {
                if (g.key)
                {
                    d_.error(at, what + " finds its row by " + c.name + ", the table's key, and the "
                                     "`map` lines pair no property with it");
                    return false;
                }
                continue;
            }
            if (g.key && inst)
                g.natural = false;   // the row has to be found: the member must exist
            g.text_enum = c.aff == Aff::Text;
            if ((kind == QKind::Insert || kind == QKind::Upsert) && c.has_default)
            {
                g.omit      = true;
                g.writeback = c.key && ti.rowid_alias;
            }
            cols.push_back(std::move(g));
        }
        if (d_.items().size() != errors_before)
            return false;

        // The key columns of an update or delete that no member or property feeds.
        if (by_key)
        {
            bool any_key = false;
            for (const GenCol& g : cols)
                any_key = any_key || g.key;
            if (!any_key)
            {
                d_.error(at, what + " finds its row by the table's key (" + ti.pk[0] +
                                 (ti.pk.size() > 1 ? ", ..." : "") + "), and nothing pairs with it");
                return false;
            }
            for (const std::string& k : ti.pk)
            {
                bool have = false;
                for (const GenCol& g : cols)
                    have = have || (g.key && upper_of(g.column) == upper_of(k));
                if (!have)
                {
                    d_.error(at, what + " finds its row by the whole key of " + ti.name + ", and " + k +
                                     " has no " + (inst ? "member" : "property") + " to take it from");
                    return false;
                }
            }
        }

        // Nothing to write?
        size_t writes = 0;
        for (const GenCol& g : cols)
            if (!g.key)
                ++writes;
        if (!inst && kind == QKind::Update && writes == 0)
        {
            d_.error(at, "a generated update sets what its properties hold, and none of " + q.name +
                             "'s properties pairs with a column of " + ti.name + " that is not the key");
            return false;
        }
        if (!inst && kind != QKind::Delete && cols.empty())
        {
            d_.error(at, q.name + "'s properties pair with no column of " + ti.name +
                             " (a property is paired with the column of its name, or by a `map` line)");
            return false;
        }

        // An upsert's conflict target.
        std::vector<std::string> conflict;
        if (kind == QKind::Upsert)
        {
            if (q.conflict.set)
            {
                for (const std::string& n : q.conflict_cols)
                {
                    const GCol* c = find_col(ti, n);
                    if (!c)
                    {
                        d_.error(q.conflict.loc, "`conflict: \"" + q.conflict.v + "\"`: table " + ti.name +
                                                     " has no column called " + n +
                                                     did_you_mean(n, col_names(ti)));
                        return false;
                    }
                    conflict.push_back(c->name);
                }
            }
            else
                conflict = ti.pk;
            if (conflict.empty())
            {
                d_.error(at, "an upsert needs the columns a conflict is looked for on: `conflict: \"a, b\"`, "
                             "or a table with a key (" + ti.name + " has none)");
                return false;
            }
            // A target column with a database DEFAULT that a form may leave
            // out: the omitted column takes the DEFAULT, which can conflict,
            // and the 3.22 rewrite's UPDATE compares it with NULL -- a WHERE
            // that never matches, where real ON CONFLICT would have updated
            // the row (dilc review pass 2, 2026-10-18).
            if (qry_sqlite_is_android())
                for (const std::string& k : conflict)
                {
                    const GenCol* written = nullptr;
                    for (const GenCol& g : cols)
                        if (upper_of(g.column) == upper_of(k))
                            written = &g;
                    if (written && !written->omit)
                        continue;
                    bool defaulted = false;   // a DEFAULT, and not DEFAULT NULL
                    each_row(s.db, "PRAGMA table_info(" + quote_ident(ti.name) + ")",
                             [&](sqlite3_stmt* st) {
                                 if (upper_of(text_at(st, 1)) == upper_of(k) &&
                                     sqlite3_column_type(st, 4) != SQLITE_NULL &&
                                     upper_of(text_at(st, 4)) != "NULL")
                                     defaulted = true;
                             });
                    if (!defaulted)
                        continue;
                    d_.error(at, q.name + ": the conflict target " + ti.name + "." + k + " has a "
                                     "DEFAULT, and this upsert may leave the column out -- under "
                                     "SQLite 3.22 (Android 9's, for an app built `SQLITE system`) "
                                     "the rewrite cannot match a defaulted conflict target the "
                                     "statement does not write; write the column, or drop its "
                                     "DEFAULT");
                    return false;
                }
        }

        // A NOT NULL column with no default that nothing pairs with: the insert
        // can only fail. An instance's natural pairing is the
        // C++ compiler's to decide, so a column it might pair is not counted.
        if (kind == QKind::Insert || kind == QKind::Upsert)
            for (const GCol& c : ti.cols)
            {
                if (!c.notnull || c.has_default || c.readonly || (c.key && ti.rowid_alias))
                    continue;
                // A key nothing pairs with was refused above already: once is enough.
                if (c.key && d_.items().size() != errors_before)
                    continue;
                bool written = false;
                for (const GenCol& g : cols)
                    written = written || upper_of(g.column) == upper_of(c.name);
                if (!written)
                    d_.warn(at, q.name + ": " + ti.name + "." + c.name + " is NOT NULL with no default, and "
                                     "this " + qkind_name(kind) + " writes nothing into it, so it can only "
                                     "fail; give it a property or a `map` line");
            }

        q.plan.column_mode = true;
        q.plan.table       = ti.name;
        q.plan.cols        = cols;
        q.plan.conflict    = conflict;

        // ---- the forms the statement can come to, prepared -------------------
        // Which of the columns that may be left out are is decided by the values,
        // so there are two to the power of that many statements. What can go
        // wrong with one -- a column the table lacks, a conflict target that is
        // no key -- goes wrong with the fullest, and a form with columns left out
        // is a subset of it; so the checked ones are that, the barest, and each
        // column left out on its own.
        std::vector<size_t> omittable;
        for (size_t i = 0; i < cols.size(); ++i)
            if (cols[i].omit)
                omittable.push_back(i);
        if (q.unchecked)
            return true;

        std::vector<std::set<size_t>> forms;
        forms.push_back(std::set<size_t>());
        if (!omittable.empty())
        {
            forms.push_back(std::set<size_t>(omittable.begin(), omittable.end()));
            if (omittable.size() > 1)
                for (size_t i : omittable)
                    forms.push_back(std::set<size_t>{ i });
        }

        std::set<std::string> said;
        for (const std::set<size_t>& left_out : forms)
        {
            std::vector<const GenCol*> used;
            for (size_t i = 0; i < cols.size(); ++i)
                if (!left_out.count(i))
                    used.push_back(&cols[i]);
            std::string first;
            std::string sql = column_sql(kind, ti, used, conflict, first);
            if (!sql.empty())
                sql += returning_clause(q, ti);   // `returning`
            if (sql.empty())
            {
                if (said.insert("empty").second)
                    d_.error(at, what + " has nothing to set: every column it would write is the "
                                     "table's key or is left out");
                continue;
            }
            if (kind == QKind::Upsert && qry_sqlite_is_android() && !unique_target(s.db, ti, conflict) &&
                said.insert("target").second)
            {
                std::string names;
                for (const std::string& c : conflict)
                    names += (names.empty() ? "" : ", ") + c;
                d_.error(at, q.name + ": the conflict target (" + names + ") is not the "
                                 "table's PRIMARY KEY or a unique index of it\n    (an upsert's conflict "
                                 "target has to be one: say `conflict: \"...\"`)");
            }

            // A 3.22 upsert's UPDATE first, when it has one; then the statement.
            const std::string* const parts[] = { &first, &sql };
            for (const std::string* one : parts)
            {
                if (one->empty())
                    continue;
                q.checked.variants.push_back(*one);

                sqlite3_stmt* st   = nullptr;
                const int     rc   = sqlite3_prepare_v2(s.db, one->c_str(), -1, &st, nullptr);
                // What `returning` hands back, from the fullest form.
                if (rc == SQLITE_OK && st && q.returning.set && one == &sql && !q.checked.has_columns)
                {
                    q.checked.columns     = result_columns(q, s, st, false);
                    q.checked.has_columns = true;
                    // `returning "*"` reads by name, as the docs say a `*` does:
                    // the device's table may have more columns (dilc review
                    // 2026-10-19).
                    for (const std::string& c : q.returning_cols)
                        if (c == "*")
                            q.checked.has_star = true;
                }
                if (rc != SQLITE_OK)
                {
                    const std::string msg = sql_error(s.db);
                    if (said.insert(msg).second)
                        d_.error(at, q.name + ": SQLite says: " + msg + "\n    the statement: " + *one +
                                         (kind == QKind::Upsert && msg.find("ON CONFLICT") != std::string::npos
                                              ? "\n    (an upsert's conflict target has to be a PRIMARY KEY or a "
                                                "unique index of the table: say `conflict: \"...\"`)"
                                              : ""));
                }
                if (st)
                    sqlite3_finalize(st);

                // With a Baseline the statement runs on an
                // old file's schema too, and must not lean on a column order
                // the two schemas do not share -- the guard every hand-written
                // statement gets; `returning "*"` slipped past it here (dilc
                // review pass 2, 2026-10-18).
                if (s.chain)
                {
                    sqlite3_stmt* other = nullptr;
                    if (sqlite3_prepare_v2(s.chain->db, one->c_str(), -1, &other, nullptr) != SQLITE_OK)
                    {
                        const std::string msg = "on a file the migrations brought up from an older "
                                                "version, SQLite says: " + sql_error(s.chain->db);
                        if (said.insert(msg).second)
                            d_.error(at, q.name + ": " + msg + "\n    the statement: " + *one);
                    }
                    if (other)
                        sqlite3_finalize(other);
                    if (!s.order_differs.empty())
                    {
                        auto say = [&](const std::string& msg) {
                            if (said.insert(msg).second)
                                d_.error(at, q.name + ": " + msg + "\n    the statement: " + *one);
                        };
                        order_guard(sql_tokens(*one), s, say);
                    }
                }
            }
        }
        q.checked.ran = d_.items().size() == errors_before;
        return d_.items().size() == errors_before;
    }

    // Writes what a `kind:` comes to: a template (a fragment statement) or a plan
    // (a column statement). False after an error.
    bool generate(QryQuery& q, SchemaDb& s)
    {
        const std::string table = q.table.v;
        TableInfo         ti    = table_info(q, s, table);
        if (!ti.exists)
        {
            std::vector<std::string> names(s.migrated.begin(), s.migrated.end());
            for (const QryTable& t : q.db->tables)
                names.push_back(t.name);
            d_.error(q.table.set ? q.table.loc : q.kind.loc,
                     "the table " + table + " is neither created by a migration nor described in the "
                     "Database " + q.db->id + did_you_mean(table, names));
            return false;
        }
        const QKind kind = (QKind)q.kind.v;
        const bool  frag = kind == QKind::Select || !q.wheres.empty() || !q.sets.empty() || q.where_all ||
                          q.limit.set || q.order.set;
        if (frag)
            return generate_fragment(q, ti);
        return generate_columns(q, ti, s);
    }

    void check_query(QryQuery& q)
    {
        SchemaDb* s = schema_for(*q.db, /*report*/ false);
        if (!s)
        {
            // This file's own Databases said why when run() built them; one
            // another .qry declares (`--with`) said nothing here, and the query
            // went out unchecked with exit 0 (dilc review 2026-10-19).
            bool own = false;
            for (const QryDatabase& db : f_.databases)
                own = own || &db == q.db;
            if (!own && said_broken_.insert(q.db).second)
                d_.error(q.database.set ? q.database.loc : q.loc,
                         q.name + " runs against the Database " + q.db->id + " of " +
                             (q.db->file.empty() ? std::string("another .qry") : q.db->file) +
                             ", whose schema does not build (its own file says why), so it cannot be checked");
            return;
        }

        if (q.kind.set)
        {
            if (!generate(q, *s))
                return;
            if (q.plan.column_mode)
            {
                // No template: the plan is all there is -- and, with
                // `returning`, the rows it hands back.
                if (q.returning.set)
                    resolve_rows(q, *s);
                return;
            }
        }

        check_forms(q, *s);
        resolve_rows(q, *s);
    }

    //-- result columns and the mapping ---------------------------------------

    static bool suffix_type_of(const std::string& word, QColType& out)
    {
        if (word == "int")         out = QColType::Int;
        else if (word == "real")   out = QColType::Real;
        else if (word == "string") out = QColType::String;
        else if (word == "bool")   out = QColType::Bool;
        else if (word == "bytes")  out = QColType::Bytes;
        else return false;
        return true;
    }

    // The type of the column behind a result column, from what the schema says
    // about the table it came out of. False when there is none to be had (a
    // column with no declared type, or a NUMERIC one that is not a bool).
    bool origin_type(const QryQuery& q, SchemaDb& s, const std::string& table,
                     const std::string& column, QColType& type, bool& nullable)
    {
        for (const QryTable& t : q.db->tables)
            if (upper_of(t.name) == upper_of(table))
                for (const QryColumn& c : t.columns)
                    if (upper_of(c.name) == upper_of(column))
                    {
                        type     = c.type;
                        nullable = c.null;
                        // With a source, `null` is read from the real schema as
                        // the docs say -- it was never consulted, and a NULL
                        // read as 0 or "" (dilc review 2026-10-19).
                        auto src = source_cols_.find(&t);
                        if (src != source_cols_.end())
                            for (const ColInfo& sc : src->second.cols)
                                if (upper_of(sc.name) == upper_of(column))
                                {
                                    bool key_notnull = false;
                                    if (sc.pk)
                                    {
                                        if (!has_rowid(src->second.db, t.name))
                                            key_notnull = true;
                                        else
                                        {
                                            size_t keyed = 0;
                                            for (const ColInfo& k : src->second.cols)
                                                keyed += k.pk ? 1u : 0u;
                                            key_notnull = keyed == 1 && upper_of(sc.decl) == "INTEGER";
                                        }
                                    }
                                    nullable = nullable || (!sc.notnull && !key_notnull);
                                }
                        return true;
                    }
        for (const ColInfo& c : s.columns(table))
        {
            if (upper_of(c.name) != upper_of(column))
                continue;
            // In a rowid table a PRIMARY KEY that is not the INTEGER rowid
            // alias may hold NULL -- SQLite keeps the quirk for old files --
            // so the key alone does not make a column non-null; the alias, a
            // WITHOUT ROWID table and an explicit NOT NULL do (dilc review
            // pass 2, 2026-10-18).
            bool key_notnull = false;
            if (c.pk)
            {
                if (!has_rowid(s.db, table))
                    key_notnull = true;
                else
                {
                    size_t keyed = 0;
                    for (const ColInfo& k : s.columns(table))
                        keyed += k.pk ? 1u : 0u;
                    key_notnull = keyed == 1 && upper_of(c.decl) == "INTEGER";
                }
            }
            nullable = !c.notnull && !key_notnull;
            const bool boolish = upper_of(c.decl).find("BOOL") != std::string::npos;
            switch (c.aff)
            {
            case Aff::Integer: type = boolish ? QColType::Bool : QColType::Int; return true;
            case Aff::Real:    type = QColType::Real; return true;
            case Aff::Text:    type = QColType::String; return true;
            case Aff::Blob:    type = QColType::Bytes; return true;
            case Aff::Numeric:
                if (boolish)
                {
                    type = QColType::Bool;
                    return true;
                }
                return false;
            case Aff::None:    return false;
            }
        }
        return false;
    }

    // What a prepared statement returns, one entry a column.
    // Whether a view (by name) has an outer join in its own SQL, or in a view
    // it reads, so that a column SQLite reports through it from the base table
    // may be NULL there whatever the base column says.
    bool view_outer_join(SchemaDb& s, const std::string& name, int depth = 0)
    {
        if (depth > 8)
            return false;
        std::string sql;
        std::string esc = name;
        for (size_t qp = 0; (qp = esc.find('\'', qp)) != std::string::npos; qp += 2)
            esc.insert(qp, 1, '\'');
        sqlite3_stmt* st = nullptr;
        const std::string ask = "SELECT sql FROM sqlite_master WHERE type = 'view' AND name = '" + esc +
                                "' COLLATE NOCASE";
        if (sqlite3_prepare_v2(s.db, ask.c_str(), -1, &st, nullptr) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW)
        {
            const unsigned char* t = sqlite3_column_text(st, 0);
            sql = t ? (const char*)t : "";
        }
        if (st)
            sqlite3_finalize(st);
        if (sql.empty())
            return false;
        const std::vector<STok> toks = sql_tokens(sql);
        if (has_outer_join(toks))
            return true;
        for (const TableRef& r : tables_of(toks))
            if (upper_of(r.name) != upper_of(name) && view_outer_join(s, r.name, depth + 1))
                return true;
        return false;
    }

    // UNION, EXCEPT or INTERSECT outside any parentheses: a compound SELECT,
    // whose columns SQLite reports from its first SELECT only.
    static bool is_compound(const std::vector<STok>& t)
    {
        int depth = 0;
        for (const STok& x : t)
        {
            if (is_p(x, "("))
                ++depth;
            else if (is_p(x, ")"))
                --depth;
            else if (depth == 0 && (is_kw(x, "UNION") || is_kw(x, "EXCEPT") || is_kw(x, "INTERSECT")))
                return true;
        }
        return false;
    }

    std::vector<QryQuery::ResultCol> result_columns(const QryQuery& q, SchemaDb& s, sqlite3_stmt* st,
                                                    bool outer_join)
    {
        std::vector<QryQuery::ResultCol> cols;
        const int                        n = sqlite3_column_count(st);
        // The tables the statement names itself, and whether one of them is a
        // view with an outer join in it: a column SQLite traces through such a
        // view to a NOT NULL base column can still be NULL (dilc review
        // 2026-10-19).
        std::set<std::string> named;
        bool                  view_join = false;
        {
            const char* text = sqlite3_sql(st);
            for (const TableRef& r : tables_of(sql_tokens(text ? text : "")))
            {
                named.insert(upper_of(r.name));
                view_join = view_join || view_outer_join(s, r.name);
            }
        }
        for (int i = 0; i < n; ++i)
        {
            QryQuery::ResultCol c;
            const char*         nm = sqlite3_column_name(st, i);
            c.raw                  = nm ? nm : "";
            c.name                 = c.raw;

            // `n:int`, `flag:bool?`: the query says the type.
            const size_t colon = c.raw.rfind(':');
            if (colon != std::string::npos && colon > 0)
            {
                std::string tail = c.raw.substr(colon + 1);
                bool        opt  = false;
                if (!tail.empty() && tail.back() == '?')
                {
                    opt = true;
                    tail.pop_back();
                }
                QColType t;
                if (suffix_type_of(tail, t))
                {
                    c.name            = c.raw.substr(0, colon);
                    c.has_suffix      = true;
                    c.suffix_type     = t;
                    c.suffix_optional = opt;
                    c.type            = t;
                    c.type_known      = true;
                    c.nullable        = opt;
                }
            }
            if (!c.has_suffix)
            {
                const char* tb = sqlite3_column_table_name(st, i);
                const char* og = sqlite3_column_origin_name(st, i);
                if (tb && og)
                {
                    QColType t;
                    bool     nullable = false;
                    if (origin_type(q, s, tb, og, t, nullable))
                    {
                        c.type       = t;
                        c.type_known = true;
                        c.nullable   = nullable || outer_join || (view_join && !named.count(upper_of(tb)));
                    }
                }
            }
            cols.push_back(std::move(c));
        }
        return cols;
    }

    // Whether a rendered statement has a `*` where a column list goes.
    static bool has_star_item(const std::vector<STok>& t)
    {
        for (size_t i = 1; i < t.size(); ++i)
        {
            if (!is_p(t[i], "*"))
                continue;
            const STok& p = t[i - 1];
            if (is_kw(p, "SELECT") || is_kw(p, "DISTINCT") || is_kw(p, "ALL") ||
                is_kw(p, "RETURNING") || is_p(p, ",") || is_p(p, "."))
                return true;
        }
        return false;
    }

    static bool has_outer_join(const std::vector<STok>& t)
    {
        for (const STok& x : t)
            if (is_kw(x, "LEFT") || is_kw(x, "RIGHT") || is_kw(x, "FULL"))
                return true;
        return false;
    }

    // Every column the schema knows of the tables this query reads: what a
    // `map natural` line has a name for. A query that was not prepared has no
    // tables to read off, so it gets the whole Database's.
    void resolve_rows(QryQuery& q, SchemaDb& s)
    {
        if (q.checked.prepare_failed)
            return;
        QryMapContext ctx;
        ctx.enums = &f_.enums;
        std::set<std::string> tables;
        if (q.checked.ran)
        {
            for (const std::string& sql : q.checked.variants)
                for (const TableRef& t : tables_of(sql_tokens(sql)))
                    tables.insert(t.name);
        }
        else
        {
            for (const std::string& t : s.migrated)
                tables.insert(t);
            for (const QryTable& t : q.db->tables)
                tables.insert(t.name);
        }
        std::set<std::string> seen;
        for (const std::string& t : tables)
            for (const ColInfo& c : s.columns(t))
                if (seen.insert(upper_of(c.name)).second)
                    ctx.known.push_back(c.name);
        qry_resolve_mapping(q, ctx, d_);
    }

    //-- a hand-written upsert, for SQLite 3.22 -----------------
    //
    // `INSERT INTO t (a, b) VALUES (x, y) ON CONFLICT (a) DO UPDATE SET b = excluded.b`
    // needs 3.24. Under --sqlite android it becomes what gen::upsert_sql_322 makes
    // of a generated one: the UPDATE `UPDATE t SET b = (y) WHERE a = (x)` run
    // first and the plain INSERT after it when that changed no row (the runtime's
    // pair, Assembly::update_first); or, for DO NOTHING, one
    // `INSERT INTO t (a, b) SELECT x, y WHERE NOT EXISTS (SELECT 1 FROM t WHERE a = (x))`.
    // excluded.c is the value the INSERT gives c. What has no faithful rewrite is
    // refused, with why.

    struct RTok
    {
        enum K { Word, Name, Str, Param, Punct } k = Punct;
        size_t      at = 0, len = 0;
        std::string up;     // a word, upper-cased
        std::string name;   // a word or a quoted name, as SQLite reads it
    };

    static std::vector<RTok> rtokens(const std::string& s, size_t from, size_t to)
    {
        std::vector<RTok> out;
        size_t            i = from;
        while (i < to)
        {
            const char c = s[i];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f')
            {
                ++i;
                continue;
            }
            if (c == '-' && i + 1 < to && s[i + 1] == '-')
            {
                while (i < to && s[i] != '\n')
                    ++i;
                continue;
            }
            if (c == '/' && i + 1 < to && s[i + 1] == '*')
            {
                i += 2;
                while (i + 1 < to && !(s[i] == '*' && s[i + 1] == '/'))
                    ++i;
                i = i + 1 < to ? i + 2 : to;
                continue;
            }
            RTok t;
            t.at = i;
            auto quoted = [&](char close) {
                ++i;
                while (i < to)
                {
                    if (s[i] == close)
                    {
                        if (close != ']' && i + 1 < to && s[i + 1] == close)
                        {
                            t.name += close;
                            i += 2;
                            continue;
                        }
                        ++i;
                        return;
                    }
                    t.name += s[i++];
                }
            };
            if (c == '\'' || ((c == 'x' || c == 'X') && i + 1 < to && s[i + 1] == '\''))
            {
                if (c != '\'')
                    ++i;
                quoted('\'');
                t.k = RTok::Str;
            }
            else if (c == '"' || c == '`')
            {
                quoted(c);
                t.k = RTok::Name;
            }
            else if (c == '[')
            {
                quoted(']');
                t.k = RTok::Name;
            }
            else if (c == '?' || c == ':' || c == '@' || c == '$')
            {
                ++i;
                while (i < to && (isalnum((unsigned char)s[i]) || s[i] == '_'))
                    ++i;
                t.k = RTok::Param;
            }
            else if (isalnum((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80)
            {
                while (i < to && (isalnum((unsigned char)s[i]) || s[i] == '_' || s[i] == '$' ||
                                  (unsigned char)s[i] >= 0x80 || (isdigit((unsigned char)c) && s[i] == '.')))
                    ++i;
                t.k    = RTok::Word;
                t.name = s.substr(t.at, i - t.at);
                t.up   = upper_of(t.name);
            }
            else
            {
                ++i;
                t.k = RTok::Punct;
            }
            t.len = i - t.at;
            out.push_back(std::move(t));
        }
        return out;
    }

    struct UpsertRewrite
    {
        bool                     upsert = false;  // the statement has an ON CONFLICT clause
        std::string              error;           // why it has no faithful rewrite
        std::string              insert;          // the statement the template becomes
        std::string              update_first;    // the UPDATE run first (DO UPDATE)
        std::string              table;           // as written
        std::vector<std::string> target;          // the conflict target, as SQLite reads it
    };

    static UpsertRewrite rewrite_upsert(const std::string& sql)
    {
        UpsertRewrite           out;
        const std::vector<RTok> t = rtokens(sql, 0, sql.size());
        auto is_w = [&](size_t i, const char* w) { return i < t.size() && t[i].k == RTok::Word && t[i].up == w; };
        auto is_p = [&](size_t i, char p) {
            return i < t.size() && t[i].k == RTok::Punct && sql[t[i].at] == p;
        };
        auto text = [&](size_t a, size_t b) {   // tokens [a, b) as written
            return a < b ? sql.substr(t[a].at, t[b - 1].at + t[b - 1].len - t[a].at) : std::string();
        };
        auto close_of = [&](size_t open) {      // the `)` matching t[open]
            int d = 0;
            for (size_t i = open; i < t.size(); ++i)
            {
                if (is_p(i, '('))
                    ++d;
                else if (is_p(i, ')') && --d == 0)
                    return i;
            }
            return t.size();
        };
        // Items of a list between t[a] and t[b] at depth 0: [first, past) pairs.
        auto split = [&](size_t a, size_t b) {
            std::vector<std::pair<size_t, size_t>> items;
            int    d = 0;
            size_t start = a;
            for (size_t i = a; i < b; ++i)
            {
                if (is_p(i, '('))
                    ++d;
                else if (is_p(i, ')'))
                    --d;
                else if (d == 0 && is_p(i, ','))
                {
                    items.emplace_back(start, i);
                    start = i + 1;
                }
            }
            items.emplace_back(start, b);
            return items;
        };

        // ON CONFLICT, at depth 0.
        size_t on = t.size();
        {
            int d = 0;
            for (size_t i = 0; i + 1 < t.size(); ++i)
            {
                if (is_p(i, '('))
                    ++d;
                else if (is_p(i, ')'))
                    --d;
                else if (d == 0 && is_w(i, "ON") && is_w(i + 1, "CONFLICT"))
                {
                    on = i;
                    break;
                }
            }
        }
        if (on == t.size() || !(is_w(0, "INSERT") || is_w(0, "WITH")))
            return out;
        out.upsert = true;
        auto fail = [&](const std::string& why) {
            out.error = why;
            return out;
        };
        if (is_w(0, "WITH"))
            return fail("a WITH clause before it");
        size_t i = 1;
        if (is_w(i, "OR"))
            return fail("INSERT OR ... together with ON CONFLICT");
        if (!is_w(i, "INTO"))
            return fail("not INSERT INTO");
        const size_t tab = ++i;
        while (i < t.size() && !is_p(i, '(') && !is_w(i, "VALUES") && !is_w(i, "SELECT") && !is_w(i, "DEFAULT") &&
               !is_w(i, "AS"))
            ++i;
        if (is_w(i, "AS"))
            return fail("an alias on the table");
        out.table = text(tab, i);
        if (out.table.empty() || !is_p(i, '('))
            return fail("no column list (INSERT INTO t (a, b) VALUES (...) is what has a rewrite)");
        const size_t cols_open = i, cols_close = close_of(i);
        std::vector<std::string> cols;
        for (const auto& c : split(cols_open + 1, cols_close))
        {
            if (c.second != c.first + 1 || (t[c.first].k != RTok::Word && t[c.first].k != RTok::Name))
                return fail("a column list that is not plain names");
            cols.push_back(t[c.first].name);
        }
        i = cols_close + 1;
        if (!is_w(i, "VALUES"))
            return fail("INSERT ... SELECT or DEFAULT VALUES (only one VALUES row has a rewrite)");
        if (!is_p(++i, '('))
            return fail("VALUES without a row");
        const size_t vals_close = close_of(i);
        std::vector<std::string> vals;
        for (const auto& v : split(i + 1, vals_close))
            vals.push_back(text(v.first, v.second));
        if (vals.size() != cols.size())
            return fail("VALUES that do not match the column list");
        if (vals_close + 1 != on)
            return fail("more than one VALUES row");

        auto col_index = [&](const std::string& name) {
            for (size_t k = 0; k < cols.size(); ++k)
                if (upper_of(cols[k]) == upper_of(name))
                    return (int)k;
            return -1;
        };
        // A span with every excluded.c written as (c's value).
        std::string bad;
        auto excluded = [&](size_t a, size_t b) {
            std::string o;
            size_t      pos = a < b ? t[a].at : 0;
            for (size_t k = a; k < b; ++k)
            {
                if (is_w(k, "EXCLUDED") && is_p(k + 1, '.') && k + 2 < b &&
                    (t[k + 2].k == RTok::Word || t[k + 2].k == RTok::Name))
                {
                    const int ci = col_index(t[k + 2].name);
                    if (ci < 0)
                        bad = "excluded." + t[k + 2].name + ", a column the INSERT does not write";
                    o += sql.substr(pos, t[k].at - pos);
                    o += "(" + (ci >= 0 ? vals[(size_t)ci] : std::string("NULL")) + ")";
                    pos = t[k + 2].at + t[k + 2].len;
                    k += 2;
                }
            }
            if (a < b)
                o += sql.substr(pos, t[b - 1].at + t[b - 1].len - pos);
            return o;
        };

        i = on + 2;
        if (!is_p(i, '('))
            return fail("ON CONFLICT with no target (name the unique columns: ON CONFLICT (a, b))");
        const size_t tgt_close = close_of(i);
        std::string  where_target;
        for (const auto& c : split(i + 1, tgt_close))
        {
            if (c.second != c.first + 1 || (t[c.first].k != RTok::Word && t[c.first].k != RTok::Name))
                return fail("a conflict target that is not plain column names");
            const std::string& name = t[c.first].name;
            const int          ci = col_index(name);
            if (ci < 0)
                return fail("the conflict target's " + name + " is not a column the INSERT writes");
            out.target.push_back(name);
            if (!where_target.empty())
                where_target += " AND ";
            where_target += text(c.first, c.second) + " = (" + vals[(size_t)ci] + ")";
        }
        i = tgt_close + 1;
        if (is_w(i, "WHERE"))
            return fail("a conflict target with WHERE (a partial index)");
        if (!is_w(i, "DO"))
            return fail("no DO after the conflict target");
        ++i;
        size_t end = t.size();
        while (end > 0 && is_p(end - 1, ';'))
            --end;
        for (size_t k = i; k < end; ++k)
            if (is_w(k, "RETURNING"))
                return fail("RETURNING, which SQLite 3.22 does not have either");

        const std::string all_cols = text(cols_open + 1, cols_close);
        if (is_w(i, "NOTHING") && i + 1 == end)
        {
            std::string sel;
            for (size_t k = 0; k < vals.size(); ++k)
                sel += (k ? ", " : "") + vals[k];
            out.insert = "INSERT INTO " + out.table + " (" + all_cols + ") SELECT " + sel +
                         " WHERE NOT EXISTS (SELECT 1 FROM " + out.table + " WHERE " + where_target + ")";
            return out;
        }
        if (!is_w(i, "UPDATE") || !is_w(i + 1, "SET"))
            return fail("neither DO NOTHING nor DO UPDATE SET");
        i += 2;
        size_t set_end = i;
        {
            int d = 0;
            while (set_end < end && !(d == 0 && is_w(set_end, "WHERE")))
            {
                if (is_p(set_end, '('))
                    ++d;
                else if (is_p(set_end, ')'))
                    --d;
                ++set_end;
            }
        }
        if (set_end < end)
            return fail("DO UPDATE ... WHERE (the row it leaves alone would be inserted instead)");
        std::string sets;
        for (const auto& a : split(i, set_end))
        {
            if (a.second < a.first + 3 || !is_p(a.first + 1, '=') ||
                (t[a.first].k != RTok::Word && t[a.first].k != RTok::Name))
                return fail("a SET item that is not `column = value`");
            sets += (sets.empty() ? "" : ", ") + text(a.first, a.first + 1) + " = " +
                    excluded(a.first + 2, a.second);
        }
        if (!bad.empty())
            return fail(bad);
        out.insert       = sql.substr(0, t[on].at);
        while (!out.insert.empty() && isspace((unsigned char)out.insert.back()))
            out.insert.pop_back();
        out.update_first = "UPDATE " + out.table + " SET " + sets + " WHERE " + where_target;
        return out;
    }

    // The template of `sql`, which uses the template's own binds as ?1..?n: the
    // first ?k is bind piece k again, a later ?k stays text. False when the
    // marks are not 1..n in first-use order.
    static bool retemplate(QryQuery& q, const std::string& sql)
    {
        std::vector<QPiece> binds;
        for (const QPiece& p : q.tmpl)
            if (p.kind == QPiece::Bind)
                binds.push_back(p);
        QTemplate out;
        size_t    next = 1, pos = 0;
        auto      add_text = [&](const std::string& s) {
            if (s.empty())
                return;
            if (!out.empty() && out.back().kind == QPiece::Text)
                out.back().text += s;
            else
            {
                QPiece p;
                p.kind = QPiece::Text;
                p.text = s;
                p.loc  = q.tmpl.empty() ? q.loc : q.tmpl.front().loc;
                out.push_back(std::move(p));
            }
        };
        for (const RTok& tk : rtokens(sql, 0, sql.size()))
        {
            if (tk.k != RTok::Param || sql[tk.at] != '?')
                continue;
            const size_t n = (size_t)atoi(sql.c_str() + tk.at + 1);
            add_text(sql.substr(pos, tk.at - pos));
            pos = tk.at + tk.len;
            if (n == next && n <= binds.size())
            {
                out.push_back(binds[n - 1]);
                ++next;
            }
            else if (n >= 1 && n < next)
                add_text(sql.substr(tk.at, tk.len));
            else
                return false;
        }
        add_text(sql.substr(pos));
        if (next != binds.size() + 1)
            return false;
        q.tmpl = std::move(out);
        return true;
    }

    // The rewrite, for a query whose text is an upsert: true when check_forms()
    // goes on (with the template rewritten, or nothing to do), false when it
    // was refused.
    bool rewrite_upsert_322(QryQuery& q, SchemaDb& s)
    {
        // A hole with one text known now -- `{{table}}`, the shape every app's
        // upserts have (an app, another app, a third app) -- is written in before
        // anything else looks: it is fixed text (dilc review 2026-10-19). A
        // statement that turns out not to be an upsert keeps its template.
        const QTemplate as_written = q.tmpl;
        {
            QScope sc;
            sc.props     = &q.props;
            sc.enums     = &f_.enums;
            sc.has_table = q.table.set;
            sc.table     = q.table.v;
            QTemplate flat;
            bool      all_fixed = true;
            for (const QPiece& p : q.tmpl)
            {
                if (p.kind != QPiece::Hole || !p.expr)
                {
                    flat.push_back(p);
                    continue;
                }
                std::vector<QAlt> alts;
                std::string       why;
                if (qry_hole_alts(*p.expr, sc, alts, why) && alts.size() == 1)
                    for (const QPiece& x : alts[0].pieces)
                        flat.push_back(x);
                else
                {
                    all_fixed = false;
                    flat.push_back(p);
                }
            }
            if (all_fixed)
                q.tmpl = std::move(flat);
        }
        bool holes = false;
        for (const QPiece& p : q.tmpl)
            holes = holes || p.kind == QPiece::Hole;
        Rendered r;
        for (const QPiece& p : q.tmpl)
            if (p.kind != QPiece::Hole)
                render_piece(p, r);
            else
                r.sql += " ";
        const UpsertRewrite u = rewrite_upsert(r.sql);
        // ON CONFLICT written inside a hole is an upsert too: looked for as the
        // two keywords in the text each alternative of the hole can write. The
        // pieces of one alternative are joined first ("... ON " + "CONFLICT
        // ..." splits the pair across two string fragments), so the token
        // streams are built per alternative: a `? :` is two, a `+` concatenates
        // them, and anything whose text nobody knows breaks the adjacency
        // around it. A substring match over the whole expression refused any
        // query whose hole merely mentioned a property named like it,
        // showConflicts say (dilc review 2026-10-18); fragment-by-fragment
        // scanning missed the split pair (dilc review pass 2, 2026-10-18).
        bool in_hole = false;
        using TokStreams = std::vector<std::vector<std::string>>;
        std::function<TokStreams(const QExpr&)> streams_of = [&](const QExpr& x) -> TokStreams {
            if (x.kind == QExprKind::Str)
            {
                std::vector<std::string> one;
                for (const RTok& ft : rtokens(x.text, 0, x.text.size()))
                    one.push_back(ft.k == RTok::Word ? ft.up : std::string());
                return { std::move(one) };
            }
            if (x.kind == QExprKind::Ternary)
            {
                TokStreams yes = x.b2 ? streams_of(*x.b2) : TokStreams{ {} };
                TokStreams no  = x.c ? streams_of(*x.c) : TokStreams{ {} };
                for (auto& v : no)
                    yes.push_back(std::move(v));
                if (yes.size() > kMaxVariants)
                    yes.resize(kMaxVariants);
                return yes;
            }
            if (x.kind == QExprKind::Binary && x.text == "+")
            {
                const TokStreams l = x.a ? streams_of(*x.a) : TokStreams{ {} };
                const TokStreams r2 = x.b2 ? streams_of(*x.b2) : TokStreams{ {} };
                TokStreams out2;
                for (const auto& a : l)
                    for (const auto& b : r2)
                    {
                        if (out2.size() >= kMaxVariants)
                            return out2;
                        std::vector<std::string> j = a;
                        j.insert(j.end(), b.begin(), b.end());
                        out2.push_back(std::move(j));
                    }
                return out2;
            }
            // A property's value, say: unknown text, standing between the
            // fragments -- it breaks the adjacency of the words around it.
            return { { std::string() } };
        };
        for (const QPiece& p : q.tmpl)
        {
            if (p.kind != QPiece::Hole || !p.expr)
                continue;
            for (const std::vector<std::string>& alt : streams_of(*p.expr))
                for (size_t k = 1; k < alt.size(); ++k)
                    if (alt[k] == "CONFLICT" && alt[k - 1] == "ON")
                        in_hole = true;
        }
        if (!u.upsert && !in_hole)
        {
            q.tmpl = as_written;
            return true;
        }
        const Loc at = q.sql_text.set ? q.sql_text.loc : q.loc;
        const char* const why_322 = " -- SQLite 3.22 (Android 9's, for an app built `SQLITE system`) has no "
                                    "ON CONFLICT, and dilc rewrites an upsert into what it does have only when ";
        if (holes)
        {
            d_.error(at, q.name + ": an upsert with a {{ }} hole that can write more than one text (or text "
                                  "not known at build time)" + why_322 +
                             "every {{ }} has one fixed text, as `{{table}}` does");
            return false;
        }
        // The binds after ON CONFLICT would be lost to the INSERT that is kept.
        {
            bool past_on = false;
            const std::vector<RTok> toks = rtokens(r.sql, 0, r.sql.size());
            for (size_t k = 0; k < toks.size(); ++k)
            {
                if (toks[k].k == RTok::Word && toks[k].up == "CONFLICT" && k > 0 && toks[k - 1].up == "ON")
                    past_on = true;
                else if (past_on && toks[k].k == RTok::Param)
                {
                    d_.error(at, q.name + ": an upsert with a {bind} after ON CONFLICT" + why_322 +
                                     "every value is in VALUES (use excluded.column)");
                    return false;
                }
            }
        }
        if (!u.error.empty())
        {
            d_.error(at, q.name + ": this upsert has " + u.error + why_322 +
                             "it is INSERT INTO t (columns) VALUES (one row) ON CONFLICT (target) "
                             "DO NOTHING or DO UPDATE SET column = value, ...");
            return false;
        }
        // The target has to be what ON CONFLICT would have taken.
        {
            TableInfo ti;
            ti.name = u.table;
            // A schema qualifier (`main.t`) is not part of the name the schema
            // answers for: with it, columns() came back empty and a valid
            // upsert was refused as "not the PRIMARY KEY" (dilc review
            // 2026-10-18). A QUOTED name keeps any dot it holds.
            if (!ti.name.empty() &&
                !(ti.name.front() == '"' || ti.name.front() == '`' || ti.name.front() == '['))
            {
                const size_t qual = ti.name.rfind('.');
                if (qual != std::string::npos)
                    ti.name = ti.name.substr(qual + 1);
            }
            if (!ti.name.empty() && (ti.name.front() == '"' || ti.name.front() == '`' || ti.name.front() == '['))
                ti.name = ti.name.substr(1, ti.name.size() - 2);
            for (const ColInfo& c : s.columns(ti.name))
                if (c.pk)
                    ti.pk.push_back(c.name);
            std::string why;
            if (!unique_target(s.db, ti, u.target, &why))
            {
                d_.error(at, q.name + ": " +
                                 (why.empty() ? "the conflict target is not the table's PRIMARY KEY or a "
                                                "unique index of it (an upsert's conflict target has to "
                                                "be one)"
                                              : why));
                return false;
            }
        }
        // Enum binds are typed by the columns they are written to, which the
        // rewritten text may no longer show: typed here, on the text as written.
        {
            std::set<int> done, reported;
            type_binds(q, s, r, done, reported);
        }
        if (!retemplate(q, u.insert))
        {
            d_.error(at, q.name + ": dilc could not rewrite this upsert for SQLite 3.22 (its binds)");
            return false;
        }
        q.update_first = u.update_first;
        // How many binds the UPDATE takes: the highest ?N in it, counted here
        // where the text is known, not on the device.
        q.update_first_binds = 0;
        for (const RTok& tk : rtokens(q.update_first, 0, q.update_first.size()))
            if (tk.k == RTok::Param && q.update_first[tk.at] == '?')
                q.update_first_binds = std::max(q.update_first_binds, atoi(q.update_first.c_str() + tk.at + 1));
        if (!q.update_first.empty())
        {
            q.checked.variants.push_back(q.update_first);
            sqlite3_stmt* st = nullptr;
            if (sqlite3_prepare_v2(s.db, q.update_first.c_str(), -1, &st, nullptr) != SQLITE_OK)
                d_.error(at, q.name + ": the UPDATE this upsert is rewritten into for SQLite 3.22 does not "
                                      "prepare: " + sql_error(s.db) + "\n    the statement: " + q.update_first);
            if (st)
                sqlite3_finalize(st);
        }
        return true;
    }

    void check_forms(QryQuery& q, SchemaDb& sdb)
    {
        SchemaDb* s = &sdb;

        if (qry_sqlite_is_android() && !q.unchecked && !rewrite_upsert_322(q, sdb))
        {
            q.checked.prepare_failed = true;
            return;
        }

        QScope sc;
        sc.props     = &q.props;
        sc.enums     = &f_.enums;
        sc.has_table = q.table.set;
        sc.table     = q.table.v;

        // Which holes can be listed.
        struct HoleInfo
        {
            const QPiece*     piece = nullptr;
            std::vector<QAlt> alts;
            bool              known = false;
        };
        std::vector<HoleInfo> holes;
        bool                  all_known = true;
        for (const QPiece& p : q.tmpl)
        {
            if (p.kind != QPiece::Hole)
                continue;
            HoleInfo h;
            h.piece = &p;
            std::string why;
            h.known = qry_hole_alts(*p.expr, sc, h.alts, why);
            all_known = all_known && h.known;
            holes.push_back(std::move(h));
        }

        std::set<int> reported;
        std::set<int> done;
        std::set<int> list_said;   // list binds already refused, by piece id

        // ---- the combinations --------------------------------------------
        if (!q.unchecked && all_known)
        {
            size_t total = 1;
            for (const HoleInfo& h : holes)
                total = std::min<size_t>(total * std::max<size_t>(h.alts.size(), 1), 1u << 20);
            if (total > kMaxVariants)
                return;   // sema said so

            std::vector<size_t> pick(holes.size(), 0);
            std::set<std::string> errors;
            for (size_t v = 0; v < total; ++v)
            {
                Rendered r;
                size_t   hi = 0;
                for (const QPiece& p : q.tmpl)
                {
                    if (p.kind == QPiece::Hole)
                    {
                        render_pieces(holes[hi].alts[pick[hi]].pieces, r);
                        ++hi;
                    }
                    else
                        render_piece(p, r);
                }
                q.checked.variants.push_back(r.sql);
                prepare_variant(q, *s, r, errors, /*first*/ v == 0);
                type_binds(q, *s, r, done, reported);
                check_list_binds(q, r, list_said);

                // next combination
                for (size_t k = holes.size(); k-- > 0;)
                {
                    if (++pick[k] < holes[k].alts.size())
                        break;
                    pick[k] = 0;
                }
            }
            q.checked.ran = true;
            return;
        }

        // ---- not prepared: type what can be typed -------------------------
        // The text with the first thing every listable hole can write, and the
        // free holes left out.
        Rendered r;
        for (const QPiece& p : q.tmpl)
        {
            if (p.kind == QPiece::Hole)
            {
                for (const HoleInfo& h : holes)
                    if (h.piece == &p && h.known && !h.alts.empty())
                        render_pieces(h.alts[0].pieces, r);
            }
            else
                render_piece(p, r);
        }
        type_binds(q, *s, r, done, reported);

        // Anything else that needs a column and was not reached is asked for.
        std::vector<const QPiece*> wanted;
        for (const QPiece& p : q.tmpl)
        {
            if (p.kind == QPiece::Bind && needs_column(q, p))
                wanted.push_back(&p);
            else if (p.kind == QPiece::Hole)
                collect_enum_binds(q, *p.expr, wanted);
        }
        for (const QPiece* p : wanted)
            if (!done.count(p->id) && reported.insert(p->id).second)
                d_.error(p->loc, "{" + p->text + "} is an enum, and this query is not checked, so "
                                 "its column is not known: say {" + p->text + ":int} or {" +
                                 p->text + ":text}");
    }

    // Where in the .qry the text SQLite's message names is: `near "X"`, or the
    // name after the last ": " (no such column: X). The query's own line when it
    // cannot be found -- the whole statement used to be reported at `query:`.
    static Loc sql_error_loc(const Rendered& r, const std::string& msg, Loc fallback)
    {
        std::string word;
        const size_t near = msg.find("near \"");
        if (near != std::string::npos)
        {
            const size_t end = msg.find('"', near + 6);
            if (end != std::string::npos)
                word = msg.substr(near + 6, end - near - 6);
        }
        else
        {
            const size_t colon = msg.rfind(": ");
            if (colon != std::string::npos)
                word = msg.substr(colon + 2);
        }
        if (word.empty())
            return fallback;
        // The word on its own, not inside a longer name.
        size_t at = std::string::npos;
        for (size_t from = 0; (from = r.sql.find(word, from)) != std::string::npos; ++from)
        {
            const bool alnum_before = from > 0 && (isalnum((unsigned char)r.sql[from - 1]) || r.sql[from - 1] == '_');
            const size_t after = from + word.size();
            const bool alnum_after = after < r.sql.size() && (isalnum((unsigned char)r.sql[after]) || r.sql[after] == '_');
            if (!((isalnum((unsigned char)word[0]) && alnum_before) ||
                  (isalnum((unsigned char)word.back()) && alnum_after)))
            {
                at = from;
                break;
            }
        }
        if (at == std::string::npos)
            return fallback;
        for (size_t i = r.texts.size(); i-- > 0;)
        {
            const size_t   start = r.texts[i].first;
            const QPiece*  p     = r.texts[i].second;
            if (start > at || at >= start + p->text.size())
                continue;
            if (p->loc.line <= 0)
                return fallback;
            Loc l = p->loc;
            for (size_t k = start; k < at; ++k)
            {
                if (r.sql[k] == '\n')
                {
                    ++l.line;
                    l.col = 1;
                }
                else
                    ++l.col;
            }
            return l;
        }
        return fallback;
    }

    void prepare_variant(QryQuery& q, SchemaDb& s, const Rendered& r, std::set<std::string>& errors,
                         bool first)
    {
        Loc where = q.sql_text.set ? q.sql_text.loc : q.loc;
        auto say = [&](const std::string& msg) {
            q.checked.prepare_failed = true;
            if (!errors.insert(msg).second)
                return;
            std::string shown = r.sql;
            // The statement, on one line and not too long to read.
            for (char& c : shown)
                if (c == '\n' || c == '\r' || c == '\t')
                    c = ' ';
            std::string squeezed;
            for (char c : shown)
                if (!(c == ' ' && !squeezed.empty() && squeezed.back() == ' '))
                    squeezed += c;
            if (squeezed.size() > 240)
                squeezed = squeezed.substr(0, 237) + "...";
            d_.error(where, q.name + ": " + msg + (q.checked.hole_count > 0
                                                       ? "\n    in the form: " + squeezed
                                                       : "\n    the statement: " + squeezed));
            where = q.sql_text.set ? q.sql_text.loc : q.loc;
        };

        sqlite3_stmt* st   = nullptr;
        const char*   tail = nullptr;
        const int     rc   = sqlite3_prepare_v2(s.db, r.sql.c_str(), -1, &st, &tail);
        if (rc != SQLITE_OK)
        {
            const char* raw = sqlite3_errmsg(s.db);
            where           = sql_error_loc(r, raw ? raw : "", where);
            say(std::string("SQLite says: ") + sql_error(s.db));
            return;
        }
        if (!st)
        {
            say("the query is empty (nothing but comments or white space)");
            return;
        }

        // One statement: what is left is white space, comments, or `;`.
        if (tail)
        {
            const std::vector<STok> rest = sql_tokens(tail);
            bool more = false;
            for (const STok& t : rest)
                more = more || !is_p(t, ";");
            if (more)
                say("a query is one statement, and this has more after the first `;`");
        }

        // What it returns, and whether every form of the query returns the same.
        const std::vector<STok> toks = sql_tokens(r.sql);

        const int have = sqlite3_bind_parameter_count(st);
        if (have < (int)r.binds.size())
        {
            // Fewer marks than binds: a {bind}'s ?N landed inside a SQL string
            // literal or a comment, where SQLite reads it as plain text. (The
            // message used to describe the opposite, extra marks; dilc review
            // pass 2, 2026-10-18.)
            std::set<int> seen;
            for (const STok& t : toks)
                if (t.k == STok::Param)
                    seen.insert(t.param);
            std::string lost;
            for (size_t n = 0; n < r.binds.size(); ++n)
                if (!seen.count((int)n + 1))
                    lost += (lost.empty() ? "" : ", ") + ("{" + r.binds[n]->text + "}");
            say((lost.empty() ? std::string("a {bind}") : lost) +
                " sits inside a SQL string or comment, where its ?N is just text to SQLite, not a "
                "parameter; a bind goes outside the quotes (a bound value needs none)");
        }
        else if (have != (int)r.binds.size())
            say("the SQL holds " + std::to_string(have - (int)r.binds.size()) +
                " parameter mark(s) of its own (a `?` or a `:name`), and a value goes in as a "
                "{bind} here");
        if (has_star_item(toks))
            q.checked.has_star = true;
        if (is_compound(toks))
            q.checked.compound = true;

        // With a Baseline, an old file's schema too: the
        // statement has to run on both, and not lean on a column order they
        // do not share.
        if (s.chain)
        {
            sqlite3_stmt* other = nullptr;
            if (sqlite3_prepare_v2(s.chain->db, r.sql.c_str(), -1, &other, nullptr) != SQLITE_OK)
                say("on a file the migrations brought up from an older version, SQLite says: " +
                    sql_error(s.chain->db) + " (it runs on the Baseline's schema)");
            if (other)
                sqlite3_finalize(other);
            if (!s.order_differs.empty())
                order_guard(toks, s, say);
        }
        std::vector<QryQuery::ResultCol> cols = result_columns(q, s, st, has_outer_join(toks));
        if (first)
        {
            q.checked.columns     = std::move(cols);
            q.checked.has_columns = true;
        }
        else if (q.checked.columns_agree)
        {
            std::string diff;
            if (cols.size() != q.checked.columns.size())
                diff = "one form returns " + std::to_string(q.checked.columns.size()) +
                       " column(s) and another " + std::to_string(cols.size());
            else
                for (size_t i = 0; i < cols.size() && diff.empty(); ++i)
                    if (cols[i].name != q.checked.columns[i].name)
                        diff = "column " + std::to_string(i + 1) + " is `" + q.checked.columns[i].name +
                               "` in one form and `" + cols[i].name + "` in another";
            if (!diff.empty())
            {
                q.checked.columns_agree  = false;
                q.checked.columns_differ = diff;
            }
        }
        sqlite3_finalize(st);
    }

    // A `*`, or an INSERT with no column list, on a table whose columns an old
    // file and a fresh one order differently.
    template <class Say>
    static void order_guard(const std::vector<STok>& toks, const SchemaDb& s, Say& say)
    {
        std::set<std::string> named;
        for (const TableRef& t : tables_of(toks))
            if (s.order_differs.count(upper_of(t.name)))
                named.insert(t.name);
        if (named.empty())
            return;
        std::string list;
        for (const std::string& n : named)
            list += (list.empty() ? "" : ", ") + n;
        const std::string why = " on " + list + ", whose columns an old file (the migrations add them "
                                "at the end) and a fresh one (the Baseline) order differently: name the "
                                "columns";
        if (has_star_item(toks))
            say("the statement takes `*`" + why);
        for (size_t i = 0; i < toks.size(); ++i)
        {
            if (!is_kw(toks[i], "INTO") || i == 0)
                continue;
            size_t j       = i + 1;
            size_t name_at = j;   // the table's own name: after `main.`, not "MAIN"
                                  // (dilc review 2026-10-18)
            if (j < toks.size() && toks[j].k == STok::Ident)
            {
                name_at = j;
                ++j;
            }
            if (j + 1 < toks.size() && is_p(toks[j], ".") && toks[j + 1].k == STok::Ident)
            {
                name_at = j + 1;
                j += 2;
            }
            if (j < toks.size() && is_kw(toks[j], "AS") && j + 1 < toks.size())
                j += 2;
            // INSERT INTO t DEFAULT VALUES names no column and reads none by
            // position: order-safe (dilc review pass 2, 2026-10-18).
            if (j + 1 < toks.size() && is_kw(toks[j], "DEFAULT") && is_kw(toks[j + 1], "VALUES"))
                continue;
            if (j < toks.size() && !is_p(toks[j], "(") &&
                s.order_differs.count(upper_of(toks[name_at].text)))
                say("the INSERT has no column list" + why);
        }
    }

    // What a described table's source declares, kept for the columns' attributes
    // (a key, a default) that the description need not spell.
    struct SourceCols
    {
        std::vector<ColInfo> cols;
        sqlite3*             db = nullptr;
    };

    QryFile&              f_;
    Diags&                d_;
    const QrySemaOptions& opt_;
    Diags                 quiet_{ "" };   // what one schema says when the other said it already
    std::map<const QryDatabase*, std::unique_ptr<SchemaDb>> schemas_;
    std::map<std::string, std::unique_ptr<SourceDb>>        sources_;
    std::map<const QryTable*, SourceCols>                   source_cols_;
    std::set<const QryDatabase*>                            said_broken_;   // a context Database's failure, said once
    int                                                     unique_made_ = 0;   // dilc_src_<n> indexes made
};

} // namespace

bool qry_check(QryFile& f, Diags& d, const QrySemaOptions& sema)
{
    Checker c(f, d, sema);
    return c.run();
}

} // namespace dilc
