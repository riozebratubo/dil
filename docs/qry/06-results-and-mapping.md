# 6. Results and mapping

## `returns:`: the shape of the answer

| `returns:` | Payload on the result | Notes |
|---|---|---|
| `list` | `std::vector<Row> rows` | every row |
| `one` | `std::optional<Row> row` | the first row, or empty |
| `exists` | `bool exists` | whether the statement returned a row (its values are not read) |
| `scalar int` | `std::optional<int64_t> scalar` | the first column of the first row. Empty for no row or a NULL, which is not a failure |
| `scalar real` | `std::optional<double> scalar` | |
| `scalar string` | `std::optional<std::string> scalar` | |
| `scalar bool` | `std::optional<bool> scalar` | |
| `changes` | (the plain `Outcome`) | says outright that only `changes` matters |
| `none` | (the plain `Outcome`) | the statement runs, and the facts are the outcome |
| `list T` | `std::vector<T> values` | the first column of each row. `T` is `int`, `real`, `string`, `bool` or `bytes`; a NULL reads as `T`'s zero |
| `list T?` | `std::vector<std::optional<T>> values` | a NULL is an empty optional |
| `map K -> V` | `std::map<K, V> values` | the first column is the key, the second the value. A key that comes back twice keeps the last row's value; a NULL key reads as `K`'s zero |
| `map K -> V?` | `std::map<K, std::optional<V>> values` | |

`list` alone is still rows. `list T` and `map K -> V` are values for C++ only: see
[Values, not rows](#values-not-rows-list-t-and-map-k---v) below.

**`Row` is the row type itself, not a wrapper.** It is a name inside the query's class
for whichever type the rows are:

- with `entity: native "app::Note"`, the class says `using Row = app::Note;`, so `rows`
  is literally `std::vector<app::Note>` and `row` is `std::optional<app::Note>`;
- with no `entity:`, `Row` is the struct dilc writes from the columns, nested in the
  query's class (`qry::Notes::Newest::Row`).

The one name lets the same generated code and the same documentation cover both cases.
`into model`'s key and `land()` are written against it too. Rows come in a `std::vector`,
as `.req`'s do, which is also what the shared `merge_model` / `fill_model` take.

Every result also carries the `Outcome` fields (chapter [8](08-cpp-api.md)): `success`,
`failure`, `message`, `changes`, `last_rowid`, `elapsed_us`, `row_count`.

**When `returns:` is left out:**

- a hand-written `query:` with an `entity:` of its own (or one from a `use`d block)
  returns a **`list`**;
- a hand-written `query:` whose only `entity:` is its group's default returns a `list` if
  its checked statement returns columns, and nothing otherwise. So a group of `Post`
  queries can hold an `UPDATE` without saying `returns: none`;
- a hand-written `query:` with no entity returns **nothing** (the plain outcome). A
  `SELECT` that should give rows says `returns: list` or `one`;
- a generated `kind: select` returns a **`list`**;
- a generated write returns the plain outcome. It may only say `changes` or `none`,
  unless it has `returning` (chapter [7](07-generated-statements.md)).

`changes` and `none` behave the same today. Both exist so that a group's default entity
can be said not to apply.

A generated select with `returns: one` or `exists` and no `limit:` gets `LIMIT 1`. A
hand-written query writes its own.

## What a row goes into

### The app's own class: `entity: native`

```qry
native {
#include "app/post.h"
}

GetPosts {
    entity: native "app::Post"
    query: "SELECT id, text, user_id FROM posts"
}
```

For each column dilc pairs with a member `x`, the generated code writes it through the
**first of these that the class has**:

1. `set_x(value)`;
2. `setX(value)`, the UpperCamel spelling of the member's name: `user_id` gives
   `setUserId`, `is_deleted` gives `setIsDeleted`, `timeStop` gives `setTimeStop`;
3. the public field `x`.

dilc doesn't parse C++: the C++ compiler picks at the point the generated code writes the
member, as `.req` does, and it costs nothing at run time. So all of these work, and a
ported class with camelCase setters and private fields needs no `map` line and no
`natural camel`:

```cpp
struct Post { int64_t id; std::string text; int64_t user_id; };
class  Post { public: void set_id(int64_t); void set_text(std::string); ... };
class  Post { int id_; public: void setId(int); void setUserId(int); ... };
```

- A setter must be **one plain public function**. An overloaded, templated or private
  setter is not seen and reads as absent, and so does a private field. Under
  `map natural` that means the column is skipped silently, while an explicit `map` line
  gives a C++ error.
- **Two setters for one member is an error**: `set_user_id` beside `setUserId` is a
  `static_assert` that names the member and both setters. A `map` line can't settle it;
  drop or rename one of them.
- A setter beside its own field is fine: the setter wins.
- An explicit `map col -> member` line goes through the same lookup. `member` is the name
  the lookup starts from, so `map type -> typeName` reaches `setTypeName()`.

The `entity:` can be on the block, on a block it `use`s, or on its group as a default.

### `boxed`: rows on the heap

```qry
ListProfiles {
    entity: native "Profile" boxed
    query: "SELECT ... FROM profile"
}
```

`boxed` after the class makes each row a `std::unique_ptr<T>`: `rows` is
`std::vector<std::unique_ptr<T>>` and `row` is `std::unique_ptr<T>`, null when the
statement returned none. Each row is made with `std::make_unique<T>()` and filled in
place, never copied. It is for an interface that hands out owning pointers, or a class
that is expensive or impossible to copy:

```cpp
auto r = qry::Profiles::ListProfiles().run(db);
ProfileList list = std::move(r.rows);       // std::vector<std::unique_ptr<Profile>>
```

`boxed` also changes `instances:` (chapter [7](07-generated-statements.md)) and
`run_async()` (chapter [8](08-cpp-api.md)). It can't go with `into model`, which copies
rows into a model, and a query with no `entity:` fills a struct dilc writes, which is
always a plain value.

### A struct dilc writes

With no `entity:`, dilc writes a struct named `Row` inside the query's class, from the
columns the checked statement returns:

```qry
Newest {
    query: "SELECT id, title, stars FROM note ORDER BY id DESC LIMIT 1"
    returns: one              // r.row->id, r.row->title, r.row->stars
}
```

- Member types come from the columns: `int64_t`, `double`, `std::string`, `bool`,
  `std::vector<uint8_t>` for `int`, `real`, `string`, `bool`, `bytes`. Members are
  default-initialised.
- A column that may be NULL becomes **`std::optional<T>`**. That is a column the table
  says is `null` (a described table), or one that lacks `NOT NULL` and is not a primary
  key (a migrated table). In a query with a `LEFT`, `RIGHT` or `FULL JOIN`, **every column
  is optional**. An `on null` line makes a member plain again.
- **An expression has no type or name of its own.** Name it with an alias that carries
  the type: `count(*) AS "n:int"`, `max(price) AS "top:real?"` (`?` for one that may be
  NULL). The types are `int`, `real`, `string`, `bool` and `bytes`. The suffix is taken
  off the member's name (`n`, `top`). Without it, the build error shows the alias to write.
- A column whose name is a C++ keyword needs an alias too.
- **A compound SELECT** (`UNION`, `EXCEPT`, `INTERSECT` outside parentheses) that returns
  rows says every column's type with an alias: SQLite reports each column from the first
  SELECT only, so a type or a NULL another arm brings is invisible
  (`SELECT n AS "v:string?" FROM a UNION SELECT name FROM b`). `list T` and `map K -> V`
  name their types already.
- A column read through a **view with an outer join** in it is optional, whatever its
  base column says.
- An `on null` value has to be one the member's type takes (a whole number for a `real`
  is fine; a string for an `int` is an error).
- Member names are the *targets* of the `map` rules, so `map user_id -> owner` names the
  member `owner`, and `map natural camel` gives `userId`.
- A generated struct needs a **checked** query (the columns come from preparing it), and
  `via` is refused on one, since dilc would be guessing the member's type.

## `map` lines

```qry
map natural                                  // a column into the member of its own name
map natural camel                            // ... of its camelCase name: user_id -> userId
map title -> heading                         // this column into that member
map user_id -> owner on null -1              // a NULL reads as -1
map note -> note on null "none"
map tags -> tags via "app::TagsCodec"        // converted by a class
map "the title" -> heading                   // a column whose name is not an identifier
map {                                        // several at once
    a -> x
    b -> y; c -> z
}
```

- **No `map` line at all means `map natural`.** With `map` lines and none of them
  `natural`, only those lines apply.
- `map natural` pairs a column with the member of exactly its name. A column with no such
  member is ignored, and a member with no column is left as it was.
- `map natural camel` matches the camelCase name **instead of** the exact one (`user_id`
  → `userId`, `text` → `text`).
- An explicit line overrides what `natural` did for the same column: the column is taken
  out of the natural pairing. When two rules target one member, the later line wins. One
  column may feed two members.
- **The set order** is a guarantee: first everything `map natural` (or `natural camel`)
  pairs, in column order, then the explicit lines **in the order they are written**,
  wherever the `natural` line stands. Both readers keep it (below). It matters when a
  setter changes another member: an app's `Profile::setProfile()` resets the time,
  so the time is an explicit line, set after the profile text:

  ```qry
  map natural camel
  map time_stop -> timeStop      // set after every natural pairing, profile included
  map energy -> energy           // an explicit line naming its own column: same, later
  ```
- An explicit line is checked against the columns the statement returns, with a "did you
  mean". A member it names that the class doesn't have is a C++ error, next to a comment
  in the generated `.cpp` saying which `.qry` line it was.
- `map` on a block that returns no rows is an error.
- **The arrow pairs a column with a name, whichever way the data flows.** The same lines
  serve a generated write (chapter [7](07-generated-statements.md)), where members are
  read and columns written.

### `on null <value>`

`on null` says what a NULL column becomes: a number, a string, `true` / `false`, or
`Enum.Value`. **It works in both directions**: on a write, a member equal to that value is
written as NULL (`map user_id -> owner on null 0` writes owner 0 as NULL).

### `via "Codec"`: conversions

`via` names a class with static functions that convert between what the column holds and
what the member holds:

```cpp
struct TagsCodec
{
    static std::vector<std::string> from_db(const std::string& s);           // column -> member
    static std::string              to_db(const std::vector<std::string>& v); // member -> column (writes)
};
```

- The column is read as `from_db`'s parameter type, then converted.
- On a NULL, `from_db` gets the default value of its parameter type (`""`, `0`), or
  `std::nullopt` if the parameter is an `std::optional`. With `on null`, that value is
  supplied before the codec runs.
- `to_db` is only needed when the line serves a write.

## How a value is read

A column goes into a member **by the member's own type** and the value's storage class,
not by the column's declared type:

| Member type | Read as |
|---|---|
| `bool` | integer `!= 0` |
| an integer type | `int64`, cast |
| a floating-point type | `real` |
| an enum | its integer. A TEXT value is looked up by name through `from_name(text, E&)` (dilc writes one for a `.qry` enum, and an app's enum brings its own). An unknown name reads as the enum's zero value, without a failure |
| `std::string` | text |
| `std::vector<uint8_t>`, `std::vector<char>` | a blob |
| `std::optional<T>` | empty for NULL, else as `T` |

Any other type is a C++ error that names the supported ones. Convert it with `via`.

## By position, or by name

dilc writes one of two readers:

- **By position**, a straight-line assignment per column with no lookup at run time. This
  is used when the statement was checked, has no `*` in its select list, and every form
  returns the same columns. Before reading, it checks the column count. A described table
  that drifted fails with `Failure::BadColumn` rather than reading the wrong columns.
- **By name**, used when the query is unchecked or has a `*` (`SELECT *`, `p.*`,
  `RETURNING *`, even one inside a sub-select, and a generated write's `returning "*"`). The statement's column names are matched
  against a table of rules once per cached statement. So a real table with more columns
  than were described, in any order, still reads correctly.

Both set the members in the set order above, whatever order the columns come in.
`dilc --dump-qry` prints each rule with its place in that order (`set 3`) and the
accessors the C++ compiler tries for it (`[set_user_id() | setUserId() | .user_id]`).

### What `map natural` can see

For a checked query, `map natural` knows the result columns and every column of the
tables its SQL reads. For an unchecked one, it knows every column of the whole Database
plus the left side of every `map` line in the block. A natural rule for a column that the
query may not return is a *guess*: a member the reader can't fill, or doesn't exist, is
left out quietly. A rule that met a real column at build time is not a guess, and a member
that can't be read is then an error.

## Values, not rows: `list T` and `map K -> V`

A query whose answer is a list of single values, or a lookup table, needs no row type at
all:

```qry
Settings {
    query: "SELECT name, value FROM setting"
    returns: map string -> string        // r.values["theme"]
}
Ids {
    query: "SELECT id FROM note WHERE stars > {min}"
    property int min: 0
    returns: list int                    // std::vector<int64_t> r.values
}
```

- `list T` reads the **first column** of each row into `std::vector<T> values`;
  `map K -> V` reads the **first two** into `std::map<K, V> values`. Further columns are
  ignored (an `ORDER BY` column, say). `T`, `K` and `V` are `int`, `real`, `string`,
  `bool` and `bytes`, as C++ `int64_t`, `double`, `std::string`, `bool` and
  `std::vector<uint8_t>`.
- A NULL reads as the type's zero. `T?` and `V?` make it `std::optional` instead, empty
  for a NULL. A key cannot be optional: a NULL key reads as `K`'s zero.
- A key that comes back twice keeps **the last row's value**. `row_count` counts the rows
  the statement returned, not the keys.
- A checked query must return enough columns: `list T` at least one, `map K -> V` at
  least two, or the build says how many it has. An unchecked one is counted when it runs,
  and too few is `Failure::BadColumn`.
- They take no `entity:` of their own and no `map` lines (a group's default `entity:` is
  ignored, as for a scalar), and no `into model`.
- **C++ only.** A `Query` element runs them and reports `rowCount`, but has no
  `result.values` (chapter [10](10-query-element.md)); the registry gives the facts only
  (chapter [8](08-cpp-api.md)).
- A generated `kind: select` returns rows; these shapes are for a `query:`.
