// dil::sql. See dil_sql.h.
//
// Two backends share this file. What does not touch the engine -- the file
// check, the transaction pairing, user_version, moving a handle -- is here for
// both. The rest is the bundled SQLite's, in the #if !DIL_SQL_SYSTEM part below;
// on Android's own engine dil_sql_system.cpp has it instead.
#include "dil/sql/dil_sql.h"

#include "dil/runtime/dil_local_path.h"

#if !DIL_SQL_SYSTEM
#include "sqlite3.h"
#endif

#include <stdio.h>
#include <string.h>

#include <utility>

namespace dil {
namespace sql {

bool is_sqlite_file(const char* path)
{
    if (!path)
        return false;
    FILE* f = open_local(path, "rb");   // UTF-8, as sqlite3_open_v2() takes it
    if (!f)
        return false;
    unsigned char header[16];
    const size_t n = fread(header, 1, sizeof(header), f);
    fclose(f);
    if (n != sizeof(header))
        return false;
    return memcmp(header, "SQLite format 3", 15) == 0 && header[15] == '\0';
}

// ---- Database: either engine ---------------------------------------------------

// Whether `dest` names the database at `db_path` or one of the files beside it
// that hold its pages (-journal, -wal, -shm), as spelled -- on Windows with
// either slash and in any case. A backup_to() there would delete what it was
// to copy.
bool same_file_as(const std::string& dest, const std::string& db_path)
{
    if (dest.empty() || db_path.empty() || db_path == ":memory:")
        return false;
    auto norm = [](std::string s) {
#ifdef _WIN32
        for (char& c : s)
            c = c == '\\' ? '/' : (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
#endif
        return s;
    };
    const std::string d = norm(dest);
    for (const char* tail : { "", "-journal", "-wal", "-shm" })
        if (d == norm(db_path + tail))
            return true;
    return false;
}

void Database::take(Database& o)
{
    db_ = o.db_;
    path_ = std::move(o.path_);
    options_ = o.options_;
    error_ = std::move(o.error_);
    code_ = o.code_;
    depth_ = o.depth_;
    extra_ = o.extra_;
    extra_free_ = o.extra_free_;
    o.db_ = nullptr;
    o.code_ = 0;
    o.depth_ = 0;
    o.extra_ = nullptr;
    o.extra_free_ = nullptr;
}

void Database::set_extra(void* data, void (*release)(void*))
{
    if (extra_ && extra_free_)
        extra_free_(extra_);
    extra_ = data;
    extra_free_ = release;
}

int64_t Database::user_version()
{
    Statement st = prepare("PRAGMA user_version");
    return st.ok() && st.step() ? st.int64(0) : 0;
}

bool Database::set_user_version(int64_t version)
{
    // PRAGMA takes no bound parameters; the number is formatted in.
    return exec("PRAGMA user_version=" + std::to_string(version));
}

bool Database::begin()
{
    if (!db_)
    {
        code_ = code::misuse;
        error_ = "the database is not open";
        return false;
    }
    if (!in_transaction())
    {
        // Whatever savepoints were counted are gone with the transaction that
        // held them -- SQLite rolls one back by itself on some errors (a full
        // disk, I/O), or a ROLLBACK was exec()'d. Counted on, the commit()
        // for this BEGIN was a RELEASE of a savepoint that does not exist, and
        // the transaction stayed open, holding the write lock.
        depth_ = 0;
        return exec("BEGIN IMMEDIATE");
    }
    if (!exec("SAVEPOINT dil_sp" + std::to_string(depth_ + 1)))
        return false;
    ++depth_;
    return true;
}

bool Database::commit()
{
    if (depth_ > 0 && !in_transaction())
        depth_ = 0;   // see begin(): nothing of it is left to release
    if (depth_ > 0)
    {
        if (!exec("RELEASE dil_sp" + std::to_string(depth_)))
            return false;
        --depth_;
        return true;
    }
    return exec("COMMIT");
}

bool Database::rollback()
{
    if (depth_ > 0 && !in_transaction())
        depth_ = 0;
    if (depth_ > 0)
    {
        const std::string n = std::to_string(depth_);
        --depth_;
        return exec("ROLLBACK TO dil_sp" + n) && exec("RELEASE dil_sp" + n);
    }
    return exec("ROLLBACK");
}

// ---- Transaction -------------------------------------------------------------

bool Transaction::commit()
{
    if (!open_)
        return false;
    open_ = false;
    if (db_->commit())
        return true;
    // A COMMIT that failed (a busy database, say) leaves the transaction open.
    // Ending it is the point of this class; the commit's error is what is kept.
    const std::string message = db_->error_;
    const int code = db_->code_;
    db_->rollback();
    db_->error_ = message;
    db_->code_ = code;
    return false;
}

void Transaction::rollback()
{
    if (open_)
    {
        open_ = false;
        db_->rollback();
    }
}

// ---- Statement: either engine ------------------------------------------------

void Statement::take(Statement& o)
{
    stmt_ = o.stmt_;
    error_ = std::move(o.error_);
    code_ = o.code_;
    failed_ = o.failed_;
    o.stmt_ = nullptr;
    o.code_ = 0;
    o.failed_ = false;
}

bool Statement::exec()
{
    while (step())
    {
    }
    return !failed_;
}

#if !DIL_SQL_SYSTEM

// ---- The bundled engine --------------------------------------------------------

const char* version()
{
    return sqlite3_libversion();
}

bool Database::fail_from_db()
{
    code_ = db_ ? sqlite3_extended_errcode(db_) : SQLITE_MISUSE;
    error_ = db_ ? sqlite3_errmsg(db_) : "the database is not open";
    // The extended code has the primary one in its low byte; that is the one
    // the header promises.
    code_ &= 0xFF;
    return false;
}

bool Database::open(const char* path, const Options& options)
{
    close();
    error_.clear();
    code_ = 0;
    path_ = path ? path : "";
    options_ = options;

    int flags = SQLITE_OPEN_FULLMUTEX;
    if (options.read_only)
        flags |= SQLITE_OPEN_READONLY;
    else
        flags |= SQLITE_OPEN_READWRITE | (options.create ? SQLITE_OPEN_CREATE : 0);

    sqlite3* db = nullptr;
    const int rc = sqlite3_open_v2(path, &db, flags, nullptr);
    if (rc != SQLITE_OK)
    {
        db_ = db;                       // it has the message; close() lets go of it
        fail_from_db();
        if (db_)
        {
            sqlite3_close_v2(db_);
            db_ = nullptr;
        }
        return false;
    }
    db_ = db;
    sqlite3_extended_result_codes(db_, 1);
    sqlite3_busy_timeout(db_, options.busy_timeout_ms);

    const bool memory = path == nullptr || path[0] == '\0' || strcmp(path, ":memory:") == 0 ||
                        strncmp(path, "file::memory:", 13) == 0;
    bool ok = true;
    if (options.wal && !options.read_only && !memory)
    {
        // Answers with the mode it ended up in ("wal", or the old one if the
        // file system cannot do WAL); neither is an error, so only a failure
        // to run the statement is looked at.
        Statement mode = prepare("PRAGMA journal_mode=WAL");
        ok = mode.ok() && (mode.step() || !mode.failed());
    }
    if (ok && options.synchronous_normal && !options.read_only)
        ok = exec("PRAGMA synchronous=NORMAL");
    if (ok && options.foreign_keys)
        ok = exec("PRAGMA foreign_keys=ON");
    if (!ok)
    {
        const std::string message = error_;
        const int code = code_;
        close();
        error_ = message;
        code_ = code;
        return false;
    }
    error_.clear();
    code_ = 0;
    return true;
}

void Database::close()
{
    // Before the connection goes: what a layer above kept on it (prepared
    // statements) has to be finalized while there is a connection to finalize on.
    set_extra(nullptr, nullptr);
    if (db_)
    {
        // The v2 close waits for statements that are still alive rather than
        // failing, so a Statement outliving its Database is not a crash.
        sqlite3_close_v2(db_);
        db_ = nullptr;
    }
    depth_ = 0;
}

bool Database::exec(const char* sql)
{
    if (!db_)
    {
        code_ = SQLITE_MISUSE;
        error_ = "the database is not open";
        return false;
    }
    char* message = nullptr;
    const int rc = sqlite3_exec(db_, sql, nullptr, nullptr, &message);
    if (rc != SQLITE_OK)
    {
        code_ = rc & 0xFF;
        error_ = message ? message : sqlite3_errmsg(db_);
        sqlite3_free(message);
        return false;
    }
    error_.clear();
    code_ = 0;
    return true;
}

Statement Database::prepare(std::string_view sql)
{
    Statement st;
    if (!db_)
    {
        code_ = SQLITE_MISUSE;
        error_ = "the database is not open";
        st.error_ = error_;
        st.code_ = code_;
        st.failed_ = true;
        return st;
    }
    sqlite3_stmt* stmt = nullptr;
    const int rc = sqlite3_prepare_v2(db_, sql.data(), static_cast<int>(sql.size()), &stmt, nullptr);
    if (rc != SQLITE_OK)
    {
        fail_from_db();
        st.error_ = error_;
        st.code_ = code_;
        st.failed_ = true;
        return st;
    }
    if (!stmt)
    {
        error_ = "there is no statement to prepare (only a comment or white space)";
        code_ = SQLITE_MISUSE;
        st.error_ = error_;
        st.code_ = code_;
        st.failed_ = true;
        return st;
    }
    error_.clear();
    code_ = 0;
    st.stmt_ = stmt;
    return st;
}

int64_t Database::last_insert_rowid() const
{
    return db_ ? sqlite3_last_insert_rowid(db_) : 0;
}

int Database::changes() const
{
    return db_ ? sqlite3_changes(db_) : 0;
}

int64_t Database::total_changes() const
{
    return db_ ? sqlite3_total_changes(db_) : 0;
}

void Database::forget_last_insert_rowid()
{
    if (db_)
        sqlite3_set_last_insert_rowid(db_, 0);
}

void Database::interrupt()
{
    if (db_)
        sqlite3_interrupt(db_);
}

bool Database::in_transaction() const
{
    return db_ && !sqlite3_get_autocommit(db_);
}

bool Database::backup_to(const char* dest_path)
{
    if (!db_)
    {
        code_ = SQLITE_MISUSE;
        error_ = "the database is not open";
        return false;
    }
    // A fresh file, as the system engine's VACUUM INTO makes one, and none
    // left behind by a backup that failed (dil_sql.h): a lock that kept the
    // copy out left an empty database there, which reads as a backup of nothing.
    const std::string dest_name = dest_path ? dest_path : "";
    // The database's own file -- or its journal or log -- as the destination
    // was deleted by the line below before anything was copied: the live
    // database gone, and an empty one in its place (review 2026-11-04).
    if (same_file_as(dest_name, path_))
    {
        code_  = SQLITE_MISUSE;
        error_ = "backup_to(): the destination is the database's own file";
        return false;
    }
    remove_local(dest_name);
    auto give_up = [&](sqlite3* dest, int rc, const char* fallback) {
        code_ = rc & 0xFF;
        error_ = dest ? sqlite3_errmsg(dest) : fallback;
        if (dest)
            sqlite3_close_v2(dest);
        remove_local(dest_name);
        remove_local(dest_name + "-journal");
        return false;
    };

    sqlite3* dest = nullptr;
    const int open_rc = sqlite3_open_v2(
        dest_path, &dest, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (open_rc != SQLITE_OK)
        return give_up(dest, open_rc, "could not create the backup file");
    sqlite3_busy_timeout(dest, options_.busy_timeout_ms);

    sqlite3_backup* backup = sqlite3_backup_init(dest, "main", db_, "main");
    if (!backup)
        return give_up(dest, sqlite3_extended_errcode(dest), "could not start the backup");
    // -1: the whole database in one step. It holds db_'s read lock only for
    // that step, not for the open-to-finish span, so a concurrent writer on
    // this connection waits no longer than one copy takes. Anything but DONE
    // is a copy that did not finish, whatever finish() makes of it.
    const int step_rc = sqlite3_backup_step(backup, -1);
    const int rc = sqlite3_backup_finish(backup);
    if (step_rc != SQLITE_DONE || rc != SQLITE_OK)
    {
        const int why = rc != SQLITE_OK ? rc : step_rc;
        // The message of the connection that failed: a lock on the source
        // is db_'s to tell, the rest the destination's.
        const char* msg = sqlite3_errmsg(rc != SQLITE_OK ? dest : db_);
        const std::string message = msg && *msg && strcmp(msg, "not an error") != 0 ? msg : sqlite3_errstr(why);
        give_up(dest, why, "");
        error_ = message;
        return false;
    }
    sqlite3_close_v2(dest);
    error_.clear();
    code_ = 0;
    return true;
}

// ---- Statement ---------------------------------------------------------------

void Statement::finalize()
{
    if (stmt_)
    {
        sqlite3_finalize(stmt_);
        stmt_ = nullptr;
    }
}

// Records the outcome of a call; true when it was a success.
bool Statement::code(int rc)
{
    if (rc == SQLITE_OK || rc == SQLITE_ROW || rc == SQLITE_DONE)
        return true;
    failed_ = true;
    code_ = rc & 0xFF;
    error_ = stmt_ ? sqlite3_errmsg(sqlite3_db_handle(stmt_)) : "the statement did not compile";
    return false;
}

bool Statement::bind_null(int index)
{
    return stmt_ && code(sqlite3_bind_null(stmt_, index));
}

bool Statement::bind_int(int index, int64_t value)
{
    return stmt_ && code(sqlite3_bind_int64(stmt_, index, value));
}

bool Statement::bind_real(int index, double value)
{
    return stmt_ && code(sqlite3_bind_double(stmt_, index, value));
}

bool Statement::bind_text(int index, std::string_view value)
{
    // A view can be empty with a null pointer; SQLite would read that as NULL.
    // The 64-bit length: an int one past 2 GB went negative, which SQLite
    // reads as "up to the first NUL" -- past the end of a view that has none
    // (review 2026-11-04h). Too long for the engine is SQLITE_TOOBIG, an error.
    return stmt_ && code(sqlite3_bind_text64(stmt_, index, value.data() ? value.data() : "",
                                             static_cast<sqlite3_uint64>(value.size()), SQLITE_TRANSIENT,
                                             SQLITE_UTF8));
}

bool Statement::bind_blob(int index, const void* data, size_t size)
{
    if (!stmt_)
        return false;
    if (!data)
        return code(sqlite3_bind_zeroblob(stmt_, index, 0));
    return code(sqlite3_bind_blob64(stmt_, index, data, size, SQLITE_TRANSIENT));
}

int Statement::index_of(const char* name) const
{
    return stmt_ && name ? sqlite3_bind_parameter_index(stmt_, name) : 0;
}

int Statement::parameter_count() const
{
    return stmt_ ? sqlite3_bind_parameter_count(stmt_) : 0;
}

void Statement::clear_bindings()
{
    if (stmt_)
        sqlite3_clear_bindings(stmt_);
}

bool Statement::step()
{
    if (!stmt_)
    {
        failed_ = true;
        return false;
    }
    failed_ = false;
    error_.clear();
    code_ = 0;
    const int rc = sqlite3_step(stmt_);
    if (rc == SQLITE_ROW)
        return true;
    if (rc != SQLITE_DONE)
        code(rc);
    return false;
}

bool Statement::reset()
{
    if (!stmt_)
        return false;
    // reset repeats the error of the step that failed; that one was already reported.
    sqlite3_reset(stmt_);
    failed_ = false;
    error_.clear();
    code_ = 0;
    return true;
}

int Statement::column_count() const
{
    return stmt_ ? sqlite3_column_count(stmt_) : 0;
}

const char* Statement::column_name(int column) const
{
    const char* n = stmt_ ? sqlite3_column_name(stmt_, column) : nullptr;
    return n ? n : "";
}

Type Statement::type(int column) const
{
    if (!stmt_)
        return Type::Null;
    switch (sqlite3_column_type(stmt_, column))
    {
    case SQLITE_INTEGER: return Type::Integer;
    case SQLITE_FLOAT:   return Type::Real;
    case SQLITE_TEXT:    return Type::Text;
    case SQLITE_BLOB:    return Type::Blob;
    default:             return Type::Null;
    }
}

int64_t Statement::int64(int column) const
{
    return stmt_ ? sqlite3_column_int64(stmt_, column) : 0;
}

double Statement::real(int column) const
{
    return stmt_ ? sqlite3_column_double(stmt_, column) : 0.0;
}

std::string_view Statement::text(int column) const
{
    if (!stmt_)
        return {};
    // In this order: text first, then its length (the other way round can
    // convert the value and leave the length of the old form).
    const unsigned char* p = sqlite3_column_text(stmt_, column);
    const int n = sqlite3_column_bytes(stmt_, column);
    return p ? std::string_view(reinterpret_cast<const char*>(p), static_cast<size_t>(n)) : std::string_view();
}

std::string_view Statement::blob(int column) const
{
    if (!stmt_)
        return {};
    const void* p = sqlite3_column_blob(stmt_, column);
    const int n = sqlite3_column_bytes(stmt_, column);
    return p ? std::string_view(static_cast<const char*>(p), static_cast<size_t>(n)) : std::string_view();
}

#endif // !DIL_SQL_SYSTEM

} // namespace sql
} // namespace dil
