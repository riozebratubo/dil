// dil_compat_sql.h -- written by qt2dil into a converted project that used QSqlDatabase/QSqlQuery
// (src/dil_compat_sql.h): the calls such code makes, over dil::sql. The app links dil::sql (`SQL` in
// dil_app(), which qt2dil adds when Qt's Sql module was in find_package).
//
// QSqlQuery::exec() of a SELECT leaves the statement to be stepped by next(); of anything else it runs it. Values
// come back as dil_compat::Variant (dil_compat.h). Errors are values (lastError()), as in Qt.
#pragma once

#include "dil_compat.h"
#include "dil/sql/dil_sql.h"

namespace dil_compat {

class SqlError
{
public:
    SqlError() = default;
    explicit SqlError(std::string text, int code = 0) : text_(std::move(text)), code_(code) {}
    std::string text() const { return text_; }
    std::string databaseText() const { return text_; }
    std::string driverText() const { return text_; }
    bool        isValid() const { return !text_.empty(); }
    int         nativeErrorCode() const { return code_; }

private:
    std::string text_;
    int         code_ = 0;
};

class SqlDatabase
{
public:
    static constexpr const char* defaultConnection = "qt_sql_default_connection";

    SqlDatabase() = default;

    static SqlDatabase addDatabase(const std::string& /*driver*/, const std::string& connection = defaultConnection)
    {
        auto& r = registry();
        auto  d = std::make_shared<Core>();
        r[connection] = d;
        SqlDatabase h;
        h.core_ = d;
        return h;
    }
    static SqlDatabase database(const std::string& connection = defaultConnection, bool open = true)
    {
        auto&       r  = registry();
        const auto  it = r.find(connection);
        SqlDatabase h;
        if (it != r.end())
        {
            h.core_ = it->second;
            if (open && !h.isOpen())
                h.open();
        }
        return h;
    }
    static bool contains(const std::string& connection = defaultConnection) { return registry().count(connection) != 0; }
    static void removeDatabase(const std::string& connection) { registry().erase(connection); }
    static bool isDriverAvailable(const std::string& name) { return name == "QSQLITE"; }

    bool        isValid() const { return core_ != nullptr; }
    void        setDatabaseName(const std::string& n) { if (core_) core_->name = n; }
    std::string databaseName() const { return core_ ? core_->name : std::string(); }
    void        setConnectOptions(const std::string&) {}
    bool        open()
    {
        if (!core_)
            return false;
        if (core_->db.is_open())
            return true;
        const bool ok = core_->db.open(core_->name.c_str());
        core_->err   = ok ? SqlError() : SqlError(core_->db.error(), core_->db.error_code());
        return ok;
    }
    void close()
    {
        if (core_)
            core_->db.close();
    }
    bool     isOpen() const { return core_ && core_->db.is_open(); }
    bool     isOpenError() const { return core_ && core_->err.isValid(); }
    SqlError lastError() const { return core_ ? core_->err : SqlError("no database"); }
    bool     transaction() { return core_ && core_->db.begin(); }
    bool     commit() { return core_ && core_->db.commit(); }
    bool     rollback() { return core_ && core_->db.rollback(); }
    bool     exec_raw(const std::string& sql)
    {
        if (!core_)
            return false;
        const bool ok = core_->db.exec(sql);
        core_->err   = ok ? SqlError() : SqlError(core_->db.error(), core_->db.error_code());
        return ok;
    }
    dil::sql::Database* native() const { return core_ ? &core_->db : nullptr; }

private:
    struct Core
    {
        dil::sql::Database db;
        std::string        name;
        SqlError           err;
    };
    static std::map<std::string, std::shared_ptr<Core>>& registry()
    {
        static std::map<std::string, std::shared_ptr<Core>> r;
        return r;
    }
    std::shared_ptr<Core> core_;
};

class SqlQuery
{
public:
    SqlQuery() : db_(SqlDatabase::database()) {}
    explicit SqlQuery(const SqlDatabase& db) : db_(db) {}
    explicit SqlQuery(const std::string& sql, const SqlDatabase& db = SqlDatabase::database()) : db_(db)
    {
        if (!sql.empty())
            exec(sql);
    }

    bool prepare(const std::string& sql)
    {
        finish();
        auto* d = db_.native();
        if (!d || !d->is_open())
        {
            err_ = SqlError("database not open");
            return false;
        }
        stmt_   = d->prepare(sql);
        select_ = stmt_.ok() && stmt_.column_count() > 0;
        if (!stmt_.ok())
        {
            err_ = SqlError(stmt_.error());
            return false;
        }
        err_       = SqlError();
        next_pos_  = 1;
        binds_.clear();
        prepared_  = true;
        return true;
    }
    void addBindValue(const Variant& v) { bind_at(next_pos_++, v); }
    void bindValue(int pos, const Variant& v) { bind_at(pos + 1, v); }   // Qt counts from 0
    void bindValue(const std::string& name, const Variant& v) { bind_at(stmt_.index_of(name.c_str()), v); }

    // As QSqlQuery::exec(): the values bound so far go in now (QSQLiteResult
    // binds at exec, after sqlite3_reset), and addBindValue() starts again from
    // the first placeholder (resetBindCount()). Bound straight onto the
    // statement, a value given after an exec() was refused -- SQLite takes no
    // binding until the statement is reset -- and addBindValue() went on
    // counting, so the usual prepare / addBindValue / exec loop ran the first
    // round's values every time (review 2026-11-04).
    bool exec()
    {
        if (!prepared_)
            return false;
        active_ = false;
        stepped_ = false;
        stmt_.reset();
        for (const auto& b : binds_)
            apply_bind(b.first, b.second);
        next_pos_ = 1;
        if (select_)
        {
            // Stepped once now, as QSQLiteResult::exec() does (fetchNext): a statement that answers with rows
            // still runs -- a `PRAGMA journal_mode=WAL`, an INSERT ... RETURNING -- when no next() follows, and
            // one that fails says so here. next() hands that first row out.
            ahead_ = stmt_.step();
            if (!ahead_ && stmt_.failed())
            {
                err_ = SqlError(stmt_.error());
                return false;
            }
            err_     = SqlError();
            active_  = true;
            pending_ = true;
            return true;
        }
        const bool ok = stmt_.exec();
        if (!ok)
            err_ = SqlError(stmt_.error());
        else
        {
            err_      = SqlError();
            active_   = true;
            affected_ = db_.native() ? db_.native()->changes() : 0;
            insert_id_ = db_.native() ? db_.native()->last_insert_rowid() : 0;
        }
        return ok;
    }
    bool exec(const std::string& sql) { return prepare(sql) && exec(); }

    bool next()
    {
        if (!active_ || !select_)
            return false;
        bool more;
        if (pending_)
        {
            pending_ = false;
            more     = ahead_;
        }
        else
        {
            more = stmt_.step();
            if (!more && stmt_.failed())
                err_ = SqlError(stmt_.error());
        }
        stepped_ = more;   // past the last row is no record: isValid() and value() say so
        return more;
    }
    bool first()
    {
        if (!active_ || !select_)
            return false;
        stmt_.reset();
        pending_ = false;
        return next();
    }
    bool isActive() const { return active_; }
    bool isSelect() const { return select_; }
    bool isValid() const { return active_ && stepped_; }
    void finish()
    {
        stmt_.reset();
        active_ = stepped_ = pending_ = false;
    }
    void clear()
    {
        stmt_ = dil::sql::Statement();
        binds_.clear();
        next_pos_ = 1;
        prepared_ = active_ = stepped_ = select_ = pending_ = false;
    }

    Variant value(int i) const
    {
        if (!stepped_ || i < 0 || i >= stmt_.column_count())
            return Variant();
        switch (stmt_.type(i))
        {
        case dil::sql::Type::Integer: return Variant((long long)stmt_.int64(i));
        case dil::sql::Type::Real: return Variant(stmt_.real(i));
        case dil::sql::Type::Text:
        case dil::sql::Type::Blob: return Variant(stmt_.string(i));
        default: return Variant();
        }
    }
    Variant value(const std::string& name) const
    {
        for (int i = 0; i < stmt_.column_count(); ++i)
            if (name == stmt_.column_name(i))
                return value(i);
        return Variant();
    }
    int      numRowsAffected() const { return affected_; }
    Variant  lastInsertId() const { return Variant((long long)insert_id_); }
    SqlError lastError() const { return err_; }
    std::string lastQuery() const { return std::string(); }

private:
    // Kept for exec(), one value per placeholder (the last one given wins).
    void bind_at(int pos, const Variant& v)
    {
        if (!prepared_ || pos <= 0)
            return;
        for (auto& b : binds_)
            if (b.first == pos)
            {
                b.second = v;
                return;
            }
        binds_.emplace_back(pos, v);
    }
    void apply_bind(int pos, const Variant& v)
    {
        if (v.isNull())
            stmt_.bind_null(pos);
        else if (v.is_int())
            stmt_.bind_int(pos, v.toLongLong());
        else if (v.is_real())
            stmt_.bind_real(pos, v.toDouble());
        else if (v.is_bool())
            stmt_.bind_int(pos, v.toBool() ? 1 : 0);
        else
            stmt_.bind_text(pos, v.toString());
    }

    SqlDatabase         db_;
    dil::sql::Statement stmt_;
    SqlError            err_;
    bool                prepared_ = false, active_ = false, stepped_ = false, select_ = false;
    bool                pending_ = false;   // exec() stepped a SELECT once and next() has not taken it yet
    bool                ahead_   = false;   // ...and whether that step found a row
    int                 next_pos_ = 1;
    std::vector<std::pair<int, Variant>> binds_;
    int                 affected_ = 0;
    long long           insert_id_ = 0;
};

} // namespace dil_compat
