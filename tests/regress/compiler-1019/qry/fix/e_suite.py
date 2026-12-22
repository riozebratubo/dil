EDITS = [
# ---- bad cases ---------------------------------------------------------------
(r"""Q { table: "w"  kind: delete  where "a = 1"  limit: 3 }' }
)

$failed = 0""", r"""Q { table: "w"  kind: delete  where "a = 1"  limit: 3 }' },

    #-- dilc review 2026-10-19 (fix round, area qry) ---------------------------
    # Q1-11: an optional property alone in a hole
    @{ name = 'qry-hole-optional-enum'; want = 'may be unset (`: null`)'; src = 'enum O { ASC, DESC }
Q { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir }}" }' },
    @{ name = 'qry-hole-optional-int-arith'; want = 'may be unset (`: null`)'; src = 'Q { property int n: null  query: "SELECT id FROM t LIMIT {{ n + 1 }}"  unchecked }' },
    # Q1-4 / Q2-4: C++ keywords as names
    @{ name = 'qry-kw-enum-value'; want = 'cannot be a value of enum Mode: it is a C++ keyword'; src = 'enum Mode { auto, manual }
Q { query: "SELECT 1" }' },
    @{ name = 'qry-kw-enum-name'; want = 'cannot name an enum: it is a C++ keyword'; src = 'enum class { A }
Q { query: "SELECT 1" }' },
    @{ name = 'qry-kw-block'; want = 'cannot name a block, which is a C++ class: it is a C++ keyword'; src = 'new { query: "SELECT 1" }' },
    @{ name = 'qry-kw-group'; want = 'cannot name a group, which is a C++ namespace: it is a C++ keyword'; src = 'class { A { query: "SELECT 1" } }' },
    @{ name = 'qry-kw-database'; bare = $true; want = 'cannot be a Database''s id'; src = 'Database { id: std  Migration { version: 1; sql: "CREATE TABLE t(x)" } }
Q { query: "SELECT 1" }' },
    # Q1-5: names the generated class declares for itself
    @{ name = 'qry-block-row'; want = 'every query''s class declares a `Row` of its own'; src = 'Row { returns: list  query: "SELECT id FROM t" }' },
    @{ name = 'qry-block-result'; want = 'every query''s class declares a `Result` of its own'; src = 'Result { query: "SELECT 1" }' },
    @{ name = 'qry-block-done'; want = 'every query''s class declares a `Done` of its own'; src = 'Done { query: "SELECT 1" }' },
    @{ name = 'qry-enum-result'; want = 'cannot name an enum: every query''s class declares a `Result`'; src = 'enum Result { Ok, Bad }
Q { property Result r: Result.Ok  query: "SELECT 1" }' },
    # Q1-6: `on null` of the wrong type into a struct dilc writes
    @{ name = 'qry-on-null-string-into-int'; want = 'the member is an int, and the `on null` value is a string'; src = 'Q { returns: list  query: "SELECT n FROM t"  map n -> n on null "none" }' },
    @{ name = 'qry-on-null-int-into-string'; want = 'the member is a string, and the `on null` value is an int'; src = 'Q { returns: list  query: "SELECT name FROM t"  map name -> name on null 5 }' },
    # Q1-8: whole numbers past an int64
    @{ name = 'qry-int-default-overflow'; want = 'a whole number a 64-bit int can hold'; src = 'Q { property int over: 9223372036854775808  query: "SELECT 1" }' },
    @{ name = 'qry-enum-value-overflow'; want = 'a whole number a 64-bit int can hold'; src = 'enum Big { A = 9223372036854775808 }
Q { query: "SELECT 1" }' },
    @{ name = 'qry-limit-overflow'; want = 'a whole number a 64-bit int can hold'; src = 'Q { table: "t"  kind: select  limit: 9223372036854775808 }' },
    @{ name = 'qry-expr-int-overflow'; want = 'a whole number here is one a 64-bit int can hold'; src = 'Q { property int c: 1  require c != 99999999999999999999 "x"  query: "SELECT 1" }' },
    # Q1-9: an item error in a group does not swallow its first block
    @{ name = 'qry-group-skip-cascade'; want = '`entity:` is `native "app::Post"`'; nowant = 'expected a block name'; src = 'G { entity: "app::X"
  A { query: "SELECT 1" }
  B { query: "SELECT 2" } }' },
    # Q1-12: `== null` on what is always there
    @{ name = 'qry-null-compare-length'; want = 'only a property can be compared with null: `s.length` always has a value'; src = 'Q { property string s: "x"  require s.length == null "x"  query: "SELECT 1" }' },
    @{ name = 'qry-null-compare-enum'; want = 'only a property can be compared with null: `E.A` always has a value'; src = 'enum E { A }
Q { require E.A != null "x"  query: "SELECT 1" }' },
    # Q1-13: `use G.P` from outside G does not carry G's defaults
    @{ name = 'qry-use-outside-group-defaults'; want = 'needs a `table:`'; src = 'G { table: "t"  P { property int x: 1 } Z { query: "SELECT 1" } }
Q { use G.P  kind: select }' },
    # Q1-14: two used blocks, one property, two types
    @{ name = 'qry-use-two-types'; want = 'which both declare a property key: int in A, string in B'; src = 'A { property int key: 1 }
B { property string key: "x" }
Q { use A  use B  query: "SELECT {key}" }' },
    # Q1-15: the row named like a property's member
    @{ name = 'qry-instance-shadows-member'; want = 'cannot name the row: the generated class holds the property name'; src = 'Q { table: "t"  kind: insert  entity: native "a::P"  instance: name_  property string name }' },
    # Q1-16, Q1-18, Q1-19, Q1-20
    @{ name = 'qry-bind-empty-suffix'; want = 'after the colon comes how it is bound'; src = 'Q { property int x: 1  query: "SELECT {x:}" }' },
    @{ name = 'qry-enum-no-commas'; want = 'the values of an enum are separated by commas'; src = 'enum E { A B C }
Q { query: "SELECT 1" }' },
    @{ name = 'qry-enum-unit'; want = 'an enum value''s number has no unit'; src = 'enum E { A = 5px }
Q { query: "SELECT 1" }' },
    @{ name = 'qry-deep-ternary'; want = 'nests more than 64 deep'; src = 'Q { property bool b: true  query: "SELECT {{ ' + ('b ? ''a'' : (' * 70) + '''z''' + (')' * 70) + ' }}" }' },
    @{ name = 'qry-deep-unary'; want = 'nests more than 128 operators deep'; src = 'Q { property bool b: true  require ' + ('!' * 200) + 'b "x"  query: "SELECT 1" }' },
    @{ name = 'qry-returning-colon'; want = '`returning` takes no colon'; src = 'Q { table: "t"  kind: insert  property string name  returning: "id" }' },
    @{ name = 'qry-column-attr-twice'; bare = $true; want = 'is said twice on column id'; src = 'Database { id: d  table things { column int id key key } }
Q { query: "SELECT id FROM things" }' },
    @{ name = 'qry-function-args'; bare = $true; want = 'a function takes 0 to 127 arguments'; src = 'Database { id: d  function f(1000000000000)  Migration { version: 1; sql: "CREATE TABLE t(x)" } }
Q { query: "SELECT 1" }' },
    # improvements: messages, backtick SQL, a default left out, a doubled SQL quote
    @{ name = 'qry-backtick-query'; want = 'a `...` string reads its {x} as literal braces'; src = 'Q { property int x: 1  query: `SELECT {x}` }' },
    @{ name = 'qry-default-missing-at-colon'; want = 'is followed by its default value'; src = 'Q { property int x:
  query: "SELECT 1" }' },
    @{ name = 'qry-doubled-sql-quote'; want = 'two quoted fragments side by side'; src = 'Q { property bool b: true  query: "SELECT {{ b ? ''it''''s'' : ''x'' }}" }' },
    @{ name = 'qry-kind-came-with-use'; want = '`kind:` came with `use Gen`'; src = 'Gen { table: "t"  kind: select }
Own { use Gen  query: "SELECT 1" }' },
    @{ name = 'qry-require-overlay-named'; want = '(this `require` came with `use Typed`'; src = 'Typed { property int x: 1  require x > 0 "x" }
Overlay { use Typed  property string x: "a"  query: "SELECT 1" }' },
    # Q2-9: a compound SELECT says each column's type
    @{ name = 'qry-compound-no-suffix'; want = 'of a compound SELECT (UNION, EXCEPT or INTERSECT) has no type of its own'; src = 'Q { returns: list  query: "SELECT n FROM t UNION SELECT name FROM t" }' },
    # Q2-10: `unique` descriptions
    @{ name = 'qry-unique-not-in-source'; bare = $true; want = 'the source has no unique index over exactly those columns'; src = 'Database { id: d
  table things { source: "fx_unique.sql"  column int id key  column string name unique  column string slug } }
Q { query: "SELECT id FROM things" }' },
    @{ name = 'qry-unique-unknown-column'; bare = $true; want = 'which table things does not describe'; src = 'Database { id: d
  table things { source: "fx_unique.sql"  column int id key  column string slug  unique (slug, nope) } }
Q { query: "SELECT id FROM things" }' },
    # Q2-12: a --with Database that does not build
    @{ name = 'qry-with-broken-database'; bare = $true; want = 'whose schema does not build'; lib = 'Database { id: lib  Migration { version: 1; sql: "CREATE TABLE (" } }';
       src = 'Q { database: lib  query: "SELECT 1" }' },
    # improvements: PRAGMA foreign_keys in a migration; TRUE/FALSE defaults on 3.22
    @{ name = 'qry-migration-pragma-fk'; bare = $true; want = 'sets PRAGMA foreign_keys'; src = 'Database { id: d  Migration { version: 1; sql: "PRAGMA foreign_keys = ON; CREATE TABLE a(id INTEGER PRIMARY KEY)" } }
Q { query: "SELECT 1" }' },
    @{ name = 'qry-322-default-true'; bare = $true; args = @('--sqlite', 'android'); want = 'reads as the text ''TRUE'''; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE a(id INTEGER PRIMARY KEY, f INTEGER NOT NULL DEFAULT TRUE)" } }
Q { query: "SELECT 1" }' },
    # Q2-5: a hole with several texts in a 3.22 upsert is still refused
    @{ name = 'qry-322-upsert-hole-two-texts'; args = @('--sqlite', 'android'); want = 'that can write more than one text'; src = 'Q { property bool b: true  property int id  property string name
  query: "INSERT INTO t (id, name) VALUES ({id}, {name}) ON CONFLICT (id) DO UPDATE SET name = {{ b ? ''excluded.name'' : ''name'' }}" }' }
)

$failed = 0"""),
# ---- the bad-case loop: args, a --with lib, and a phrase that must not show --
(r"""    $src  = if ($c.bare) { $c.src } else { $pre + $c.src }
    Set-Content -Path $path -Encoding UTF8 -Value $src

    $out = & $dilc $path -o (Join-Path $work 'gen') 2>&1 | Out-String
    $code = $LASTEXITCODE

    if ($Show) { "--- $($c.name) ---"; $out.TrimEnd() }

    if ($code -eq 0) {
        "  FAIL  $($c.name): dilc accepted it"
        $failed++
    } elseif ($out -notmatch [regex]::Escape($c.want)) {
        "  FAIL  $($c.name): the message does not say `"$($c.want)`""
        $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
        $failed++
    }
}""", r"""    $src  = if ($c.bare) { $c.src } else { $pre + $c.src }
    Set-Content -Path $path -Encoding UTF8 -Value $src
    $extra = if ($c.args) { @($c.args) } else { @() }
    if ($c.lib) {
        $lib = Join-Path $work ($c.name + '_lib.qry')
        Set-Content -Path $lib -Encoding UTF8 -Value $c.lib
        $extra += @('--with', $lib)
    }

    $out = & $dilc $path -o (Join-Path $work 'gen') @extra 2>&1 | Out-String
    $code = $LASTEXITCODE

    if ($Show) { "--- $($c.name) ---"; $out.TrimEnd() }

    if ($code -eq 0) {
        "  FAIL  $($c.name): dilc accepted it"
        $failed++
    } elseif ($out -notmatch [regex]::Escape($c.want)) {
        "  FAIL  $($c.name): the message does not say `"$($c.want)`""
        $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
        $failed++
    } elseif ($c.nowant -and $out -match [regex]::Escape($c.nowant)) {
        "  FAIL  $($c.name): the output says `"$($c.nowant)`", which it must not"
        $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
        $failed++
    }
}"""),
# ---- good cases ----------------------------------------------------------------
(r"""    @{ name = 'good-gen-upsert-conflict'; src = $pre + 'Q { table: "t"  kind: upsert  property int id  property string name  conflict: "id" }' }
)""", r"""    @{ name = 'good-gen-upsert-conflict'; src = $pre + 'Q { table: "t"  kind: upsert  property int id  property string name  conflict: "id" }' },

    #-- dilc review 2026-10-19 (fix round, area qry) ---------------------------
    # Q1-1 / Q2-1: arithmetic in a hole writes its value (texts checked below)
    @{ name = 'good-qry-hole-arith'; src = $pre + 'Plus { property int n: 5  query: "SELECT id FROM t LIMIT {{ n + 1 }}"  unchecked }
Neg { property int n: 5  query: "SELECT id FROM t WHERE n > {{ -n }}"  unchecked }
RealLit { query: "SELECT id FROM t WHERE n > {{ 1.5 }}" }
Len { property list<int> ids: [1, 2]  query: "SELECT id FROM t LIMIT {{ ids.length }}"  unchecked }
Div { property int n: 7  query: "SELECT id FROM t LIMIT {{ n / 2 }}"  unchecked }' },
    @{ name = 'good-qry-hole-arith-warns'; src = $pre + 'W { property int n: 5  query: "SELECT id FROM t LIMIT {{ n + 1 }}" }';
       warn = 'is arithmetic: the hole writes the number it comes to' },
    # Q1-11: an optional property in a hole, asked about first
    @{ name = 'good-qry-hole-optional-guarded'; src = $pre + 'enum O { ASC, DESC }
Q { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir != null ? dir : ''ASC'' }}" }
R { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir == null ? ''DESC'' : dir }}" }
S { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir ? dir : ''ASC'' }}" }' },
    # Q1-2: an instance-taking write is a writer, whatever gives it its entity
    @{ name = 'good-qry-instance-write-own-entity'; src = $pre + 'Shape { entity: native "app::Note" }
StarOwn { table: "t"  kind: update  entity: native "app::Note"  instance: note  set "n = n + 1"  where "id = {note.id}" }
StarUse { use Shape  table: "t"  kind: update  instance: note  set "n = n + 1"  where "id = {note.id}" }
StarChanges { table: "t"  kind: update  entity: native "app::Note"  instance: note  set "n = 0"  where "id = {note.id}"  returns: changes }
DropOwn { table: "t"  kind: delete  entity: native "app::Note"  instance: note  where "id = {note.id}" }' },
    # Q1-3: a group's entity stays a default through a sibling's `use`
    @{ name = 'good-qry-group-entity-through-use'; src = $pre + 'G { table: "t"  entity: native "app::Note"
  ByName { property string who  where "name = {who}" }
  CountMine { use ByName  query: "SELECT count(*) FROM t WHERE name = {who}"  returns: scalar int }
  StarMine { use ByName  kind: update  set "n = n + 1" }
  StarNote { use ByName  kind: update  instance: note  set "n = n + 1" }
  All { kind: select } }' },
    # Q1-5: a block called Q (the whole suite calls its blocks that) runs from text
    @{ name = 'good-qry-block-called-q'; src = $pre + 'Q { property int n: 1  query: "SELECT id FROM t WHERE n = {n}" }
G { Q { query: "SELECT 2" } }' },
    # Q1-7: an unknown escape keeps its backslash (the dump below)
    @{ name = 'good-qry-escape-kept'; src = $pre + 'Q { query: "SELECT id FROM t WHERE name LIKE ''%\_%'' ESCAPE ''\\''" }' },
    # Q1-8: the largest int64, and one a double cannot spell, exactly
    @{ name = 'good-qry-int-edges'; src = $pre + 'Q { property int big: 9223372036854775807  property int small: -9223372036854775808
  property int precise: 12345678901234567  query: "SELECT {big}, {small}, {precise}" }' },
    # Q1-10: a diamond `use` says Base's lines once (the dump below)
    @{ name = 'good-qry-diamond-use'; src = $pre + 'Base { property int uid  require uid > 0 "a user"  where "n = {uid}" }
Mid { use Base  order: "id" }
Q { use Base  use Mid  table: "t"  kind: select }' },
    # Q2-5: `{{table}}` in a hand-written upsert under --sqlite android
    @{ name = 'good-qry-322-upsert-table-hole'; args = @('--sqlite', 'android'); src = $pre + 'Save { table: "t"  property int id  property string name
  query: "INSERT INTO {{table}} (id, name) VALUES ({id}, {name}) ON CONFLICT (id) DO UPDATE SET name = excluded.name" }
Seen { table: "t"  property int id  property string name  returns: exists
  query: "INSERT INTO {{table}} (id, name) VALUES ({id}, {name}) ON CONFLICT (id) DO UPDATE SET name = excluded.name" }' },
    # Q2-6 / Q2-13: a described table's nullability and NOT NULL from its source
    @{ name = 'good-qry-source-nullability'; bare = $true; src = 'Database { id: d
  table things { source: "fx_ok.sql"  column int id key  column string name  column real score } }
Read { returns: list  query: "SELECT id, name, score FROM things" }
AddNoName { table: "things"  kind: insert  property real score }';
       warn = 'things.name is NOT NULL with no default' },
    # Q2-8: a NOT NULL column read through a view's LEFT JOIN may be NULL
    @{ name = 'good-qry-view-outer-join'; bare = $true; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE a(id INTEGER PRIMARY KEY, name TEXT NOT NULL);
  CREATE TABLE b(a_id INTEGER, note TEXT NOT NULL);
  CREATE VIEW v AS SELECT a.id, a.name, b.note FROM a LEFT JOIN b ON b.a_id = a.id" } }
Q { returns: list  query: "SELECT id, name, note FROM v" }' },
    # Q2-9: a compound SELECT with every column typed
    @{ name = 'good-qry-compound-typed'; src = $pre + 'Q { returns: list  query: "SELECT n AS \"v:string?\" FROM t UNION SELECT name FROM t" }' },
    # Q2-10: an upsert on a described table's UNIQUE index (the source's, copied; or said)
    @{ name = 'good-qry-described-unique'; bare = $true; src = 'Database { id: d
  table things { source: "fx_unique.sql"  column int id key  column string name  column string slug } }
Save { table: "things"  kind: upsert  property string slug  property string name  conflict: "slug" }
Hand { property string slug  property string name
  query: "INSERT INTO things (slug, name) VALUES ({slug}, {name}) ON CONFLICT (slug) DO UPDATE SET name = excluded.name" }' },
    @{ name = 'good-qry-described-unique-said'; bare = $true; src = 'Database { id: d
  table things { column int id key  column string name  column string slug unique  column string a  column string b  unique (a, b) } }
BySlug { table: "things"  kind: upsert  property string slug  property string name  conflict: "slug" }
ByPair { table: "things"  kind: upsert  property string a  property string b  property string name  conflict: "a, b" }' },
    # Q2-11: `returning "*"` reads by name (the dump below)
    @{ name = 'good-qry-returning-star'; src = $pre + 'Q { table: "t"  kind: insert  entity: native "a::P"  instance: p  returning "*"  returns: one }' },
    # the enum bind of a SET assignment is typed by the UPDATE's own table
    @{ name = 'good-qry-enum-bind-set-target'; bare = $true; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, state INTEGER);
  CREATE TABLE u(id INTEGER PRIMARY KEY, t_id INTEGER, state TEXT)" } }
enum S { Open, Done }
A { property S st  query: "UPDATE t SET state = {st} WHERE id IN (SELECT t_id FROM u WHERE id > 0)" }' },
    # an unused fragment is said; two user_version Databases are said
    @{ name = 'good-qry-unused-fragment-warns'; src = $pre + 'Frag { property int x: 1  where "n = {x}" }
Q { query: "SELECT 1" }';
       warn = 'and no block uses it' },
    @{ name = 'good-qry-two-user-version-dbs-warn'; bare = $true; src = 'Database { id: a  Migration { version: 1; sql: "CREATE TABLE x(i)" } }
Database { id: b  Migration { version: 1; sql: "CREATE TABLE y(i)" } }
Q { database: a  query: "SELECT i FROM x" }';
       warn = 'both keep their version in PRAGMA user_version' }
)"""),
# ---- the good-case loop: args --------------------------------------------------
(r"""    $src  = if ($c.bare) { $c.src } else { $c.src }
    Set-Content -Path $path -Encoding UTF8 -Value $src
    $out  = & $dilc $path -o (Join-Path $work 'gen') 2>&1 | Out-String""", r"""    $src  = if ($c.bare) { $c.src } else { $c.src }
    Set-Content -Path $path -Encoding UTF8 -Value $src
    $extra = if ($c.args) { @($c.args) } else { @() }
    $out  = & $dilc $path -o (Join-Path $work 'gen') @extra 2>&1 | Out-String"""),
# ---- dumps ---------------------------------------------------------------------
(r"""    @{ file = 'good-text-pk-nullable'; want = 'member v: int?' }
)""", r"""    @{ file = 'good-text-pk-nullable'; want = 'member v: int?' },
    # dilc review 2026-10-19 (fix round, area qry)
    @{ file = 'good-qry-escape-kept'; want = 'LIKE ''%\_%'' ESCAPE ''\''' },
    @{ file = 'good-qry-int-edges'; want = 'property int big : 9223372036854775807' },
    @{ file = 'good-qry-int-edges'; want = 'property int small : -9223372036854775808' },
    @{ file = 'good-qry-int-edges'; want = 'property int precise : 12345678901234567' },
    @{ file = 'good-qry-diamond-use'; want = 'WHERE (n = ?1) ORDER BY id' },
    @{ file = 'good-qry-source-nullability'; want = 'member score: real?' },
    @{ file = 'good-qry-source-nullability'; want = 'member name: string' },
    @{ file = 'good-qry-view-outer-join'; want = 'member note: string?' },
    @{ file = 'good-qry-compound-typed'; want = 'member v: string?' },
    @{ file = 'good-qry-returning-star'; want = 'columns by name' }
)"""),
# ---- the emitted C++ ---------------------------------------------------------
(r""""$n cases, $failed failed"
exit ($failed -eq 0 ? 0 : 1)""", r"""# What the emitted C++ says, case for case (dilc review 2026-10-19).
$texts = @(
    # Q1-1 / Q2-1: the value of arithmetic, not its operands' texts
    @{ file = 'good-qry-hole-arith'; want = 'a.text(std::to_string(static_cast<long long>((::dil::sql::qry::val(n_) + int64_t(1)))));' },
    @{ file = 'good-qry-hole-arith'; want = 'a.text(std::to_string(static_cast<long long>((-::dil::sql::qry::val(n_)))));' },
    @{ file = 'good-qry-hole-arith'; want = 'a.text("1.5");' },
    @{ file = 'good-qry-hole-arith'; want = 'a.text(std::to_string(static_cast<long long>(::dil::sql::qry::len(ids_))));' },
    @{ file = 'good-qry-hole-arith'; want = '::dil::sql::qry::idiv(::dil::sql::qry::val(n_), int64_t(2))' },
    # Q1-5: run_text names the class from outside, and the alias is not `Q`
    @{ file = 'good-qry-block-called-q'; want = '    ::qry::Q q;' },
    @{ file = 'good-qry-block-called-q'; want = '    ::qry::G::Q q;' },
    @{ file = 'good-qry-block-called-q'; want = 'namespace DilQ_ = ::dil::sql::qry;' },
    # Q2-5 / Q2-14 / Q2-15: the 3.22 pair, with its bind count, on every path
    @{ file = 'good-qry-322-upsert-table-hole'; want = 'a.update_first("UPDATE t SET name = (?2) WHERE id = (?1)", 2);' },
    @{ file = 'good-qry-322-upsert-table-hole'; want = 'r.exists = false;' }
)
foreach ($t in $texts) {
    ++$n
    $cpp = Join-Path $work ('gen\' + $t.file + '.qry.cpp')
    $body = if (Test-Path $cpp) { Get-Content -Raw $cpp } else { '' }
    if ($body.IndexOf($t.want) -lt 0) {
        "  FAIL  $($t.file): the emitted C++ does not say `"$($t.want)`""
        $failed++
    }
}
# ...and what it must not.
$dumpNot = @(
    # Q1-10: Base's where once, not twice
    @{ file = 'good-qry-diamond-use'; not = '?2' }
)
foreach ($m in $dumpNot) {
    ++$n
    $d = & $dilc --dump-qry (Join-Path $work ($m.file + '.qry')) 2>&1 | Out-String
    if ($d.Contains($m.not)) {
        "  FAIL  $($m.file): the dump says `"$($m.not)`", which it must not"
        $failed++
    }
}

"$n cases, $failed failed"
exit ($failed -eq 0 ? 0 : 1)"""),
]
FIX = [
(r"""with open(os.path.join(out, "fx_ok.sql"), "w") as f:
    f.write(SCHEMA)""", r"""with open(os.path.join(out, "fx_ok.sql"), "w") as f:
    f.write(SCHEMA)
# A UNIQUE index a described table copies, for `conflict:` (dilc review 2026-10-19).
with open(os.path.join(out, "fx_unique.sql"), "w") as f:
    f.write("CREATE TABLE things(id INTEGER PRIMARY KEY, name TEXT NOT NULL, slug TEXT,"
            " a TEXT, b TEXT);\nCREATE UNIQUE INDEX things_slug ON things(slug);\n")"""),
]
