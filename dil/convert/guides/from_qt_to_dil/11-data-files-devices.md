# 11. Data, files and devices

These are all **opt-in C++ modules**. Like `dil::net`, each is its own
translation unit; an app that names none of them links none of them.

| Qt | DIL | opt in |
| --- | --- | --- |
| `QSqlDatabase`, `QSqlQuery` | `dil::sql` (SQLite) | `SQL` in CMake |
| — (ORM-ish) | `.qry` files (declarative SQL) | `QUERIES` in CMake |
| `QZipReader` / `QuaZip` | `dil::zip` (read), `dil::zip::Writer` | nothing |
| `QXmlStreamReader` | `dil::xml::Reader` | nothing |
| `QtPdf` | PDFium (`PdfDocument`-style rendering, `sizedimage` provider) | `PDFIUM` |
| `QFileDialog`, `QtQuick.Dialogs.FileDialog` | `FileDialog`, `dil::platform::open_file/save_file` | `RESULT_ACTIVITY` |
| `QtBluetooth` | `dil::bt` (BLE central, Classic RFCOMM) | `BLUETOOTH` (its own dex on Android); BLE also on Windows, Linux, macOS/iOS |
| `QMediaPlayer`, QML `MediaPlayer`/`Audio` | `MediaPlayer` (Qt's names) or `Audio`; `dil::audio::Player` | `AUDIO` (+ `mp3`/`ogg`/`flac`) |
| `QSoundEffect`, QML `SoundEffect` | `SoundEffect`; `dil::audio::Clip` | `AUDIO` |
| `QAudioSink`, `QAudioSource` | `dil::audio::Out` / `In` (callback, float) | `AUDIO` (`record` for input) |
| `QMediaRecorder` + `QMediaCaptureSession` | `AudioRecorder` (WAV) | `AUDIO record` |
| `QStandardPaths` | `StandardPaths` | nothing |

## SQLite: `dil::sql`

SQLite in a small C++ wrapper: a connection, prepared statements, transactions,
and errors as values (nothing throws).

```cpp
#include "dil/sql/dil_sql.h"

dil::sql::Database db;
if (!db.open(path)) return false;                     // db.error() says why
db.exec("CREATE TABLE IF NOT EXISTS book(id INTEGER PRIMARY KEY, title TEXT NOT NULL)");

dil::sql::Statement put = db.prepare(
    "INSERT INTO book(id, title) VALUES(?1, ?2) "
    "ON CONFLICT(id) DO UPDATE SET title = excluded.title");
put.bind_int(1, id);
put.bind_text(2, title);
if (!put.exec()) return false;

dil::sql::Statement all = db.prepare("SELECT id, title FROM book WHERE id > :min");
all.bind_int(":min", 0);
while (all.step()) { (void)all.int64(0); (void)all.text(1); }   // views: copy what must outlive step()
```

| `QSql*` | `dil::sql` |
| --- | --- |
| `QSqlDatabase::addDatabase("QSQLITE")` + `open()` | `Database::open(path[, Options])` |
| `QSqlQuery::prepare/bindValue/exec/next/value` | `Statement`: `bind_int/bind_text/...`, `exec()`, `step()`, `int64(col)`, `text(col)` |
| `transaction()/commit()/rollback()` | `Transaction` — rolls back unless `commit()` was reached; `begin()` inside one is a savepoint |
| `PRAGMA user_version` by hand | `user_version()`, committed with the transaction that sets it |
| `QSqlError` | `db.error()`, `stmt.failed()` |
| `QSqlTableModel` | none — fill a `VecModel<T>` |

Points to know:

- **A `Statement` that did not prepare is inert**: every call fails and reads
  give zeros, so a chain of calls can check once at the end.
- `open()` turns on what an app wants: **WAL** with `synchronous=NORMAL`,
  **foreign keys**, a **5 s busy timeout**. `Options` changes any of them.
- **A connection per thread**, opened on the thread that uses it. A `Database`
  is not to be shared without your own lock.
- Text/blob results are *views* valid until the next `step()`.
- `backup_to(dest)` copies through SQLite's online backup API (correct with WAL);
  `is_sqlite_file(path)` checks the header cheaply — use it before restoring a
  picked file, then check for a table only your schema has.
- **Cost:** opt-in with the `SQL` keyword — about 470 KB of arm64 code (a `sql`
  sample is ~1 MB stripped, a 578 KB APK against ~230 KB for `blank`). Without
  `SQL` there are zero SQLite symbols. SQLite 3.51.2 amalgamation is fetched on
  first configure, SHA-256 checked (`DIL_SQLITE_DIR` to use your own copy).
  Built `-Oz` with UTF-16, extension loading, shared cache, tracing,
  `EXPLAIN`, incremental blobs and SQL's `json_*()` functions **omitted**
  (`dil/sql/sqlite_defines.txt` lists them, one `-D` per line; delete a line to
  put a feature back). *A query using `json_extract` will fail on the phone.*
- Ported code that used `QSqlDatabase::database()` connection names has no
  equivalent; hold your `Database` in your own object.

## Declarative SQL: `.qry`

> **Status.** Everything below is built. The full language reference
> is [`docs/qry/`](../../../../docs/qry/README.md), with a one-page
> [quick reference](../../../../docs/qry/QUICK_REFERENCE.md). This section is the short version, for
> someone coming from `QSqlDatabase`.

`.qry` is the third of DIL's declarative front ends, alongside `.dil` and `.req`.
It's *close to an ORM in what it does for you* (rows in and out of your own
classes) but it is declarative wherever it can be and **never a query builder at
run time**. `dilc` links a host build of the same pinned SQLite, builds your
schema in memory at compile time, and **prepares every statement against it**: a
misspelled column, a wrong table, a syntax error or a wrong parameter count is a
compile error with file and line.

The problem it targets is the copy every ported app has: a 29-column
`from_current_row()` reading by index, the column list kept in a string beside
it, an `ON CONFLICT … DO UPDATE` per table, a `migrate()` with `PRAGMA
user_version` by hand.

```
// notes.qry
native {                                       // pasted into the generated header
#include <optional>
#include <string>
namespace app {
struct Note { int64_t id = 0; std::string body; int64_t pinned = 0; std::optional<std::string> tag; };
}
}

enum Sort { Newest, Oldest }

Database {
    id: notes
    Migration { version: 1
        sql: "CREATE TABLE note(id INTEGER PRIMARY KEY, body TEXT NOT NULL, pinned INTEGER NOT NULL DEFAULT 0)" }
    Migration { version: 2; sql: "ALTER TABLE note ADD COLUMN tag TEXT" }
}

Notes {                                        // a group: becomes namespace qry::Notes
    table: "note"

    Add {
        property string body                   // required (no default)
        property string tag: null              // optional
        require body != "" "a note needs some text"
        query: "INSERT INTO {{table}} (body, tag) VALUES ({body}, {tag}) RETURNING id"
        returns: scalar int
    }

    Count {
        property string tag: null
        query: "SELECT count(*) FROM {{table}} {{ tag != null ? 'WHERE tag = {tag}' : '' }}"
        returns: scalar int
    }

    Listed {
        query: "SELECT id, body, tag FROM {{table}} ORDER BY id"
        returns: list                          // std::vector of a struct dilc writes
    }

    // ---- statements dilc writes ----
    Save    { kind: insert;  entity: native "app::Note"; instance: n
              require n.body != "" "a note needs some text" }
    Recent  { kind: select;  entity: native "app::Note"
              property string tag: null
              where "tag = {tag}" when tag != null
              order: "id DESC"
              limit: 2 }
    Pin     { kind: update; property int id; property int pinned }
    DropTagged { kind: delete; property string tag; where "tag = {tag}"; limit: 1 }
}
```

Build it in:

```cmake
dil_android_app(SOURCES main.cpp DIL ui/main.dil QUERIES notes.qry)   # implies SQL; the preview gets them too
```

Use the generated classes from C++:

```cpp
#include "notes.qry.h"

dil::sql::Database db;  db.open(path);
const auto m = qry::notes::migrate(db);              // foreign-key-safe, versioned
if (!m.success) log(m.summary());

qry::Notes::Add add;
add.set_body("hello").set_tag("first");
auto a = add.run(db);                                // Outcome: success, failure, changes, last_rowid, scalar...

qry::Notes::Count count;
auto n = count.set_tag("first").run(db).scalar.value_or(-1);   // std::optional<T> scalar

app::Note note; note.body = "second";
qry::Notes::Save save;  save.run(db, note);          // note.id now holds the new rowid
```

### Core rules (built)

1. **`{x}` binds, `{{x}}` substitutes text.** `{userId}` becomes a bound `?N`
   parameter; `{{table}}` or `{{order}}` are written into the statement text.
   **This is the reverse of `.dil` strings**, where `{x}` writes text. The
   docs and the plan flag it loudly.
2. **A `{{ }}` holds any expression over the properties** and the text it yields
   may carry `{ }` binds, so a statement is assembled conditionally and a branch
   brings its own binds: `{{ userId != null ? 'AND user_id = {userId}' : '' }}`.
3. **The schema is known at build time** from the file: a table's creation via
   `Migration { version; sql }`, **or** a description of an existing table
   (`table users { column int id key; column string bio null }`) optionally
   compared with a `.db` or `.sql` `source:`. A mismatch fails the build unless
   the table says `force`. A query naming a table with neither is a compile
   error.
4. **Every property is typed; no default = required; `: null` = optional.**
   Unset optional binds NULL. `bytes` is a column type, not yet a property type.
5. **`require <condition> "<message>"`** and `map` are keyword lines — they can
   repeat; a setting that appears once is `name: value`. Conditions accept
   `not/and/or` (reserved in `.qry` only).
6. **Checked vs unchecked.** A hole is *checkable* when every text it can write is
   known at build time (a literal, an enum's names, `table`); every combination is
   prepared, capped at **64 variants**. A hole with free text makes the query
   *unchecked*: mapped by column name at run time, with a build **warning** that
   an `unchecked` line silences. `force` downgrades errors to warnings; `unchecked`
   silences warnings.
7. **Enums bind by the column's type**: the integer for an INTEGER column, the
   name for a TEXT one; `{x:int}` / `{x:text}` override where dilc can't tell.
8. **The `Database` block owns migrations and table descriptions**; every `.qry`
   in an app sees every `Database`; `database:` picks one. A table can't be both
   migrated and described. Migrations run with foreign keys off, in a
   transaction, with a `foreign_key_check` that fails only on violations the
   migration *added*. `VACUUM` / `PRAGMA journal_mode` in a migration is a
   compile error. Versions live in `PRAGMA user_version`, or
   `versions: table "dil_schema"` for a shared database.
9. **Ids** are optional and inferred from the block name (`GetPosts` →
   `getPosts`, `URLCache` → `urlCache`); unique across every `.qry` in the app;
   an explicit `id:` overrides. A string-keyed registry (`qry::run("getPosts",
   {...})`) exists, with `Failure::UnknownField` / `BadField`.
10. **`use <Block>`** takes another block's settings, properties, `require` and
    `map` lines; precedence: group defaults → each `use` in order → the block's
    own lines; chains capped at 8, cycles are errors.

### Rows into your classes (stage 2, built)

- `entity: native "app::Post"` — your own class — or none, and dilc writes a
  struct from the columns (needs a checked query; a column with no declared type
  needs an alias: `count(*) AS "n:int"`, `"top:real?"` for nullable).
- `map natural` (exact names, the default), `map natural camel` (`user_id` →
  `userId`), `map col -> member`, `map user_id -> userId on null 0`,
  `via "app::JsonList"` (a codec class with static `from_db` / `to_db`).
- `returns:` — `list` (default for rows), `one` (`std::optional<Row>`), `exists`,
  `scalar int|real|string|bool`, `changes`, `none`; and, instead of a row type for
  what was a `QVariantMap` / `QStringList` read loop, `map string -> string` (a
  settings table: `std::map`, the first two columns) or `list string` (the first
  column of each row).
- Members are found **by the C++ compiler**, as `.req`'s `DIL_REQ_GET` does. A
  read sets `set_x()`, else `setX()`, else the field; a write reads `x()`, the
  lowerCamel `userId()`, `isX()` / `getX()`, else the field. So a class ported from
  Qt with `setUserId()` / `getUserId()` and private members is filled from a
  `user_id` column with no `map` line. With `map natural` a column with no member is
  skipped without a word; with an explicit `map` line it's a C++ error; two setters
  (or getters) for one member is a C++ error too.
- Members are set in a fixed order: the natural pairings by column, then the
  explicit `map` lines as written. A Qt setter that resets other members
  (`setProfile()` clearing the time) goes first by making the others explicit lines.
- `entity: native "Profile" boxed` makes the rows `std::unique_ptr<Profile>`, for a
  Qt interface that handed out owned pointers (`QList<Profile*>`): `rows` moves
  straight into a `std::vector<std::unique_ptr<Profile>>`.
- Mapping is **by position** for a prepared, star-free, uniform query
  (straight-line code, no lookup) and **by name** otherwise (a `*` maps by name at
  run time, so a described table whose real database has more columns still
  reads right).
- A **statement cache** per connection: a checked query's forms are pinned;
  an unchecked query's go through an LRU of 32.
- `LEFT/RIGHT/FULL JOIN` makes every column of a generated struct optional.

### Generated statements (stage 3, built)

`kind: select | insert | update | upsert | delete` with no `query:`:

- `where "…" [when cond]` lines (AND-joined, each parenthesised), `where all`,
  `set "…"`, `order: "…"`, `limit:` / `offset:` (a number or an int property),
  `conflict: "a, b"` (defaults to the key; checked at build time against a
  unique index).
- `instance: n` / `instances: rows` — insert/upsert/update/delete from *your
  object's* members. An insert leaves out a column the database fills (a
  `default` column or the single INTEGER PRIMARY KEY) while the member holds its
  default, and writes the new rowid back. `instances:` runs the statement per row
  in one transaction (a savepoint if already in one): all or nothing, `changes`
  summed.
- Column-statement text lives in **one shared header**
  (`dil/sql/dil_sql_gen.h`), so the form dilc prepared at build time is exactly
  the text the phone runs.
- `limit:` on a delete/update uses `WHERE rowid IN (SELECT rowid … LIMIT ?)`.
- An instance can sit beside `where` / `set` / `order:` / `limit:`, whose SQL reads
  its members as `{row.member}`. An update or delete with an instance and no `where`
  finds its row by the key. `instances: notes as note` names the row, and
  `returning "id, created"` hands back what a write wrote. dilc warns when an insert
  leaves out a NOT NULL column with no default. ([chapter 7](../../../../docs/qry/07-generated-statements.md))

### Threads, models and the `Query` element (built)

- `run_async()` runs a query on a worker, one per database file, with its own
  connection, and calls `done` on the frame thread. `connection: per_thread` gives
  each thread its own connection, after one `qry::<db>::open(path)`.
  `into model "app::recent_posts()" key "id"` merges the rows into a model.
  ([chapter 9](../../../../docs/qry/09-threads-and-models.md))
- The **`Query` element in `.dil`**, mirroring `Request`: `dilc … --queries`,
  polled properties, `run()` / `cancel()`, a `QryFailure` enum. It runs on a
  `per_thread` Database, or on the app's own connection handed in with
  `qry::<db>::use(db)`. ([chapter 10](../../../../docs/qry/10-query-element.md))
- Ported: an app's `deck.qry`, another app, a third app, the Qt6 skeleton and
  an app. `samples/qry` is the sample.
- Deferred: relations (nested entities, joins into object graphs), a
  declarative `Transaction` block, queries that re-run on change, generating a
  `.qry` from an existing database.

Worked examples: `tests/qry-core/qry_test.qry`, `qry_map.qry` + `qry_entities.h`,
`qry_gen.qry` + `qry_gen_entities.h`, `qry_g2.qry`, `samples/qry`, and the
`qryapp`. Check `--dump-qry` for a block's resolved form.

## ZIP

`dil::zip::Archive` is a read-only reader: opening reads the central directory;
a member is read and inflated only when asked for (with CRC-32 checked). Stored
and deflated members; ZIP64 and prepended data understood. Encrypted members and
bzip2/LZMA/deflate64 are refused by name. `dil::zip::Writer` writes archives.

```cpp
dil::zip::Archive zip;
if (!zip.open(path)) return 0;                         // zip.error()
zip.read("META-INF/container.xml", container);
for (const dil::zip::Entry& e : zip.entries()) if (!e.is_dir) total += e.size;
```

## XML

`dil::xml::Reader` has `QXmlStreamReader`'s shape, so code ports across
line-for-line:

```cpp
dil::xml::Reader xml(container_xml);
while (!xml.at_end()) {
    if (xml.read_next() != dil::xml::Token::StartElement) continue;
    if (xml.name() == "rootfile") return std::string(xml.attribute("full-path"));
}
```

Non-validating; elements, attributes, text, CDATA, comments, PIs; predefined and
DOCTYPE-internal entities; namespaces (`name()` is the local name, `prefix()`,
`namespace_uri()`); UTF-8/16 and declared ISO-8859-1 / windows-1252 all
delivered as UTF-8. Malformed input yields token `Invalid` with line/column, and
everything before stays valid. Views point into the (borrowed) input until the
next `read_next()`. Nesting is capped at 1024, entity expansion at 8 MB per
token. **No writer, no DOM (`QDomDocument`).**

## PDF and documents

`PDFIUM` in CMake links PDFium (vendored, with its licences) for page rendering
in place of `QtPdf`. An app's port renders PDF pages through a *sized image
provider*, so a page is rasterised at the size it will be drawn (the reference
doesn't document a `PdfDocument` element). `DocumentPage` / `dil::doc` lay out reflowable book text
(EPUB/MOBI pages) with pictures through the image cache; see the reference's
"dil::doc and DocumentPage".

## Files and permissions

- `StandardPaths.standardLocations(...)`, `Qt.openUrlExternally`, `FileDialog`
  and `dil::platform::open_file / save_file / capture_photo` — chapter 9.
- Sharing / opening files with other apps needs the `FILE_PROVIDER` dex and a
  manifest `<provider>`; `samples/pickprobe` is the device check.
- Runtime permissions: `Platform.requestPermission("android.permission.CAMERA")`,
  answered by `Platform.hasPermission(...)` changing.
- There is no `QFile`/`QDir`/`QFileInfo`: use `<filesystem>`/`<fstream>` in your
  C++ (Android app-private storage is the app's internal path).

## Bluetooth: `dil::bt`

BLE central — scanning and a GATT client — on Android, Windows (WinRT), Linux
(BlueZ) and macOS/iOS (CoreBluetooth); Classic RFCOMM (an HC-05 serial link) on
Android only. The preview links a stub that answers `unsupported`, so screens
still run. The full guide is [`docs/BLUETOOTH.md`](../../../../docs/BLUETOOTH.md). An app that names none of it links none of it, its Java
included (`DilBluetooth.java` is a dex in `dil_bt_android.cpp`'s object). Add
`BLUETOOTH` to `dil_app()`: that Java is built only then, and an Android build
that uses `dil::bt` without it fails to link.

```cpp
#include "dil/bt/dil_bt.h"
using namespace dil::bt;

request_access([](bool granted) { ... });           // BLUETOOTH_SCAN + _CONNECT (12+), location before
on_power_changed([](Power p) { ... });
request_power_on();

ScanOptions so;  so.services = { "180d" };           // short UUIDs are the base UUID's
auto scan = Scan::start(so, [](const Advert& a) { /* address, name, rssi, services, manufacturer data */ },
                        [](const std::string& why) { /* "" when duration_ms ran out */ });

GattOptions go;  go.mtu = 247;
GattEvents ev;
ev.on_ready  = [] { /* connected, services() discovered */ };
ev.on_notify = [](const std::string& svc, const std::string& chr, const std::string& value) { ... };
ev.on_closed = [](const std::string& why) { /* "" for the device disconnecting */ };
auto dev = Gatt::connect(address, go, ev);
dev->subscribe("180d", "2a37", true, [](const Result& r) { });
dev->read("180a", "2a29", [](const Result& r) { /* r.value */ });
dev->write(svc, chr, bytes, WriteType::Default, done);

StreamEvents se;  se.on_data = [](const std::string& bytes) { ... };
auto link = Rfcomm::connect(address, {}, se);        // SPP by default; `secure` pairs first
link->send("AT\r\n");
```

| Qt Bluetooth | `dil::bt` |
| --- | --- |
| `QBluetoothDeviceDiscoveryAgent` | `Scan::start` |
| `QLowEnergyController`, `QLowEnergyService`, `QLowEnergyCharacteristic` | `Gatt::connect` → a device with `read/write/subscribe` by service+characteristic UUID |
| `QBluetoothSocket` (RFCOMM) | `Rfcomm::connect` |
| `QBluetoothLocalDevice` | `on_power_changed`, `request_power_on`, `paired()` |

Rules: every callback runs on the frame thread, never inside the call that caused
it. The `shared_ptr` a start/connect returns keeps it alive — **dropping it closes
it**, and after `close()` no callback of it runs. GATT operations queue (Android
runs one at a time and silently drops the rest) and each `done` fires exactly
once: with the answer, `timed out`, or `disconnected`. Android's status 133 on
connect is retried; failures carry Android's status text. Before Android 12 a
scan needs location on (`scan_needs_location_on()` tells you). The manifest is the
app's (`samples/btprobe/AndroidManifest.xml` has the permission set by Android
version).

`dil::bt::Link` sits above these for "one particular kind of gadget behind a
remembered address" (used by the roaster and synth ports), and `dil::bt::fake`
is a fake peripheral for tests. `samples/btprobe` exercises the whole API.

## Audio

`dil::audio` (the reference's "Audio" section) is opt-in: `dil_app(... AUDIO)`,
with `mp3`, `ogg`, `flac` and `record` after it for what the app uses. WAV is
always read. The QtMultimedia mapping:

| Qt | DIL | notes |
| --- | --- | --- |
| `MediaPlayer { source; onPlaybackStateChanged }` | the same, `MediaPlayer { }` | Qt 6's names and numbers: `playbackState`, `mediaStatus`, `error`, `setPosition()` |
| `audioOutput: AudioOutput { volume: v; muted: m }` | `volume: v; muted: m` on the player | qt2dil folds the `AudioOutput` in |
| `MediaPlayer.loops: MediaPlayer.Infinite` | the same | |
| `SoundEffect { source; play() }` | the same | each `play()` overlaps the last, as QSoundEffect's do |
| `QMediaPlayer::setSource(QUrl)` | `dil::audio::Player::open(path)` | a file or an asset; no network sources |
| `QAudioSink::start(QIODevice*)` (push) | `dil::audio::Out::open(options, render)` (pull) | the callback fills float frames on the audio thread |
| `QAudioSource` | `dil::audio::In::open(options, capture)` | needs `AUDIO record` and the microphone permission |
| `QMediaCaptureSession` + `QMediaRecorder` | `AudioRecorder { outputLocation; record() }` | WAV only |
| `QAudioDevice`, device lists | none | the default device, followed when it changes |
| `QVideoSink`, `VideoOutput` | none | no video |

Android's audio focus is asked for on `play()`; `onFocusLost(transient,
canDuck)` and `onFocusGained` say what the system decided, and nothing pauses by
itself. An app's engine plays through `dil::audio::Out` (its
`src/sink_dil_audio.cpp`), which is the model for porting a C++ engine written
against a blocking-write sink.
