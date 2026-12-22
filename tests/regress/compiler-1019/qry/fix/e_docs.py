D05 = [
(r"""- an integer literal;
- a string or int property, or arithmetic. These are allowed, but the text is not known
  at build time, so the query becomes unchecked (below).""",
 r"""- an integer or real literal;
- a string or int property, or **arithmetic** (`{{ n + 1 }}`, `{{ -n }}`,
  `{{ ids.length }}`, `{{ n / 2 }}`): the hole writes the **number it comes to**, worked
  out at run time as `require` works it out (an int `/` and `%` truncate). These are
  allowed, but the text is not known at build time, so the query becomes unchecked
  (below). `+` joins only strings; between numbers it adds.

**An optional property (`: null`) on its own in a hole is an error**: unset, it would
write its type's zero (an enum's value numbered 0, `""`, `0`). Say what an unset one
writes with a `? :` that asks first: `{{ dir != null ? dir : Order.ASC }}`,
`{{ w != null ? 'WHERE ' + w : '' }}`. `dir ? ... : ...` asks the same thing."""),
(r"""Usually the value belongs in a bind anyway: `'AND state = {state}'`.""",
 r"""Usually the value belongs in a bind anyway: `'AND state = {state}'`. SQL's own doubled
quote (`'it''s'`) reads as two fragments side by side in a hole, and is refused with that
said.

### Backslashes

In a `.qry` string the escapes are `\n`, `\t`, `\r`, `\0`, `\\`, `\"`, `\'`, `\{` and `\}`.
**Any other backslash is the SQL's own and stays**: `LIKE '%\_%'` and `'C:\Users'` reach
SQLite as written. A backslash right before a quote is still that quote's escape, so
`ESCAPE '\'` has to be written `ESCAPE '\\'`.

A query, `where`, `set` or `order:` is written in `"..."` or `'...'`; a `` `...` `` string
reads its `{x}` as literal braces, so it is refused there.

### How deep an expression goes

`? :` nests 64 deep at most, and an expression 128 operators deep: every level is a level
of the C++ dilc writes, which no compiler takes past 256 brackets."""),
]
D03 = [
(r"""  - `readonly`: a generated column. It is read, and naming it in a write is an error.
- dilc builds the description into its schema as a `CREATE TABLE` of just the described
  columns, so queries are checked against what was described.""",
 r"""  - `readonly`: a generated column. It is read, and naming it in a write is an error.
  - `unique`: the column has a UNIQUE index of its own, which an upsert's `conflict:`
    (or `ON CONFLICT (...)`) can name.
- **`unique (a, b)`** on a line of its own: a UNIQUE index over several columns, for the
  same purpose. The columns have to be described ones.
- dilc builds the description into its schema as a `CREATE TABLE` of just the described
  columns (with its `key`, `unique` and `unique (...)` constraints), so queries are
  checked against what was described. With a `source`, **the source's own UNIQUE
  indexes** over described columns are copied onto it too, and a `unique` the source
  does not have is a mismatch (an error, or with `force` a warning)."""),
(r"""- For a migrated table, or one with a `source`, dilc reads `key`, `null`, `default` and
  `readonly` from the real schema. A bare description has to spell them. Attributes a
  description adds are combined with what the source says.""",
 r"""- For a migrated table, or one with a `source`, dilc reads `key`, `null`, `default`,
  `readonly` and NOT NULL from the real schema: a column the source lets hold NULL is an
  `std::optional` member whatever the description says, and a NOT NULL column with no
  default that a generated insert leaves out is warned about. A bare description has to
  spell them. Attributes a description adds are combined with what the source says."""),
]
D13 = []
