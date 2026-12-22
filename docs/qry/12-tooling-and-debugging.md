# 12. Tooling and debugging

## CMake

```cmake
dil_app(SOURCES main.cpp
        DIL     ui/main.dil
        QUERIES ${CMAKE_CURRENT_SOURCE_DIR}/library.qry
                ${CMAKE_CURRENT_SOURCE_DIR}/users.qry
        QUERY_NAMESPACE qry)        # optional; qry is the default
```

- `QUERIES` implies `SQL`. Each file is compiled with the others passed as `--with`, and
  every `.dil` of the app with `--queries` for each.
- The generated `<stem>.qry.h` / `.qry.cpp` land in `${CMAKE_BINARY_DIR}/gen`. A
  hand-written source that includes the header may need an `OBJECT_DEPENDS` on it, as
  `samples/qry/CMakeLists.txt` shows.
- `SQLITE system` makes dilc check against SQLite 3.22 (chapter
  [11](11-sqlite-and-android.md)).
- `dil_add_queries(target a.qry b.qry [NAMESPACE ns] [EMIT_TO dir])` adds queries to a
  target directly.
- The preview (`dil_add_preview(... QUERIES ...)`) compiles the queries too.

## `dilc` on a `.qry`

```text
dilc <input.qry> -o <outdir> [--namespace <ns>] [--emit-to <dir>]
                             [--with <other.qry>]... [--sqlite bundled|android]
dilc --dump-qry <input.qry> [--with <other.qry>]...
dilc --check <input.qry> [--with <other.qry>]...
dilc <input.dil> -o <outdir> --queries <app.qry>... [--query-namespace <ns>]
```

| Flag | |
|---|---|
| `-o <dir>` | where `<stem>.qry.h` and `<stem>.qry.cpp` go |
| `--namespace <ns>` | the top namespace (default `qry`) |
| `--with <file.qry>` | another `.qry` of the app: its Databases are visible, its ids and enums must not collide |
| `--sqlite <engine>` | `bundled` (default) or `android` (3.22.0) |
| `--emit-to <dir>` | also write a readable copy here |
| `--dump-qry` | print the resolved file instead of code (below) |
| `--check` | analyse and report, writing nothing. This is what the language server runs |
| `--queries <file.qry>` | for a `.dil`: the queries its `Query` elements name |
| `--query-namespace <ns>` | for a `.dil`: the namespace those were compiled into |

Diagnostics name the `.qry` file and line, and most give a "did you mean". The generated
header carries `#line` directives back to the `.qry` for its `native` blocks. A C++ error
in a mapping lands in the generated `.cpp`, next to a comment that names the `map` line.

## `--dump-qry`: what dilc made of a file

```text
dilc --dump-qry tests/qry-core/qry_test.qry
```

prints every block with its `use`s applied, which is what dilc compiles and what the
device's descriptors will say:

- the resolved settings, properties, `require` lines and `map` rules, each marked with the
  block it came from;
- **every form of the statement** its holes can write, as checked;
- the bind type dilc decided for each `{x}` (int or text);
- how each column is read (by position or by name, into which member), each rule with
  its place in the set order (`set 3`) and the accessors the C++ compiler tries for it
  (`[set_user_id() | setUserId() | .user_id]`); a write's columns list the getters
  (`[user_id() | userId() | isUserId() | getUserId() | .user_id]`); `boxed` after the
  entity;
- for a generated statement, the SQL of each form and the columns it writes.

Look here first when a query is refused or reads the wrong thing. The test suites read
`--dump-qry` output to pin decisions down.

## Formatter, linter, language server, Zed

- **Formatter**: `dilc --format [--write|--check] file.qry` re-indents by bracket depth.
  Strings (the SQL), comments and `native` blocks are left untouched.
  `dilc --check-app --all <app dir>` checks every `.dil`, `.req` and `.qry` the app lists,
  with the options its `CMakeLists.txt` gives.
- **Language server**: `dilc --lsp` serves `.qry` files: diagnostics from `--check` (with
  the app's other `.qry` files as `--with`), keyword completion, and the blocks as document
  symbols.
- **Zed**: the `tree-sitter-dilblocks` grammar highlights `.req` and `.qry`, with C++
  injected into `native { }` and **SQL injected into `.qry` strings**. See `zed/README.md`.

## Test suites

All of them are in `tests/qry-core/` and registered in `tests/dil-test.ps1`:

| Script | What it covers |
|---|---|
| `qry-unit-dtest.ps1` | the language: binds, holes, enums, lists, migrations, the registry (`qry_test.qry`, `qry_fk.qry`) |
| `qry-map-dtest.ps1` | row mapping (`qry_map.qry` + `qry_entities.h`) |
| `qry-gen-dtest.ps1` | generated statements (`qry_gen.qry` + `qry_gen_entities.h`) |
| `qry-g2-dtest.ps1` | instances beside clauses, `as`, `returning`, the registry's `run_async` (`qry_g2.qry`) |
| `qry-async-dtest.ps1` | workers, `per_thread`, cancel, `into model` |
| `qry-element-dtest.ps1`, `qry-element-error-test.ps1` | the `Query` element and what bad ones are told |
| `qry-error-test.ps1` | what each bad `.qry` is told, and good files that must compile (300+ cases; `-Show` prints every message) |
| `asan-sweep.ps1` | an ASAN build of dilc over every case |
| `qry-app-build.ps1 [-Install]` | `qryapp`: a real cross-compile, the symbol check, and a run on the phone |
| `tests/qry-sqlite-system/qry-322-dtest.ps1` | the `.qry` suites on SQLite 3.22 |

## Common errors, and what they mean

| Message (paraphrased) | Fix |
|---|---|
| `X does not say which Database it runs against, and there are N` | `database: id` on the block or its group |
| `the id "get" of ... is also the id of ...` | give one block an explicit `id:` or a more specific name |
| `X is not checked against the schema: the {{ }} on line N ...` | a hole writes free text. Make it an enum or a literal choice, or say `unchecked` |
| `X can be written N ways ... the most it will is 64` | fewer holes, or `unchecked` |
| `{x} binds an enum, and dilc cannot tell its column` | write `{x:int}` or `{x:text}` |
| `X returns rows, and an expression has no name` | `count(*) AS "n:int"` |
| `a generated update with no where changes every row` | add `where` lines, an instance (the key finds the row), or `where all` |
| `instance: takes an object of the app's own class` | add `entity: native "app::T"` |
| `X holds blocks, so it is a group, and a group carries defaults only` | move shared lines into a fragment and `use` it |
| `the source ... has no table / describes a column ... and the source has none` | fix the description, or `force` to make it a warning |
| `the source ... is at user_version N, which this Database's migrations do not account for` | `versions: table "..."` |
| `returning needs SQLite 3.35` | an `SQLITE system` app: read the row back with a select |
| C++: `the entity has two setters for the member 'x', set_x() and setX()` | drop or rename one: a `map` line can't choose |
| C++: `the entity has two getters for the member 'x' (two of x(), ..., getX())` | the same, for the getters a write reads |
| C++: `this entity has neither set_<name>(), set<Name>() nor a public member <name>` | an explicit `map` line names a member the class lacks (or has private) |
| `into model copies each row into a model, and boxed rows are std::unique_ptr` | take `boxed` off, or fill the model from C++ |
| `boxed goes after the class an entity names` | `entity: native "app::T" boxed`; a struct dilc writes is never boxed |
| `entity: says what rows go into, and returns: list int gives the first column of each row` | `list T` / `map K -> V` take no entity (and no `map` lines, no `into model`) |
| `returns: map K -> V gives the first two columns of each row, and its statement returns 1 column` | select at least two columns (one for `list T`) |
| `a map's key cannot be optional` | `map K -> V?`: only the value may be `?` |
| `.dil`: `query 'x' returns a list of values ..., which only C++ reads` | no `result.values` on a `Query`; read `rowCount`, or run it from C++ |
