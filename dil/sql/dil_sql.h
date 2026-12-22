// dil::sql -- SQLite, in a small C++ wrapper: a connection, prepared statements,
// transactions, and errors as values.
//
//     dil::sql::Database db;
//     if (!db.open(path)) { show(db.error()); return; }
//     db.exec("CREATE TABLE IF NOT EXISTS book(id INTEGER PRIMARY KEY, title TEXT NOT NULL)");
//
//     dil::sql::Statement put = db.prepare(
//         "INSERT INTO book(id, title) VALUES(?1, ?2) "
//         "ON CONFLICT(id) DO UPDATE SET title = excluded.title");
//     put.bind_int(1, 7);
//     put.bind_text(2, "Blindness");
//     put.exec();
//
//     dil::sql::Statement all = db.prepare("SELECT id, title FROM book WHERE id > :min");
//     all.bind_int(":min", 0);
//     while (all.step())
//         use(all.int64(0), all.text(1));
//     if (all.failed()) show(all.error());
//
// Nothing throws (the runtime is built -fno-exceptions): every call that can
// fail says so in what it returns, and error() says what was wrong in a
// sentence. A Statement that did not prepare is inert -- every call on it
// fails and reads give zeros -- so a chain of calls need only check at the end.
//
// The engine is SQLite (public domain), built size-first with what an app like
// this does not use compiled out: the amalgamation is fetched when the CMake
// configure first needs it (dil/sql/fetch_sqlite.cmake) and is linked only into
// an app that asks for it -- `dil_android_app(... SQL)` -- so an app that does
// not is exactly as large as it was. The wrapper is its own translation unit.
//
// Threads. The library is built thread-safe, and the way to use it is one
// connection per thread: open() from the thread that will use it. With the
// default write-ahead log a reader on one connection does not wait for a writer
// on another. A Database and its Statements are not to be shared between
// threads without the caller's own lock.
//
// Text is UTF-8 throughout. The views text() and blob() return point into
// SQLite's buffers: they stay valid until the next step(), reset() or read of
// the same column with another type, so copy what has to outlive that.
//
// Android's own SQLite. An Android app built
// `dil_app(... SQL SQLITE system)` links no SQLite at all: this same API runs on
// the phone's engine, through android.database.sqlite and JNI
// (dil_sql_system.cpp, DIL_SQL_SYSTEM=1). What differs there:
//   * the engine is whatever the phone ships -- 3.22 on Android 9, the oldest
//     such an app runs on -- so its SQL is held to 3.22 (dilc and the preview
//     check it against that);
//   * native() does not exist: there is no sqlite3* to hand out;
//   * busy_timeout_ms is applied with PRAGMA busy_timeout;
//   * interrupt() stops a statement that reads rows; one that writes runs to
//     its end;
//   * a row is read a window at a time, so stepping is cheap but the first
//     step of a query runs it in full.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <string_view>

// DIL_SQL_322: the SQL this build writes for itself (a .qry's generated upsert)
// is SQLite 3.22's -- Android 9's, the oldest engine an app built
// `SQLITE system` meets. On for such an app on the phone (which DIL_SQL_SYSTEM
// implies) and for its preview, which runs a bundled 3.22.0.
#if DIL_SQL_SYSTEM && !defined(DIL_SQL_322)
#define DIL_SQL_322 1
#endif

#if DIL_SQL_SYSTEM
namespace dil {
namespace sql {
struct SystemConn;   // dil_sql_system.cpp
struct SystemStmt;
} // namespace sql
} // namespace dil
#else
struct sqlite3;
struct sqlite3_stmt;
#endif

namespace dil {
namespace sql {

enum class Type : uint8_t { Null, Integer, Real, Text, Blob };

// SQLite's primary result codes that error_code() says, by SQLite's numbers --
// spelled here so that code above this wrapper needs no sqlite3.h (an app on
// Android's own engine has none).
namespace code {
constexpr int ok         = 0;
constexpr int error      = 1;
constexpr int internal   = 2;
constexpr int perm       = 3;
constexpr int abort      = 4;
constexpr int busy       = 5;
constexpr int locked     = 6;
constexpr int nomem      = 7;
constexpr int readonly   = 8;
constexpr int interrupt  = 9;
constexpr int ioerr      = 10;
constexpr int corrupt    = 11;
constexpr int full       = 13;
constexpr int cantopen   = 14;
constexpr int schema     = 17;
constexpr int toobig     = 18;
constexpr int constraint = 19;
constexpr int mismatch   = 20;
constexpr int misuse     = 21;
constexpr int range      = 25;
constexpr int notadb     = 26;
} // namespace code

struct Options
{
    bool read_only = false;             // open an existing file for reading only
    bool create = true;                 // create the file if it is not there
    bool wal = true;                    // journal_mode=WAL (not for :memory:, not read-only)
    bool synchronous_normal = true;     // synchronous=NORMAL, the right pairing with WAL
    bool foreign_keys = true;           // foreign_keys=ON, which SQLite leaves off
    int  busy_timeout_ms = 5000;        // how long a locked database is waited for
};

// The version of SQLite that was built in, "3.51.2".
const char* version();

// The 16-byte "SQLite format 3\0" header every SQLite file starts with,
// checked with nothing else opened -- cheap enough to run on a file before
// trusting it as a real database. False for anything shorter or with the
// wrong bytes; also catches a 0-byte file, which SQLite itself would happily
// open as a valid, empty database, and a file that is really some other
// app's, which a bare "did it open" check cannot tell from this app's own.
bool is_sqlite_file(const char* path);

class Statement;

class Database
{
public:
    Database() = default;
    ~Database() { close(); }
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    Database(Database&& o) noexcept { take(o); }
    Database& operator=(Database&& o) noexcept
    {
        if (this != &o)
        {
            close();
            take(o);
        }
        return *this;
    }

    // Opens (and, by default, creates) the database file at `path` (UTF-8), or
    // an in-memory one for ":memory:". False with error() on failure.
    bool open(const char* path, const Options& options = Options());

    // Closes the connection. Statements made from it should be gone first; one
    // that is not keeps the connection alive until it is destroyed.
    void close();

    bool is_open() const { return db_ != nullptr; }

    // What open() was last given, kept so that a layer above can open another
    // connection to the same file (dil::sql::qry's worker does). Empty before
    // any open().
    const std::string& path() const { return path_; }
    const Options&     options() const { return options_; }

    // What went wrong with the last call that failed, and SQLite's code for it
    // (SQLITE_BUSY is 5, SQLITE_CONSTRAINT 19, ...). Empty and 0 after success.
    const std::string& error() const { return error_; }
    int error_code() const { return code_; }

    // Runs one or more statements, given as text, and throws away any rows.
    bool exec(const char* sql);
    bool exec(const std::string& sql) { return exec(sql.c_str()); }

    // Compiles one statement. Check ok() on what comes back, or just carry on:
    // see the note at the top about a Statement that did not prepare.
    Statement prepare(std::string_view sql);

    // The rowid of the last INSERT on this connection, and how many rows the
    // last INSERT, UPDATE or DELETE changed.
    int64_t last_insert_rowid() const;
    int changes() const;
    // Every row changed since the connection opened, triggers' included --
    // compared before and after a statement, it says whether that statement
    // changed anything at all (changes() keeps the last one that did).
    int64_t total_changes() const;
    // last_insert_rowid() reads 0 from here until a statement inserts a row, so
    // what it says afterwards is never an older statement's rowid.
    void forget_last_insert_rowid();

    // Stops the statement running on this connection, from any thread; it fails
    // with code::interrupt. Nothing happens when none is running. (On Android's
    // own engine only a statement that reads rows can be stopped.)
    void interrupt();

    // PRAGMA user_version: an integer SQLite keeps in the file header and an
    // app keeps its schema version in. Set inside a transaction it is committed
    // with it, which is the point of using it for migrations.
    int64_t user_version();
    bool set_user_version(int64_t version);

    // Transactions. begin() starts one -- BEGIN IMMEDIATE, so a writer finds out
    // it cannot write now rather than half way -- or, inside one already, a
    // savepoint, so they nest. commit() and rollback() close the innermost.
    // Transaction below does the pairing for you.
    bool begin();
    bool commit();
    bool rollback();
    bool in_transaction() const;

#if !DIL_SQL_SYSTEM
    // SQLite's own handle, for anything this wrapper does not cover (with
    // sqlite3.h in hand). Null when closed. Not there on Android's own engine.
    sqlite3* native() const { return db_; }
#endif

    // One slot for a layer above this one to keep something on the connection,
    // released when the connection closes or the slot is set again (dil::sql::qry
    // keeps its prepared statements here). `release` is called with `data`.
    void  set_extra(void* data, void (*release)(void*));
    void* extra() const { return extra_; }

    // Copies the whole database to a fresh file at `dest_path`, through
    // SQLite's own online backup API (sqlite3_backup_*) rather than a raw
    // file copy -- correct regardless of journal mode, since it never reads a
    // WAL file's pages out from under a checkpoint the way copying the file
    // bytes directly could. `dest_path` ends up one ordinary (non-WAL) file,
    // openable on its own with no companion -wal/-shm. False with error() on
    // failure; a partial destination file is removed rather than left behind.
    bool backup_to(const char* dest_path);

private:
    friend class Statement;
    friend class Transaction;
#if DIL_SQL_SYSTEM
    friend int live_statements(const Database& db);
#endif
    bool fail_from_db();
    void take(Database& o);

#if DIL_SQL_SYSTEM
    SystemConn* db_ = nullptr;
#else
    sqlite3*    db_ = nullptr;
#endif
    std::string path_;
    Options     options_;
    std::string error_;
    int         code_ = 0;
    int         depth_ = 0;     // open savepoints below the outermost transaction
    void*       extra_ = nullptr;
    void      (*extra_free_)(void*) = nullptr;
};

// One compiled statement. Bind parameters, step through the rows, reset and go
// again.
class Statement
{
public:
    Statement() = default;
    ~Statement() { finalize(); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    Statement(Statement&& o) noexcept { take(o); }
    Statement& operator=(Statement&& o) noexcept
    {
        if (this != &o)
        {
            finalize();
            take(o);
        }
        return *this;
    }

    // Whether it compiled. An empty statement (nothing but a comment) does not.
    bool ok() const { return stmt_ != nullptr; }
    const std::string& error() const { return error_; }
    // SQLite's primary code for what error() says (code::constraint, ...); 0
    // when nothing failed.
    int error_code() const { return code_; }

    // ---- binding ----
    // Parameters are numbered from 1 in the order of `?` and `?NNN`, or named
    // `:name`, `@name` or `$name` -- and the name is given with its sigil.
    // Binding is by copy; a NULL is what an unbound parameter is.
    bool bind_null(int index);
    bool bind_int(int index, int64_t value);
    bool bind_real(int index, double value);
    bool bind_text(int index, std::string_view value);
    bool bind_blob(int index, const void* data, size_t size);
    bool bind_null(const char* name) { return bind_null(index_of(name)); }
    bool bind_int(const char* name, int64_t value) { return bind_int(index_of(name), value); }
    bool bind_real(const char* name, double value) { return bind_real(index_of(name), value); }
    bool bind_text(const char* name, std::string_view value) { return bind_text(index_of(name), value); }
    bool bind_blob(const char* name, const void* data, size_t size) { return bind_blob(index_of(name), data, size); }
    int  index_of(const char* name) const;      // 0 if the statement has no such parameter
    int  parameter_count() const;
    void clear_bindings();

    // ---- running ----
    // Steps to the next row: true when there is one to read, false when the
    // statement is done or failed -- failed() tells which. Stepping on after
    // that starts the statement over, as SQLite does; reset() is for when the
    // bindings are about to change or the statement is to be left idle (an
    // unfinished one holds its locks).
    bool step();
    bool failed() const { return failed_; }
    // Runs to the end and says whether it went well: for INSERT, UPDATE, DELETE.
    bool exec();
    // Back to before the first row, bindings kept.
    bool reset();

    // ---- reading the current row (columns from 0) ----
    int  column_count() const;
    const char* column_name(int column) const;
    Type type(int column) const;
    bool is_null(int column) const { return type(column) == Type::Null; }
    int64_t int64(int column) const;
    int     int32(int column) const { return static_cast<int>(int64(column)); }
    double  real(int column) const;
    std::string_view text(int column) const;
    std::string_view blob(int column) const;
    std::string string(int column) const { return std::string(text(column)); }

private:
    friend class Database;
    bool code(int rc);
    void finalize();
    void take(Statement& o);

#if DIL_SQL_SYSTEM
    SystemStmt*   stmt_ = nullptr;
#else
    sqlite3_stmt* stmt_ = nullptr;
#endif
    std::string   error_;
    int           code_ = 0;
    bool          failed_ = false;
};

#if DIL_SQL_SYSTEM
// The Statements made from `db` that are still alive -- what walking
// sqlite3_next_stmt() counts on the bundled engine, for a test of a cache
// above this one.
int live_statements(const Database& db);
#endif

// A transaction that ends by itself: rolled back unless commit() was reached.
//
//     dil::sql::Transaction t(db);
//     ... several statements ...
//     if (!t.ok() || !t.commit()) return false;
class Transaction
{
public:
    explicit Transaction(Database& db) : db_(&db), open_(db.begin()) {}
    ~Transaction() { rollback(); }
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;

    bool ok() const { return open_; }
    // Commits. If that fails the transaction is rolled back rather than left
    // open, and the error is the commit's.
    bool commit();
    void rollback();

private:
    Database* db_;
    bool      open_;
};

} // namespace sql
} // namespace dil
