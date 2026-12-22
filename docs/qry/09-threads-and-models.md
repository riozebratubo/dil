# 9. Threads, workers and models

## Who owns the connection: `connection:`

A `Database` block chooses one of two arrangements.

### `connection: app` (the default): the app hands one in

The app opens a `dil::sql::Database` and passes it to every `run(db)`. The connection
belongs to the app, which keeps it to one thread, as SQLite expects.

```cpp
dil::sql::Database db;
db.open(path);
qry::deck::migrate(db);
qry::Settings::SaveSetting().set_name("theme").set_value("dark").run(db);
```

### `connection: per_thread`: the layer owns them

```qry
Database {
    id: notes
    connection: per_thread
    Migration { ... }
}
```

The app tells the layer where the file is, once. After that, every thread that runs a
query gets a connection of its own, opened on its first use and closed when the thread
ends. A connection is never shared between threads.

```cpp
auto opened = qry::notes::open((dir + "/notes.db").c_str());   // options are optional
if (!opened.success) log(opened.summary());
qry::notes::migrate();                                          // on this thread's connection; never automatic

auto n = qry::Notes::CountNotes().run();                        // no db argument
dil::sql::Database* c = qry::notes::connection();               // this thread's, or null
qry::notes::close();
```

`open()` reports whatever is wrong with the path immediately, and does not migrate.
Calling it again re-points every thread (each one notices on its next use). `close()`
forgets the file and closes this thread's connection. Other threads close theirs the next
time they look, or when they end.

A **`Query` element in a `.dil` needs a connection it can reach without being given
one**: a `per_thread` Database, or an app connection handed in (below).

### Handing the app's connection in: `use()`

A Database with no `connection:` can still serve `Query` elements, if the app hands its
connection over once:

```cpp
db.open(path);
qry::deck::use(db);          // Query elements of this Database run on it
...
qry::deck::unuse();          // before closing it
db.close();
```

`qry::deck::handed()` returns what was handed in. A `Query` run while nothing is handed
in fails with `NotOpen`. Its work still goes to the file's worker (below), which opens its
own connection to the same file.

## `run_async()`: the database worker

```cpp
qry::Notes::CountNotes().run_async(db, [](const qry::Notes::CountNotes::Result& r) {
    if (r.success && r.scalar) show(*r.scalar);
});
```

- There is **one worker thread per database file**, with a FIFO queue. Queries on one
  file run in the order they were asked for, and never find the app's own writer holding a
  lock.
- The worker has **its own connection** to the same file, with the same options
  (`db.path()`, `db.options()`). The app's `Database` is never touched from another thread.
- `done` is called **on the frame thread**, from the frame-task hook that the first
  `run_async` installs. A program with no frame calls `dil::sql::qry::pump()` in a loop.
- A worker idles out after 5 s (its thread and connection end, and the next job starts
  another). `set_worker_idle_ms(ms)` changes that.
- **An in-memory database can't be run this way.** Every connection to `:memory:` is a
  separate, empty database. `run_async` on one is delivered as `Failure::NotOpen`. Tests
  use a temporary file.
- Generated writes take their rows **by value** for `run_async`. The new key arrives in
  the result's `last_rowid`.
- For a `per_thread` Database there are also `run_async(done)` and
  `run_async(row, done)` with no `db`.

Forms by block: `run_async(db, done)`, `run_async(db, row, done)`,
`run_async(db, rows, done)`. `done` may be null, which runs the query and discards the
answer.

### `Handle` and cancelling

`run_async` returns a `dil::sql::qry::Handle`:

```cpp
auto h = q.run_async(db, done);
h.active();     // submitted, and not yet delivered or cancelled
h.cancel();     // idempotent
```

`cancel()` drops the answer (`done` is not called, `into model` is not touched). If the
statement is running, it is **interrupted** (`sqlite3_interrupt`). An interrupted
transaction is rolled back. A statement that had already finished is not undone, so a
cancelled write may or may not have happened. On Android's own engine only a read is
stopped where it is: a write runs to its end, and its answer is dropped all the same.

`dil::sql::qry::in_flight()` counts jobs neither delivered nor cancelled.

### Replacing the file under a worker

Before replacing or deleting a database file that `run_async` queries use (restoring a
backup, say), call `dil::sql::qry::release_connections(path)`. Otherwise a worker keeps
reading the file that was there. A `per_thread` Database's `close()` does it for its own
file.

## `into model`: rows into a view's model

```qry
Recent {
    kind: select
    order: "id DESC"
    limit: 20
    into model "app::recent_posts()" key "id"
}
```

- `into model "expr"` names, as a C++ expression, a `dil::VecModel` of the query's row
  type. Any model with `count()`, `row(i)`, `set(i, row)`, `insert(at, row)`,
  `remove(at, n)` and `move(from, to)` works too. A `ListView` built from that model shows
  the rows.
- **With `key "member"`** the rows are **merged** by that member, in the answer's order.
  A row that is still there keeps its delegate (and is rewritten through `set()`), new rows
  are inserted, and rows that are gone are removed. **Without a key**, every row is
  replaced.
- It merges on **every** run. A blocking `run()` merges at once, on the calling thread.
  `run_async()` reads on the worker and merges on the frame thread. Either way
  `Result.rows` is left empty and `row_count` says how many rows went in. A failed run
  leaves the model as it was.
- `run_raw()` skips the merge and leaves the rows in the result. `static land(Result&)`
  does the merge for a result you hold.
- It needs rows of a list. It is an error on `returns: one`, a scalar, `exists` or a
  write. `key` must name a member of the row.
- It works with an instance (`SameOwner` in `tests/qry-core/qry_g2.qry`) and travels
  through `use`.

The merge functions are `dil::net::req`'s `merge_model` / `fill_model` (header-only),
the same ones `.req`'s `into model` uses.
