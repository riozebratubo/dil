# 8. The C++ API

For `x.qry`, dilc writes `x.qry.h` and `x.qry.cpp`. The `.cpp` is compiled into the app.
Include the header where queries are run:

```cpp
#include "notes.qry.h"
```

The generated code is written against `dil/sql/dil_sql_qry.h` (namespace
`dil::sql::qry`). It is built `-fno-exceptions`: **nothing throws**. Every way a run can
go wrong is a `Failure` on the outcome.

## What the header declares

```cpp
namespace qry {                                   // or the app's QUERY_NAMESPACE

enum class Order { ASC, DESC };                   // each `enum`, with name_of() and from_name()

namespace notes {                                 // each Database, by its id
    const dil::sql::qry::DatabaseDesc& desc();
    dil::sql::qry::Outcome     migrate(dil::sql::Database& db);
    dil::sql::qry::CheckResult check_schema(dil::sql::Database& db);
    void use(dil::sql::Database& db);  void unuse();  dil::sql::Database* handed();
    // connection: per_thread adds home(), open(), close(), connection(), migrate(), check_schema()
}

namespace Notes {                                 // each group
    class AddNote { ... };                        // each query block
    class Newest  { ... };
}

class TopLevelQuery { ... };                      // a block outside any group
}
```

## A query's class

```cpp
class Newest
{
public:
    static const char* id();                      // "newest": the registry key
    static const dil::sql::qry::QueryDesc& desc();

    using Row = ...;                              // the entity itself (`using Row = app::Note;`),
                                                  // or the struct dilc wrote (rows only)
    struct Result : dil::sql::qry::Outcome        // or `using Result = Outcome;`
    {
        std::optional<Row> row;                   // returns: one
    };

    Newest& set_minStars(int64_t v);              // one chainable setter per property

    Result run(dil::sql::Database& db) const;     // blocking, on the calling thread
    dil::sql::qry::Handle run_async(dil::sql::Database& db, Done done = nullptr) const;
    // ...
};
```

**Setters.** `set_<property>(value)` per property, returning the object, so calls chain:
`qry::Notes::AddNote().set_title("x").set_stars(2).run(db)`. Types are as chapter
[4](04-properties-and-require.md) lists. An optional property is unset until its setter
is called.

**`run()` forms.** What `run` takes depends on the block:

| Block | `run` |
|---|---|
| properties only | `run(db)` |
| `instance:` on an insert or upsert | `run(db, Entity& row)`: the new key goes back into `row` |
| `instance:` on an update, delete or select | `run(db, const Entity& row)` |
| `instances:` | `run(db, std::vector<Entity>& rows)` (insert/upsert) or `const` (update/delete) |
| `instances:` of a `boxed` entity | `run(db, std::vector<std::unique_ptr<Entity>>& rows)`, or `const` |
| `connection: per_thread` Database | also `run()` / `run(row)` with no `db`: this thread's connection |
| `into model` | also `run_raw(db, ...)` (rows left in the result) and `static land(Result&)` |

Every class also has `run_async(...)` (chapter [9](09-threads-and-models.md)) and a static
`run_text(db, Fields)` that the registry calls.

**Result payloads**, by `returns:` (chapter [6](06-results-and-mapping.md)):

| `returns:` | Member |
|---|---|
| `list` | `std::vector<Row> rows` |
| `one` | `std::optional<Row> row` |
| `list` with a `boxed` entity | `std::vector<std::unique_ptr<Row>> rows` |
| `one` with a `boxed` entity | `std::unique_ptr<Row> row` (null for no row) |
| `exists` | `bool exists` |
| `scalar int\|real\|string\|bool` | `std::optional<int64_t\|double\|std::string\|bool> scalar` |
| `list T`, `list T?` | `std::vector<T> values`, `std::vector<std::optional<T>> values` |
| `map K -> V`, `map K -> V?` | `std::map<K, V> values`, `std::map<K, std::optional<V>> values` |
| `changes`, `none`, or a write | the plain `Outcome` |

A `boxed` Result can't be copied, only moved: take the rows with
`std::move(r.rows)`. Its `run_async()` hands `done` a `Result&` (not `const`), so the
callback can move the rows out on the frame thread; and `instances:` given to
`run_async()` are moved in (`std::move(rows)`) rather than copied:

```cpp
qry::Profiles::ListProfiles().run_async(db, [this](auto& r) {
    profiles_ = std::move(r.rows);       // ownership taken on the frame thread
});
```

## `Outcome`

```cpp
struct Outcome
{
    bool        success;
    Failure     failure;        // Failure::None on success
    int         sqlite_code;    // SQLite's primary result code when it refused, else 0
    std::string message;        // names the clause, the property, or SQLite's own text
    int         changes;        // rows inserted, updated or deleted (migrate(): migrations run)
    int64_t     last_rowid;     // the new rowid of an INSERT; 0 when it inserted none
    int64_t     elapsed_us;
    int64_t     row_count;      // rows a list / one came back with, or that went into the model
    std::string summary() const;
};
```

`summary()` is one line for a log or a screen: `ok, 1 row, rowid 7, 412 us` or
`require: a note needs a title`. `dil::sql::qry::failure_name(f)` gives the short lower-case
name of a failure.

### `Failure`

| Value | When |
|---|---|
| `None` | it worked |
| `MissingField` | a required property was never set (before the connection is touched) |
| `Require` | a `require` line was false; `message` is its text |
| `UnknownField` | the registry was given a property the query doesn't have |
| `BadField` | ...or a string that isn't the property's type |
| `NoQuery` | the registry knows no query by that id |
| `Instance` | the registry was asked to run a query that takes an object |
| `NotOpen` | no connection: a closed `Database`, a `per_thread` one never opened, `:memory:` with `run_async`, a `Query` with nothing handed in |
| `Busy` | `SQLITE_BUSY` / `SQLITE_LOCKED` |
| `Constraint` | a UNIQUE, NOT NULL, FOREIGN KEY or CHECK constraint |
| `Sql` | anything else SQLite refuses (and an interrupted statement) |
| `BadColumn` | the statement returned a different number of columns than it was built for: a described table that drifted |
| `Migration` | a migration did not run, or cannot run here (inside a transaction) |
| `Schema` | `check_schema()` found differences |

The same values reach a `.dil` screen as the `QryFailure` enum (chapter
[10](10-query-element.md)).

## Transactions across queries

There is no declarative transaction block yet. Group queries with `dil::sql::Transaction`:

```cpp
dil::sql::Transaction tx(db);
if (tx.ok()
    && qry::Notes::AddNote().set_title("a").run(db).success
    && qry::Notes::AddNote().set_title("b").run(db).success)
    tx.commit();                 // otherwise the destructor rolls back
```

A batch (`instances:`) already runs in its own transaction, or in a savepoint inside
yours.

## The string-keyed registry

Every generated `.cpp` registers its queries at start-up, one pointer per block. A query
can then be run by its id, with its properties as text:

```cpp
namespace Q = dil::sql::qry;

Q::TextResult r = Q::run(db, "countOwner", { { "owner", "7" } });
if (r.success && r.has_text)
    use(r.text);                                 // the scalar, as text

Q::run("countOwner", params);                    // a per_thread Database: this thread's connection
Q::run_async(db, "countOwner", params, [](const Q::TextResult& r) { ... });   // on the worker
Q::run_async("countOwner", params, done);        // a per_thread Database's worker
const Q::QueryDesc* d = Q::find_query("countOwner");   // null when no .qry declared it
```

- `Fields` is `std::vector<std::pair<std::string, std::string>>`.
- Values are parsed by the property's type: an integer, a real, `true`/`false`, an enum's
  name. A list is its elements separated by commas, with a comma inside a string element
  written `\,`.
- Without the compiler's typing, `UnknownField` and `BadField` stand in for it. An
  unknown id is `NoQuery`, and a query that takes an object is `Instance`.
- `TextResult` adds `text` / `has_text` (a scalar result as text), and `exists`, to the
  `Outcome`, with `row_count` for rows. Rows, `list T` and `map K -> V` give the facts
  only: `row_count`, never the values.

`QueryDesc` (from `desc()` or `find_query`) describes a query as static data: `id`,
`name`, `group`, `database`, `file`, `line`, its `fields` (name, type, required, optional,
enum name), and whether it was `checked` at build time.
