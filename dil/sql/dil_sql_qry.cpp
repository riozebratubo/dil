// dil::sql::qry. See dil_sql_qry.h.
#include "dil/sql/dil_sql_qry.h"

#include "dil/sql/dil_sql_gen.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <set>
#include <unordered_map>

namespace dil {
namespace sql {
namespace qry {

//-----------------------------------------------------------------------------
// Names
//-----------------------------------------------------------------------------

const char* failure_name(Failure f)
{
    switch (f)
    {
    case Failure::None:         return "none";
    case Failure::MissingField: return "missing field";
    case Failure::Require:      return "require";
    case Failure::UnknownField: return "unknown field";
    case Failure::BadField:     return "bad field";
    case Failure::NoQuery:      return "no such query";
    case Failure::Instance:     return "takes an instance";
    case Failure::NotOpen:      return "not open";
    case Failure::Busy:         return "busy";
    case Failure::Constraint:   return "constraint";
    case Failure::Sql:          return "sql";
    case Failure::BadColumn:    return "bad column";
    case Failure::Migration:    return "migration";
    case Failure::Schema:       return "schema";
    }
    return "?";
}

const char* field_type_name(FieldType t)
{
    switch (t)
    {
    case FieldType::Int:        return "int";
    case FieldType::Real:       return "real";
    case FieldType::Bool:       return "bool";
    case FieldType::String:     return "string";
    case FieldType::IntList:    return "list<int>";
    case FieldType::RealList:   return "list<real>";
    case FieldType::StringList: return "list<string>";
    case FieldType::Enum:       return "enum";
    }
    return "?";
}

std::string Outcome::summary() const
{
    if (success)
    {
        std::string s = "ok";
        if (!message.empty())   // migrate() says what it did
            s += ": " + message;
        else if (changes)
            s += ", " + std::to_string(changes) + (changes == 1 ? " row" : " rows");
        if (last_rowid)
            s += ", rowid " + std::to_string(last_rowid);
        s += ", " + std::to_string(elapsed_us) + " us";
        return s;
    }
    std::string s = failure_name(failure);
    if (!message.empty())
        s += ": " + message;
    return s;
}

std::string real_text(double v)
{
    // Not a number, not infinite: SQLite has no literal for either.
    if (v != v || v > 1.7976931348623157e308 || v < -1.7976931348623157e308)
        return "0.0";
    char buf[40];
    snprintf(buf, sizeof(buf), "%.17g", v);
    if (!strpbrk(buf, ".eE"))
        strcat(buf, ".0");
    return buf;
}

//-----------------------------------------------------------------------------
// Assembly
//-----------------------------------------------------------------------------

void Assembly::push(Bind b)
{
    binds_.push_back(std::move(b));
    sql_ += '?';
    sql_ += std::to_string(binds_.size());
}

void Assembly::bind_int(const std::optional<int64_t>& v)
{
    Bind b;
    if (v)
    {
        b.kind = Bind::Int;
        b.i    = *v;
    }
    push(std::move(b));
}

void Assembly::bind_int_as_text(const std::optional<int64_t>& v)
{
    Bind b;
    if (v)
    {
        b.kind = Bind::Text;
        b.s    = std::to_string(*v);
    }
    push(std::move(b));
}

void Assembly::bind_real(const std::optional<double>& v)
{
    Bind b;
    if (v)
    {
        b.kind = Bind::Real;
        b.r    = *v;
    }
    push(std::move(b));
}

void Assembly::bind_real_as_text(const std::optional<double>& v)
{
    Bind b;
    if (v)
    {
        b.kind = Bind::Text;
        b.s    = real_text(*v);
    }
    push(std::move(b));
}

void Assembly::bind_bool(const std::optional<bool>& v)
{
    Bind b;
    if (v)
    {
        b.kind = Bind::Int;
        b.i    = *v ? 1 : 0;
    }
    push(std::move(b));
}

void Assembly::bind_text(const std::optional<std::string>& v)
{
    Bind b;
    if (v)
    {
        b.kind = Bind::Text;
        b.s    = *v;
    }
    push(std::move(b));
}

// How long a list may be and still be written a mark a value. SQLite before
// 3.32 takes 999 marks in a statement (SQLITE_MAX_VARIABLE_NUMBER), and that
// is the engine an `SQLITE system` app meets on Android 9 to 11 -- and its
// preview, built like it: a list of a thousand ids failed there at run time
// ("too many SQL variables") though it ran on the bundled engine. Past this
// many there, the values are written into the text as literals, which no
// limit counts; the bundled engine takes 32766 marks and keeps them.
#if DIL_SQL_322
const size_t kListMarksUpTo = 64;
#else
const size_t kListMarksUpTo = (size_t)-1;
#endif

namespace {

// A value as SQL text, read back exactly as it would have been bound.
std::string int_literal(int64_t v)
{
    // -9223372036854775808 is read as a real: the most negative int64 is
    // spelled as an expression that stays an integer.
    if (v == INT64_MIN)
        return "(-9223372036854775807-1)";
    return std::to_string(v);
}

std::string real_literal(double v)
{
    if (v != v)
        return "NULL";   // what binding a NaN stores
    if (v > 1.7976931348623157e308)
        return "9e999";  // SQLite reads an overflowing literal as infinity
    if (v < -1.7976931348623157e308)
        return "-9e999";
    return real_text(v);
}

// A quoted string literal, quotes doubled; false for text a literal cannot
// hold (a NUL), which stays a mark.
bool text_literal(const std::string& v, std::string& out)
{
    if (v.find('\0') != std::string::npos)
        return false;
    out = "'";
    for (char c : v)
    {
        if (c == '\'')
            out += '\'';
        out += c;
    }
    out += '\'';
    return true;
}

} // namespace

void Assembly::bind_ints(const std::optional<std::vector<int64_t>>& v)
{
    if (!v)
    {
        bind_null();
        return;
    }
    varies_ = true;   // a mark per value: the text follows the length
    // An empty list wrote nothing at all, which left `IN ()` -- a syntax error
    // only at run time. A subquery with no row keeps the meaning instead:
    // `x IN (SELECT NULL WHERE 0)` is the empty set, so the IN is false for
    // every x and `x NOT IN (...)` true (dilc review pass 2, 2026-10-18).
    // dilc refuses a list bind anywhere but alone inside IN (...).
    if (v->empty())
    {
        sql_ += "SELECT NULL WHERE 0";
        return;
    }
    for (size_t i = 0; i < v->size(); ++i)
    {
        if (i)
            sql_ += ',';
        if (v->size() > kListMarksUpTo)
            sql_ += int_literal((*v)[i]);
        else
            bind_int(std::optional<int64_t>((*v)[i]));
    }
}

void Assembly::bind_reals(const std::optional<std::vector<double>>& v)
{
    if (!v)
    {
        bind_null();
        return;
    }
    varies_ = true;   // a mark per value: the text follows the length
    if (v->empty())   // the empty set, as bind_ints
    {
        sql_ += "SELECT NULL WHERE 0";
        return;
    }
    for (size_t i = 0; i < v->size(); ++i)
    {
        if (i)
            sql_ += ',';
        if (v->size() > kListMarksUpTo)
            sql_ += real_literal((*v)[i]);
        else
            bind_real(std::optional<double>((*v)[i]));
    }
}

void Assembly::bind_texts(const std::optional<std::vector<std::string>>& v)
{
    if (!v)
    {
        bind_null();
        return;
    }
    varies_ = true;   // a mark per value: the text follows the length
    if (v->empty())   // the empty set, as bind_ints
    {
        sql_ += "SELECT NULL WHERE 0";
        return;
    }
    for (size_t i = 0; i < v->size(); ++i)
    {
        if (i)
            sql_ += ',';
        std::string lit;
        if (v->size() > kListMarksUpTo && text_literal((*v)[i], lit))
            sql_ += lit;
        else
            bind_text(std::optional<std::string>((*v)[i]));
    }
}

//-----------------------------------------------------------------------------
// Running one
//-----------------------------------------------------------------------------

static int64_t now_us()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

Clock::Clock()
    : start_(now_us())
{
}

int64_t Clock::elapsed_us() const
{
    return now_us() - start_;
}

void set_failure(Outcome& o, const Clock& c, Failure why, std::string message)
{
    o.success    = false;
    o.failure    = why;
    o.message    = std::move(message);
    o.elapsed_us = c.elapsed_us();
}

// `sqlite_code` is SQLite's primary code for the failure (dil::sql::code), as
// the Statement or the Database that failed says it.
static void fail_from_sqlite(Outcome& o, const Clock& c, int sqlite_code, const std::string& text)
{
    const int code = sqlite_code ? sqlite_code : ::dil::sql::code::error;
    Failure   why  = Failure::Sql;
    if (code == ::dil::sql::code::busy || code == ::dil::sql::code::locked)
        why = Failure::Busy;
    else if (code == ::dil::sql::code::constraint)
        why = Failure::Constraint;
    set_failure(o, c, why, text);
    o.sqlite_code = code;
}

//-----------------------------------------------------------------------------
// The statement cache
//-----------------------------------------------------------------------------
//
// One per connection, on the Database's extra slot, so it is finalized when the
// connection closes and never outlives it. A checked query has a handful of
// forms at most (the build counted them) and keeps every one; an unchecked
// query's text can be anything -- a free {{ }} -- so those go through a least-
// recently-used list of kUncheckedCap.

struct CachedStatement
{
    std::string          sql;
    const void*          owner = nullptr;
    bool                 pinned = false;
    Statement            st;
    bool                 busy = false;    // a Run is on it now
    uint64_t             used = 0;
    bool                 planned = false;
    std::vector<Assign>  plan;
};

namespace {

const size_t kUncheckedCap = 32;

struct CacheKey
{
    const void* owner;
    std::string sql;
    bool operator==(const CacheKey& o) const { return owner == o.owner && sql == o.sql; }
};

struct CacheKeyHash
{
    size_t operator()(const CacheKey& k) const
    {
        return std::hash<std::string>()(k.sql) * 31u + std::hash<const void*>()(k.owner);
    }
};

class StatementCache
{
public:
    // The cached statement for `sql`, prepared now if it was not there; null
    // when it does not prepare, with the reason in `failed`.
    CachedStatement* get(Database& db, const std::string& sql, const void* owner, bool pinned,
                         Statement& failed)
    {
        CacheKey key{ owner, sql };
        auto     it = map_.find(key);
        if (it != map_.end())
        {
            it->second->used = ++tick_;
            return it->second.get();
        }

        Statement st = db.prepare(sql);
        if (!st.ok())
        {
            failed = std::move(st);
            return nullptr;
        }
        std::unique_ptr<CachedStatement> e(new CachedStatement());
        e->sql    = sql;
        e->owner  = owner;
        e->pinned = pinned;
        e->st     = std::move(st);
        e->used   = ++tick_;
        CachedStatement* raw = e.get();
        map_[key]            = std::move(e);
        if (!pinned)
            evict();
        return raw;
    }

private:
    void evict()
    {
        for (;;)
        {
            size_t                                                                  loose = 0;
            std::unordered_map<CacheKey, std::unique_ptr<CachedStatement>, CacheKeyHash>::iterator oldest = map_.end();
            for (auto it = map_.begin(); it != map_.end(); ++it)
            {
                if (it->second->pinned)
                    continue;
                ++loose;
                if (!it->second->busy && (oldest == map_.end() || it->second->used < oldest->second->used))
                    oldest = it;
            }
            if (loose <= kUncheckedCap || oldest == map_.end())
                return;
            map_.erase(oldest);
        }
    }

    std::unordered_map<CacheKey, std::unique_ptr<CachedStatement>, CacheKeyHash> map_;
    uint64_t                                                                      tick_ = 0;
};

void release_cache(void* p)
{
    delete static_cast<StatementCache*>(p);
}

StatementCache& cache_of(Database& db)
{
    if (!db.extra())
        db.set_extra(new StatementCache(), &release_cache);
    return *static_cast<StatementCache*>(db.extra());
}

} // namespace

//-----------------------------------------------------------------------------
// Run
//-----------------------------------------------------------------------------

Run::Run(Database& db, const Assembly& a, Outcome& o, const Clock& c, bool pinned, const void* owner)
    : db_(db)
    , o_(o)
    , clk_(c)
{
    if (!db.is_open())
    {
        set_failure(o, c, Failure::NotOpen, "the database is not open");
        return;
    }
    // 0 before: a rowid afterwards means this statement inserted a row, and
    // never a stale one from a statement before it.
    db.forget_last_insert_rowid();
    total_before_ = db.total_changes();

    Statement failed;
    // A list's values are a mark each, so its text is one of as many as there
    // are lengths: kept among the unpinned ones, which are let go of when
    // there are too many, rather than pinned one per length for good.
    cached_ = cache_of(db).get(db, a.sql(), owner, pinned && !a.varies(), failed);
    if (!cached_)
    {
        fail_from_sqlite(o, c, failed.error_code(), failed.error());
        return;
    }
    if (cached_->busy)
    {
        // The same statement is mid-run further up the stack (a codec or a
        // setter that ran a query): a private copy for this one.
        cached_ = nullptr;
        own_    = db.prepare(a.sql());
        if (!own_.ok())
        {
            fail_from_sqlite(o, c, own_.error_code(), own_.error());
            return;
        }
        st_ = &own_;
    }
    else
    {
        cached_->busy = true;
        st_           = &cached_->st;
    }
    held_ = true;

    st_->reset();
    st_->clear_bindings();
    const std::vector<Assembly::Bind>& binds = a.binds();
    for (size_t i = 0; i < binds.size(); ++i)
    {
        const Assembly::Bind& b = binds[i];
        const int             n = (int)i + 1;
        bool                  bound = true;
        switch (b.kind)
        {
        case Assembly::Bind::Null: bound = st_->bind_null(n); break;
        case Assembly::Bind::Int:  bound = st_->bind_int(n, b.i); break;
        case Assembly::Bind::Real: bound = st_->bind_real(n, b.r); break;
        case Assembly::Bind::Text: bound = st_->bind_text(n, b.s); break;
        case Assembly::Bind::Blob: bound = st_->bind_blob(n, b.s.data(), b.s.size()); break;
        }
        if (!bound)
        {
            fail_from_sqlite(o, c, st_->error_code(), st_->error());
            finish();
            return;
        }
    }
    ok_ = true;
}

Run::~Run()
{
    finish();
}

bool Run::step()
{
    if (!ok_ || done_)
        return false;
    if (st_->step())
        return true;
    done_ = true;
    return false;
}

const Statement& Run::statement() const
{
    return *st_;
}

int Run::columns() const
{
    return st_ ? st_->column_count() : 0;
}

bool Run::expect_columns(int n)
{
    if (!ok_)
        return false;
    const int have = st_->column_count();
    if (have == n)
        return true;
    set_failure(o_, clk_, Failure::BadColumn,
                "the statement returns " + std::to_string(have) + " column(s) and this query was built "
                "for " + std::to_string(n) + " (has a table its `table` block describes changed?)");
    ok_ = false;
    finish();
    return false;
}

bool Run::expect_at_least(int n)
{
    if (!ok_)
        return false;
    const int have = st_->column_count();
    if (have >= n)
        return true;
    set_failure(o_, clk_, Failure::BadColumn,
                "the statement returns " + std::to_string(have) + " column(s) and this query reads " +
                    (n == 1 ? std::string("the first") : "the first " + std::to_string(n)));
    ok_ = false;
    finish();
    return false;
}

const std::vector<Assign>& Run::plan(const NameRule* rules, size_t n)
{
    std::vector<Assign>& out     = cached_ ? cached_->plan : local_plan_;
    bool&                planned = cached_ ? cached_->planned : local_planned_;
    if (planned || !ok_)
        return out;
    planned = true;

    struct Cand
    {
        int     column;
        int16_t slot, member, order;
        bool    natural;
    };
    std::vector<Cand> cands;
    const int         cols = st_->column_count();
    for (int i = 0; i < cols; ++i)
    {
        const std::string name = base_column_name(st_->column_name(i));
        for (size_t r = 0; r < n; ++r)
            if (name == rules[r].column)
                cands.push_back({ i, rules[r].slot, rules[r].member, rules[r].order, rules[r].natural });
    }

    // Rules that feed the same member compete: the later `map` line wins, and
    // between two columns of one rule (a join with two `id`s) the later column.
    std::vector<Cand> kept;
    for (size_t i = 0; i < cands.size(); ++i)
    {
        bool beaten = false;
        for (size_t j = 0; j < cands.size() && !beaten; ++j)
            if (j != i && cands[j].member == cands[i].member &&
                (cands[j].order > cands[i].order ||
                 (cands[j].order == cands[i].order && cands[j].column > cands[i].column)))
                beaten = true;
        if (!beaten)
            kept.push_back(cands[i]);
    }

    // The set order: natural pairings by column, then the
    // explicit lines as written -- what dilc's by-position reader does too
    // (qry_sets_before()), so a setter that resets another member is safe.
    std::stable_sort(kept.begin(), kept.end(), [](const Cand& a, const Cand& b) {
        if (a.natural != b.natural)
            return a.natural;
        if (a.natural)
            return a.column < b.column;
        if (a.order != b.order)
            return a.order < b.order;
        return a.column < b.column;
    });
    for (const Cand& c : kept)
        out.push_back({ (int16_t)c.column, c.slot });
    return out;
}

void Run::finish()
{
    if (finished_)
        return;
    finished_ = true;
    if (!held_)
        return;

    if (ok_)
    {
        if (st_->failed())
            fail_from_sqlite(o_, clk_, st_->error_code(), st_->error());
        else
        {
            o_.success    = true;
            o_.failure    = Failure::None;
            o_.changes    = db_.total_changes() != total_before_ ? db_.changes() : 0;
            o_.last_rowid = db_.last_insert_rowid();
            o_.elapsed_us = clk_.elapsed_us();
        }
    }
    // Back to idle: a cached statement holds no lock, and its bindings go.
    st_->reset();
    st_->clear_bindings();
    if (cached_)
        cached_->busy = false;
    held_ = false;
}

std::string base_column_name(const char* name)
{
    std::string s;
    for (const char* p = name ? name : ""; *p; ++p)
        s += (*p >= 'A' && *p <= 'Z') ? (char)(*p - 'A' + 'a') : *p;
    const size_t colon = s.rfind(':');
    if (colon != std::string::npos)
    {
        std::string tail = s.substr(colon + 1);
        if (!tail.empty() && tail.back() == '?')
            tail.pop_back();
        if (tail == "int" || tail == "real" || tail == "string" || tail == "bool" || tail == "bytes")
            s.resize(colon);
    }
    return s;
}

#if DIL_SQL_322
// The highest ?N in a statement's text: quoted names and string literals
// skipped (a `"` inside '5" tall' used to stop the count; dilc review
// 2026-10-19). A doubled quote inside either closes and reopens it, which
// comes to the same.
static size_t highest_mark(const std::string& sql)
{
    size_t top = 0;
    char   quote = 0;
    for (size_t i = 0; i < sql.size(); ++i)
    {
        if (quote)
        {
            if (sql[i] == quote)
                quote = 0;
        }
        else if (sql[i] == '"' || sql[i] == '\'')
            quote = sql[i];
        else if (sql[i] == '?')
        {
            size_t n = 0;
            while (i + 1 < sql.size() && sql[i + 1] >= '0' && sql[i + 1] <= '9')
                n = n * 10 + (size_t)(sql[++i] - '0');
            top = n > top ? n : top;
        }
    }
    return top;
}

// A generated upsert on SQLite 3.22 (gen::upsert_sql_322): its UPDATE, then --
// when that changed no row -- its INSERT, in one savepoint, so another
// connection cannot put the row there between the two. What the caller hears
// is the outcome of the one that settled it: the UPDATE's (a change, no rowid)
// or the INSERT's.
static void execute_update_first(Database& db, const Assembly& a, Outcome& o, const Clock& c, bool pinned,
                                 const void* owner)
{
    if (!db.is_open())
    {
        set_failure(o, c, Failure::NotOpen, "the database is not open");
        return;
    }
    if (!db.begin())
    {
        fail_from_sqlite(o, c, db.error_code(), db.error());
        return;
    }
    Assembly update;
    update.text(a.update_first());
    const size_t marks = a.update_first_binds() >= 0 ? (size_t)a.update_first_binds()
                                                     : highest_mark(a.update_first());
    for (size_t i = 0; i < marks && i < a.binds().size(); ++i)
        update.add_bind_raw(a.binds()[i]);
    execute(db, update, o, c, ScalarKind::None, nullptr, pinned, owner);
    if (o.success && o.changes == 0)
    {
        Assembly insert = a;
        insert.update_first(std::string());
        o = Outcome();
        execute(db, insert, o, c, ScalarKind::None, nullptr, pinned, owner);
    }
    if (!o.success)
    {
        db.rollback();
        return;
    }
    if (!db.commit())
    {
        db.rollback();
        fail_from_sqlite(o, c, db.error_code(), db.error());
    }
}
#endif

void execute(Database& db, const Assembly& a, Outcome& o, const Clock& c, ScalarKind kind,
             Scalar* sc, bool pinned, const void* owner)
{
#if DIL_SQL_322
    if (!a.update_first().empty())
    {
        execute_update_first(db, a, o, c, pinned, owner);
        return;
    }
#else
    // Code dilc wrote for SQLite 3.22 (--sqlite android) run by a runtime built
    // for the bundled engine: the INSERT alone would be half of an upsert.
    if (!a.update_first().empty())
    {
        set_failure(o, c, Failure::Sql, "this query was compiled for SQLite 3.22 (dilc --sqlite android) "
                                        "and this runtime was not (DIL_SQL_322): build both the same way");
        return;
    }
#endif
    Run run(db, a, o, c, pinned, owner);
    if (!run.ok())
        return;

    bool first = true;
    while (run.step())
    {
        const Statement& st = run.statement();
        if (first && kind != ScalarKind::None && sc && st.column_count() > 0 && !st.is_null(0))
        {
            sc->has = true;
            switch (kind)
            {
            case ScalarKind::Int:  sc->i = st.int64(0); break;
            case ScalarKind::Real: sc->r = st.real(0); break;
            case ScalarKind::Text: sc->s = st.string(0); break;
            case ScalarKind::Bool: sc->i = st.int64(0) != 0 ? 1 : 0; break;
            case ScalarKind::None: break;
            }
        }
        first = false;
    }
    run.finish();
    if (!o.success && sc)
        *sc = Scalar();
}

//-----------------------------------------------------------------------------
// Generated writes
//-----------------------------------------------------------------------------

bool Columns::build(Assembly& a, GenKind kind, const char* table, const char* const* conflict,
                    size_t conflict_count) const
{
    std::vector<std::string> values, keys, table_keys;
    std::vector<const Item*> value_items, key_items;
    for (const Item& it : items_)
    {
        (it.key ? keys : values).push_back(it.name);
        (it.key ? key_items : value_items).push_back(&it);
        if (it.pk)
            table_keys.push_back(it.name);
    }

    std::string sql;
    switch (kind)
    {
    case GenKind::Insert: sql = gen::insert_sql(table, values); break;
    case GenKind::Upsert:
    {
        std::vector<std::string> target;
        for (size_t i = 0; i < conflict_count; ++i)
            target.push_back(conflict[i]);
#if DIL_SQL_322
        // Android's own engine may be 3.22, which has no ON CONFLICT clause.
        std::string first;
        sql = gen::upsert_sql_322(table, values, target, table_keys, first);
        a.update_first(std::move(first));
#else
        sql = gen::upsert_sql(table, values, target, table_keys);
#endif
        break;
    }
    case GenKind::Update: sql = gen::update_sql(table, values, keys); break;
    case GenKind::Delete: sql = gen::delete_sql(table, keys); break;
    }
    if (sql.empty())
        return false;

    // The text carries its own ?N, numbered in this order.
    a.text(sql);
    for (const Item* it : value_items)
        a.add_bind_raw(it->bind);
    for (const Item* it : key_items)
        a.add_bind_raw(it->bind);
    return true;
}

Batch::Batch(Database& db, Outcome& o, const Clock& c)
    : db_(db)
    , o_(o)
    , clk_(c)
{
    if (!db.is_open())
    {
        set_failure(o, c, Failure::NotOpen, "the database is not open");
        return;
    }
    if (!db.begin())
    {
        fail_from_sqlite(o, c, db.error_code(), db.error());
        return;
    }
    open_ = true;
    ok_   = true;
}

Batch::~Batch()
{
    // Not finished by hand: never commit what was not asked to be.
    if (!done_)
    {
        done_ = true;
        if (open_)
            db_.rollback();
        open_ = false;
    }
}

bool Batch::step(const Assembly& a, bool pinned, const void* owner)
{
    step_rowid_ = 0;
    if (!ok_)
        return false;
    Outcome one;
    execute(db_, a, one, clk_, ScalarKind::None, nullptr, pinned, owner);
    const int row = row_++;
    if (!one.success)
    {
        fail(one.failure, "row " + std::to_string(row) + ": " + one.message);
        o_.sqlite_code = one.sqlite_code;
        return false;
    }
    changes_ += one.changes;
    step_rowid_ = one.last_rowid;
    if (one.last_rowid)
        last_rowid_ = one.last_rowid;
    return true;
}

void Batch::fail(Failure why, std::string message)
{
    ok_ = false;
    set_failure(o_, clk_, why, std::move(message));
}

void Batch::finish()
{
    if (done_)
        return;
    done_ = true;
    if (!open_)
        return;
    open_ = false;
    if (!ok_)
    {
        db_.rollback();
        return;
    }
    if (!db_.commit())
    {
        db_.rollback();
        ok_ = false;
        fail_from_sqlite(o_, clk_, db_.error_code(), db_.error());
        return;
    }
    o_.success    = true;
    o_.failure    = Failure::None;
    o_.changes    = changes_;
    o_.last_rowid = last_rowid_;
    o_.elapsed_us = clk_.elapsed_us();
}

//-----------------------------------------------------------------------------
// Parsing
//-----------------------------------------------------------------------------

static std::string trimmed(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && isspace((unsigned char)s[a]))
        ++a;
    while (b > a && isspace((unsigned char)s[b - 1]))
        --b;
    return s.substr(a, b - a);
}

bool parse_int(const std::string& s, int64_t& out)
{
    const std::string t = trimmed(s);
    if (t.empty())
        return false;
    errno         = 0;
    char*     end = nullptr;
    const long long v = strtoll(t.c_str(), &end, 10);
    if (errno != 0 || !end || *end != '\0')
        return false;
    out = v;
    return true;
}

bool parse_real(const std::string& s, double& out)
{
    const std::string t = trimmed(s);
    if (t.empty())
        return false;
    errno       = 0;
    char*  end  = nullptr;
    const double v = strtod(t.c_str(), &end);
    if (errno != 0 || !end || *end != '\0')
        return false;
    out = v;
    return true;
}

bool parse_bool(const std::string& s, bool& out)
{
    std::string t = trimmed(s);
    for (char& c : t)
        c = (char)tolower((unsigned char)c);
    if (t == "true" || t == "1")
    {
        out = true;
        return true;
    }
    if (t == "false" || t == "0")
    {
        out = false;
        return true;
    }
    return false;
}

static void split_list(const std::string& s, std::vector<std::string>& parts)
{
    std::string cur;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == ',')
        {
            cur += ',';
            ++i;
        }
        else if (s[i] == ',')
        {
            parts.push_back(cur);
            cur.clear();
        }
        else
            cur += s[i];
    }
    parts.push_back(cur);
}

bool parse_int_list(const std::string& s, std::vector<int64_t>& out)
{
    out.clear();
    if (trimmed(s).empty())
        return true;
    std::vector<std::string> parts;
    split_list(s, parts);
    for (const std::string& p : parts)
    {
        int64_t v = 0;
        if (!parse_int(p, v))
            return false;
        out.push_back(v);
    }
    return true;
}

bool parse_real_list(const std::string& s, std::vector<double>& out)
{
    out.clear();
    if (trimmed(s).empty())
        return true;
    std::vector<std::string> parts;
    split_list(s, parts);
    for (const std::string& p : parts)
    {
        double v = 0;
        if (!parse_real(p, v))
            return false;
        out.push_back(v);
    }
    return true;
}

void parse_text_list(const std::string& s, std::vector<std::string>& out)
{
    out.clear();
    if (s.empty())
        return;
    split_list(s, out);
}

//-----------------------------------------------------------------------------
// Migrations
//-----------------------------------------------------------------------------

namespace {

bool read_int(Database& db, const char* sql, int64_t& out)
{
    Statement st = db.prepare(sql);
    if (!st.ok())
        return false;
    if (st.step())
        out = st.int64(0);
    return !st.failed();
}

// What `PRAGMA foreign_key_check` reports, one string per violation.
bool violations(Database& db, std::set<std::string>& out)
{
    Statement st = db.prepare("PRAGMA foreign_key_check");
    if (!st.ok())
        return false;
    while (st.step())
    {
        std::string one = st.string(0);
        one += '|';
        one += std::to_string(st.int64(1));
        one += '|';
        one += st.string(2);
        one += '|';
        one += std::to_string(st.int64(3));
        out.insert(one);
    }
    return !st.failed();
}

std::string quote(const char* s)
{
    std::string o = "\"";
    for (const char* p = s; *p; ++p)
    {
        if (*p == '"')
            o += '"';
        o += *p;
    }
    return o + "\"";
}

bool set_version(Database& db, const DatabaseDesc& d, int64_t v)
{
    if (!d.versions_table)
        return db.set_user_version(v);
    if (d.versions_column)
    {
        // The app's own table (a ported app's schema_version, say): kept at one
        // row, as the apps that read it with LIMIT 1 and stamp it with UPDATE
        // wrote it. A migration may have made it in its own layout; when none
        // did, the bare minimum.
        const std::string t = quote(d.versions_table), c = quote(d.versions_column);
        if (!db.exec("CREATE TABLE IF NOT EXISTS " + t + "(" + c + " INTEGER PRIMARY KEY)") ||
            !db.exec("DELETE FROM " + t))
            return false;
        Statement st = db.prepare("INSERT INTO " + t + "(" + c + ") VALUES (?1)");
        return st.ok() && st.bind_int(1, v) && st.exec();
    }
    // The table is DIL's own: one row, nothing referring to it, no trigger --
    // so REPLACE is the same as an upsert, and SQLite 3.22 (Android 9's, which an
    // app on the phone's own engine meets) has no upsert.
    Statement st = db.prepare("INSERT OR REPLACE INTO " + quote(d.versions_table) +
                              "(id, version) VALUES (1, ?1)");
    return st.ok() && st.bind_int(1, v) && st.exec();
}

bool has_table(Database& db, const char* name)
{
    Statement st = db.prepare("SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = ?1");
    return st.ok() && st.bind_text(1, name) && st.step();
}

// No table, view, index or trigger of the file's own: a Baseline's to make.
// (DilSql opens with NO_LOCALIZED_COLLATORS, but a file another Android
// program made may hold the android_metadata table it writes otherwise.)
bool is_empty(Database& db, bool& out)
{
    Statement st = db.prepare("SELECT 1 FROM sqlite_master WHERE name NOT LIKE 'sqlite\\_%' ESCAPE '\\' "
                              "AND name <> 'android_metadata' LIMIT 1");
    if (!st.ok())
        return false;
    out = !st.step();
    return !st.failed();
}

// `ensure column`: ALTER TABLE ... ADD COLUMN when table_info lacks it.
bool ensure_column(Database& db, const EnsureColumnDesc& e, std::string& why)
{
    Statement st = db.prepare("PRAGMA table_info(" + quote(e.table) + ")");
    if (!st.ok())
    {
        why = db.error();
        return false;
    }
    bool table = false, found = false;
    while (!found && st.step())
    {
        table = true;
        const std::string n = st.string(1);
        found = n.size() == strlen(e.column);
        for (size_t i = 0; found && i < n.size(); ++i)
            found = tolower((unsigned char)n[i]) == tolower((unsigned char)e.column[i]);
    }
    if (st.failed())
    {
        why = db.error();
        return false;
    }
    if (found)
        return true;
    if (!table)
    {
        why = std::string("ensure column ") + e.table + "." + e.column + ": there is no table " + e.table;
        return false;
    }
    if (!db.exec(std::string("ALTER TABLE ") + quote(e.table) + " ADD COLUMN " + quote(e.column) + " " + e.decl))
    {
        why = std::string("ensure column ") + e.table + "." + e.column + ": " + db.error();
        return false;
    }
    return true;
}

// One migration (or the Baseline) in its transaction, with foreign keys off
// around it and the version bumped inside it.
bool run_step(Database& db, const DatabaseDesc& d, const MigrationDesc& m, bool fk_on,
              const std::string& name, Outcome& o, Clock& clk)
{
    std::string why;

    // Off outside the transaction, back on after it.
    if (fk_on && !db.exec("PRAGMA foreign_keys=OFF"))
    {
        set_failure(o, clk, Failure::Migration, name + ": " + db.error());
        return false;
    }

    const bool began = db.begin();
    bool       ok    = began;
    std::set<std::string> before, after;
    if (!ok)
        why = db.error();
    if (ok && !(ok = violations(db, before)))
        why = "cannot check foreign keys: " + db.error();
    for (uint16_t i = 0; ok && i < m.ensure_count; ++i)
        ok = ensure_column(db, m.ensures[i], why);
    if (ok && m.sql && *m.sql && !(ok = db.exec(m.sql)))
        why = db.error();
    if (ok && !(ok = set_version(db, d, m.version)))
        why = "cannot record the version: " + db.error();
    if (ok && !(ok = violations(db, after)))
        why = "cannot check foreign keys: " + db.error();
    if (ok)
    {
        for (const std::string& v : after)
            if (!before.count(v))
            {
                ok  = false;
                why = "it leaves a foreign-key violation it did not find (" + v.substr(0, v.find('|')) +
                      " row " + v.substr(v.find('|') + 1, v.find('|', v.find('|') + 1) - v.find('|') - 1) +
                      ")";
                break;
            }
    }
    if (ok && !(ok = db.commit()))
        why = db.error();

    const int code = db.error_code();
    if (!ok)
    {
        if (began)
            db.rollback();
        if (fk_on)
            db.exec("PRAGMA foreign_keys=ON");
        set_failure(o, clk, Failure::Migration, name + ": " + why);
        o.sqlite_code = code;
        return false;
    }
    if (fk_on && !db.exec("PRAGMA foreign_keys=ON"))
    {
        set_failure(o, clk, Failure::Migration, name + ": " + db.error());
        return false;
    }
    return true;
}

} // namespace

Outcome migrate(Database& db, const DatabaseDesc& d)
{
    Outcome o;
    Clock   clk;

    if (!db.is_open())
    {
        set_failure(o, clk, Failure::NotOpen, "the database is not open");
        return o;
    }
    if (db.in_transaction())
    {
        set_failure(o, clk, Failure::Migration,
                    std::string(d.id) + ".migrate() cannot run inside a transaction: SQLite ignores "
                                        "PRAGMA foreign_keys there, and a migration that rebuilds a "
                                        "table would cascade deletes");
        return o;
    }

    // Before anything is made in it: is the file a Baseline's?
    bool empty = false;
    if (d.baseline && !is_empty(db, empty))
    {
        set_failure(o, clk, Failure::Migration, "cannot read the schema: " + db.error());
        return o;
    }

    // The counter: PRAGMA user_version, a table of the Database's own, or one
    // of the app's (its MAX; 0 while the table is not there).
    int64_t current = 0;
    if (d.versions_table && d.versions_column)
    {
        if (has_table(db, d.versions_table) &&
            !read_int(db, ("SELECT COALESCE(MAX(" + quote(d.versions_column) + "), 0) FROM " +
                           quote(d.versions_table)).c_str(),
                      current))
        {
            set_failure(o, clk, Failure::Migration, "cannot read the version: " + db.error());
            return o;
        }
    }
    else if (d.versions_table)
    {
        const std::string t = quote(d.versions_table);
        if (!db.exec("CREATE TABLE IF NOT EXISTS " + t +
                     "(id INTEGER PRIMARY KEY CHECK (id = 1), version INTEGER NOT NULL)"))
        {
            set_failure(o, clk, Failure::Migration,
                        "cannot create the versions table: " + db.error());
            return o;
        }
        read_int(db, ("SELECT version FROM " + t + " WHERE id = 1").c_str(), current);
    }
    else
        current = db.user_version();

    int64_t fk_on = 0;
    read_int(db, "PRAGMA foreign_keys", fk_on);

    int  applied  = 0;
    bool baseline = false;
    if (d.baseline && empty && current == 0)
    {
        if (!run_step(db, d, *d.baseline, fk_on != 0, "the baseline", o, clk))
            return o;
        current  = d.baseline->version;
        baseline = true;
    }

    for (uint16_t i = 0; i < d.migration_count; ++i)
    {
        const MigrationDesc& m = d.migrations[i];
        if (m.version <= current)
            continue;
        if (!run_step(db, d, m, fk_on != 0, "migration " + std::to_string(m.version), o, clk))
            return o;
        current = m.version;
        ++applied;
    }

    o.success    = true;
    o.changes    = applied + (baseline ? 1 : 0);
    o.elapsed_us = clk.elapsed_us();
    if (baseline)
        o.message = "made the schema from the baseline (version " + std::to_string(d.baseline->version) + ")" +
                    (applied ? ", then applied " + std::to_string(applied) + " migration(s)" : "");
    else
        o.message = applied ? "applied " + std::to_string(applied) + " migration(s)" : "up to date";
    return o;
}

//-----------------------------------------------------------------------------
// check_schema
//-----------------------------------------------------------------------------

namespace {

enum class Aff { Integer, Text, Blob, Real, Numeric, None };

Aff affinity_of(const std::string& decl)
{
    std::string u = decl;
    for (char& c : u)
        c = (char)toupper((unsigned char)c);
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

bool matches(ColType t, Aff a)
{
    if (a == Aff::None)
        return true;   // a column declared with no type holds anything
    switch (t)
    {
    case ColType::Int:
    case ColType::Bool:   return a == Aff::Integer || a == Aff::Numeric;
    case ColType::Real:   return a == Aff::Real || a == Aff::Numeric;
    case ColType::String: return a == Aff::Text;
    case ColType::Bytes:  return a == Aff::Blob;
    }
    return false;
}

const char* col_type_name(ColType t)
{
    switch (t)
    {
    case ColType::Int:    return "int";
    case ColType::Real:   return "real";
    case ColType::String: return "string";
    case ColType::Bool:   return "bool";
    case ColType::Bytes:  return "bytes";
    }
    return "?";
}

bool same_name(const std::string& a, const char* b)
{
    if (a.size() != strlen(b))
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
            return false;
    return true;
}

} // namespace

CheckResult check_schema(Database& db, const DatabaseDesc& d)
{
    CheckResult r;
    Clock       clk;

    if (!db.is_open())
    {
        set_failure(r, clk, Failure::NotOpen, "the database is not open");
        return r;
    }

    for (uint16_t t = 0; t < d.table_count; ++t)
    {
        const TableDesc& td = d.tables[t];
        struct Have
        {
            std::string name, decl;
        };
        std::vector<Have> have;
        // table_xinfo is 3.26's (it shows generated columns too); an older
        // engine -- Android 9's 3.22 -- skips a pragma it does not know without
        // a word, and every table read as missing there. table_info then, as
        // dilc's own check does (dil_qry_check.cpp).
        for (const char* pragma : { "table_xinfo", "table_info" })
        {
            Statement st = db.prepare(std::string("PRAGMA ") + pragma + "(" + quote(td.name) + ")");
            while (st.ok() && st.step())
                have.push_back({ st.string(1), st.string(2) });
            if (!have.empty())
                break;
        }
        if (have.empty())
        {
            r.problems.push_back(std::string("table ") + td.name + " is missing");
            continue;
        }
        for (uint16_t c = 0; c < td.column_count; ++c)
        {
            const ColumnDesc& cd    = td.columns[c];
            const Have*       found = nullptr;
            for (const Have& h : have)
                if (same_name(h.name, cd.name))
                    found = &h;
            if (!found)
            {
                r.problems.push_back(std::string("table ") + td.name + " has no column " + cd.name);
                continue;
            }
            if (!matches(cd.type, affinity_of(found->decl)))
                r.problems.push_back(std::string("column ") + td.name + "." + cd.name + " is " +
                                     found->decl + ", and it is described as " +
                                     col_type_name(cd.type));
        }
    }

    // A function or collation the app was to register, told apart from one
    // registered with another number of arguments by what SQLite says.
    for (uint16_t f = 0; f < d.function_count; ++f)
    {
        std::string sql = std::string("SELECT ") + quote(d.functions[f].name) + "(";
        const int   n   = d.functions[f].nargs < 0 ? 1 : d.functions[f].nargs;
        for (int i = 0; i < n; ++i)
            sql += i ? ",NULL" : "NULL";
        sql += ")";
        const Statement st = db.prepare(sql);
        if (!st.ok() && strstr(st.error().c_str(), "no such function"))
            r.problems.push_back(std::string("the SQL function ") + d.functions[f].name +
                                 " was never registered on this connection");
    }
    for (uint16_t c = 0; c < d.collation_count; ++c)
    {
        const std::string sql = std::string("SELECT 'a' = 'b' COLLATE ") + quote(d.collations[c]);
        const Statement   st  = db.prepare(sql);
        if (!st.ok())
            r.problems.push_back(std::string("the collation ") + d.collations[c] +
                                 " was never registered on this connection");
    }

    r.elapsed_us = clk.elapsed_us();
    if (r.problems.empty())
    {
        r.success = true;
        return r;
    }
    r.success = false;
    r.failure = Failure::Schema;
    r.message = r.problems[0];
    if (r.problems.size() > 1)
        r.message += " (and " + std::to_string(r.problems.size() - 1) + " more)";
    return r;
}

//-----------------------------------------------------------------------------
// The registry
//-----------------------------------------------------------------------------

namespace {

std::vector<const QueryDesc*>& registry()
{
    static std::vector<const QueryDesc*> r;
    return r;
}

} // namespace

void register_queries(const QueryDesc* const* descs, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        registry().push_back(descs[i]);
}

const QueryDesc* find_query(const char* id)
{
    if (!id)
        return nullptr;
    for (const QueryDesc* d : registry())
        if (strcmp(d->id, id) == 0)
            return d;
    return nullptr;
}

TextResult run(Database& db, const char* id, const Fields& params)
{
    const QueryDesc* d = find_query(id);
    if (!d)
    {
        TextResult r;
        Clock      c;
        set_failure(r, c, Failure::NoQuery,
                    std::string("no query is registered under the id \"") + (id ? id : "") + "\"");
        return r;
    }
    return d->run(db, params);
}

} // namespace qry
} // namespace sql
} // namespace dil
