# `.qry` quick reference

Every construct on one page. Chapter numbers point into [the full documentation](README.md).

## Two rules first

- **`{x}` binds a value** (`?N`, never spliced). **`{{ expr }}` writes text** into the SQL.
  In a `.dil` string, `{x}` writes text, so SQL is only ever written in a `.qry`. [5]
- **`force` turns errors into warnings; `unchecked` silences warnings.** [3, 5]

## File skeleton

```qry
native {                                         // C++ for the generated header [2]
#include "app/post.h"
}

enum Order { ASC, DESC }                         // Low = 1, Mid, ... [2]

Database {                                       // [3]
    id: library                                  // required
    connection: per_thread                       // or app (default) [9]
    source: "schema/app.db"                      // default source for described tables
    versions: table "dil_schema"                 // default: PRAGMA user_version
    Migration { version: 1; sql: "CREATE TABLE posts(id INTEGER PRIMARY KEY, text TEXT NOT NULL, user_id INTEGER)" }
    table users {                                // an existing table, described
        source: "schema/users.db"; force; unchecked
        column int id key
        column string bio null                   // types: int real string bool bytes
        column string created default            // attrs: key null default readonly
    }
    function rank(2)                             // or (*)
    collation natural_order
}

ByUser {                                         // a fragment: no query, used by others [2]
    property int userId
    require userId >= 1 "userId must be positive"
}

Posts {                                          // a group: namespace + defaults [2]
    table:    "posts"                            // a group may only say table / database / entity
    database: library
    entity:   native "app::Post"

    PostsOfUser { use ByUser; kind: select; where "user_id = {userId}" }
}
```

## Block lines [2]

| Line | |
|---|---|
| `id: name` | registry / `Query` id. Default: the name with its leading acronym lower-cased (`GetPosts` → `getPosts`, `URLCache` → `urlCache`). Unique app-wide |
| `database: id` | which Database. Needed only when there are several |
| `table: "name"` | for `{{table}}` and generated statements |
| `query: "SQL"` | hand-written SQL [5] |
| `kind: select\|insert\|update\|upsert\|delete` | dilc writes the SQL [7]. Not with `query:` |
| `returns: ...` | the result shape [6] |
| `entity: native "app::T"` | the app's class for rows / instances [6] |
| `use Block` / `use Group.Block` | take another block's lines. Precedence: group < each use, in order < own lines; max depth 8 |
| `property ...`, `require ...`, `map ...` | repeatable [4, 6] |
| `where`, `set`, `order:`, `limit:`, `offset:`, `instance(s):`, `returning`, `conflict:` | generated statements only [7] |
| `into model "expr" [key "member"]` | rows into a model [9] |
| `unchecked` | skip the build-time prepare and silence its warning [5] |

## Properties [4]

```qry
property int          userId                    // required -> MissingField when unset
property int          count: 100                // default
property int          tag: null                 // optional: unset binds NULL
property real         price: 0.5
property bool         done: false
property string       search: ""
property Order        order: Order.ASC
property list<int>    ids                       // also list<real>, list<string>; default [1, 2]
```

C++: `set_<name>(v)`, chainable. Not property names: `and or not true false null table`.

## Expressions (`require`, `when`, `{{ }}`) [4]

`12 -3 0.5 "s" 's' true false null` · `prop` · `table` · `Enum.Value` · `prop.length` ·
`row.member` · `! not -` · `* / %` · `+ -` (`+` joins strings) ·
`== != < <= > >=` (no chains) · `&& and` · `|| or` · `c ? a : b` · `( )`

- An optional property alone means "is set" (an optional `bool` is its value).
- `null` is only compared with `==` / `!=`, and only against a property or member.
- `require <cond> "<message>"`: checked in order, before touching the connection →
  `Failure::Require`.

## SQL templates [5]

| Write | Means |
|---|---|
| `{x}` | bind property `x` |
| `{x:int}` / `{x:text}` | bind as int / as text. Needed for an enum whose column dilc can't tell |
| `{row.member}` | bind an instance member |
| `IN ({ids})` | one mark per list element. `IN ()` for an empty list (no row) |
| `{{table}}` | the `table:` text |
| `{{order}}` | an enum property's value name |
| `{{ c ? 'AND a = {a}' : '' }}` | a conditional fragment. Its binds count only when taken |
| `{{ c ? \"x = 'done'\" : '' }}` | a fragment holding SQL quotes (or `'x = \'done\''`) |
| `\{` `\}` | literal braces |

- Checkable holes (literals, enums, `table`, `? :` / `+` of those): **every combination
  is prepared**, at most **64**.
- A string or int property in a hole is free text: unchecked, with a warning. Write
  `unchecked` to accept it.
- Unchecked queries map rows **by name at run time** and use an LRU cache (32). Checked
  queries' statements are pinned.

## Results [6]

| `returns:` | C++ member |
|---|---|
| `list` | `std::vector<Row> rows` |
| `one` | `std::optional<Row> row` |
| `exists` | `bool exists` |
| `scalar int\|real\|string\|bool` | `std::optional<T> scalar` (empty for no row / NULL) |
| `list T` / `list T?` | `std::vector<T> values`: column 1 of each row (`T?`: optional) |
| `map K -> V` / `map K -> V?` | `std::map<K, V> values`: column 1 -> column 2, last duplicate wins |
| `changes`, `none` | the plain `Outcome` |

`T K V` are `int real string bool bytes`; a NULL is the zero (or empty for `?`). `list T`
and `map` are C++ only: no entity, `map` line or `into model`; a `Query` has no
`result.values`.

Defaults: a generated select gives `list`. A `query:` with its own `entity:` gives
`list`. A `query:` with no entity gives nothing, so a hand-written SELECT says `returns:`.

**`Row` is the row type itself, not a wrapper.** It is an alias inside the query's
class. With `entity: native "app::T"` it is `using Row = app::T;`, so `rows` is
`std::vector<app::T>`. With no entity, it is the struct dilc writes
(`qry::Group::Query::Row`). The one name serves both cases, and rows come in a
`std::vector`, as in `.req`.

**Row type**: `entity: native "app::T"`, or a struct `Row` dilc writes from the columns.
The app's class is filled through `set_x()`, else `setX()` (`user_id` → `setUserId`),
else the public field `x`; a write reads `x()`, else the lowerCamel `userId()`, else
`isX()` / `getX()`, else the field. Two setters (or two getters) for one member is a C++
error. `entity: native "app::T" boxed`: `rows` is `std::vector<std::unique_ptr<T>>`,
`row` a `std::unique_ptr<T>` (null for none), `instances:` a vector of them; not with
`into model`. Nullable columns become `std::optional`, and
every column of a LEFT/RIGHT/FULL JOIN is optional. Name an expression's type with
`AS "n:int"` (`int real string bool bytes`, `?` = may be NULL).

## `map` [6]

```qry
map natural                          // the default when there is no map line
map natural camel                    // user_id -> userId (instead of the exact name)
map title -> heading
map user_id -> owner on null -1      // both ways: owner == -1 is written as NULL
map tags -> tags via "app::TagsCodec"   // static from_db(In) / to_db(Member)
map "odd name" -> member
map { a -> x; b -> y }
```

The later line wins for a member. **Set order**: everything `natural` pairs, by column,
then the explicit lines as written (so a setter that resets another member goes first).
With explicit lines and no `natural`, only those lines apply. Enums read from an integer or a name (`from_name`), and
are written as an int (INTEGER column) or a name (TEXT column).

## Generated statements [7]

```qry
All      { kind: select }                                       // every column, by name
Find     { kind: select; property int id; where "id = {id}"; returns: one }    // + LIMIT 1
Page     { kind: select; property int o: null; property int n: 20; property int skip: 0
           where "owner = {o}" when o; order: "id DESC"; limit: n; offset: skip }
Add      { kind: insert; instance: post }                       // run(db, post); key written back
AddAll   { kind: insert; instances: posts }                     // one transaction, all or nothing
Save     { kind: upsert; instance: post; conflict: "slug" }     // default target: the key
Rename   { kind: update; property int id; property string text; set "text = {text}"; where "id = {id}" }
Touch    { kind: update; instance: post; set "seen = 1" }       // instance + no where: key finds row
Drop     { kind: delete; instance: post }                       // WHERE key
Trim     { kind: delete; instances: posts as p; where "owner = {p.owner}"; order: "id"; limit: 1 }
Wipe     { kind: delete; where all }                            // required for "every row"
AddBack  { kind: insert; instance: post; returning "id, created"; returns: one }  // not on SQLite 3.22
```

- **Fragment statement** (every select, and an update/delete with `set`/`where`/
  `where all`/`limit:`/`order:`): an ordinary template. `limit:` on update/delete becomes
  `rowid IN (SELECT rowid ... LIMIT ?)`.
- **Column statement** (insert, upsert, a bare update/delete): written at run time from
  the paired members. A `default` column or the rowid key is left out while its member
  holds its default. Update: key → WHERE, the rest → SET. Delete: the key.
- Warns when an insert leaves out a NOT NULL column with no default.

## C++ [8, 9]

```cpp
#include "app.qry.h"

dil::sql::Database db;  db.open(path);
qry::library::migrate(db);                 // FK-safe, versioned; changes = migrations run
qry::library::check_schema(db);            // described tables vs the real file

auto r = qry::Posts::Find().set_id(7).run(db);
if (!r.success) log(r.summary());          // "require: ...", "constraint: ...", ...
else if (r.row) use(*r.row);

qry::Posts::Add().run(db, post);           // post.id now holds the new rowid
auto h = qry::Posts::All().run_async(db, [](const qry::Posts::All::Result& r) { ... });
h.cancel();

auto boxed = qry::Profiles::List().run(db);  // entity ... boxed
ProfileList list = std::move(boxed.rows);  // std::vector<std::unique_ptr<Profile>>
qry::Profiles::List().run_async(db, [&](auto& r) { list = std::move(r.rows); });   // Result&

auto s = qry::Settings::All().run(db);      // returns: map string -> string
use(s.values["theme"]);

// connection: per_thread
qry::library::open(path);  qry::library::migrate();  qry::Posts::All().run();

// hand the app's connection to .dil Query elements
qry::library::use(db);  /* ... */  qry::library::unuse();

// by id, untyped
dil::sql::qry::run(db, "find", { { "id", "7" } });
dil::sql::qry::run_async(db, "find", params, done);
```

**Outcome**: `success failure sqlite_code message changes last_rowid elapsed_us row_count summary()`.

**Failure**: `None MissingField Require UnknownField BadField NoQuery Instance NotOpen
Busy Constraint Sql BadColumn Migration Schema`.

Workers: one per database file, with its own connection. `done` runs on the frame thread.
`:memory:` → `NotOpen`. Use `release_connections(path)` before replacing a file.

## `.dil` `Query` element [10]

```dil
Query {
    id: save
    query: "saveSetting"                  // the block's id
    name: "theme"                         // its properties
    onFinished: { status = "saved {changes} row(s)" }
    onFailed:   { status = "{failure}: {message}" }
}
Button { onClicked: { save.run() } }      // run(), cancel()
```

Polled: `busy success failure(QryFailure) code message changes lastRowid rowCount
elapsed`. In handlers: `result.value`, `result.found`, `result.exists`, and
`result.<member>` (a `returns: one` row of a struct dilc wrote); no `result.values` for a
`list T` / `map K -> V` query (read `rowCount`). The query needs a
`per_thread` Database or a handed-in connection, and can't take an instance.

## Build and tools [11, 12]

```cmake
dil_app(... QUERIES ${CMAKE_CURRENT_SOURCE_DIR}/app.qry [QUERY_NAMESPACE qry] [SQL SQLITE system])
```

`dilc x.qry -o out [--with y.qry] [--sqlite android]` · `dilc --dump-qry x.qry` (the
resolved blocks, every checked form, bind types, column reads) · `dilc --check x.qry` ·
`dilc --format --write x.qry`.

**SQLite 3.22** (`SQLITE system`): upserts are rewritten. `RETURNING`, window functions,
`iif`, `UPDATE FROM`, JSON, `DROP COLUMN`, and `function` / `collation` lines are build
errors.
