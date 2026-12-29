# C++ for DIL

DIL screens are written in `.dil`; everything behind them — data, files,
devices, the network — is C++. This guide is two things:

1. **The C++ you need**, for someone who has written a little code in another
   language but no C++ (or not for a long time). Only the parts a DIL app
   uses, explained through DIL's own APIs.
2. **Every place C++ and DIL meet**: what dilc generates, how C++ reaches a
   screen and how a screen reaches C++.

If you already know modern C++, skip to [Part 2](#part-2--where-c-and-dil-meet).

| | |
| --- | --- |
| **New to DIL?** | start with the [beginners' guides](beginners/README.md); [Talking to C++](beginners/06-talking-to-cpp.md) is the short version of Part 2 |
| **The reference** | [`dil/README.md`](../dil/README.md): [Native C++](../dil/README.md#native-c), [The framework](../dil/README.md#the-framework), [Using a component](../dil/README.md#using-a-component) |
| **Checked** | every block marked `cpp checked` here is compiled against DIL's real headers by `tests/guide-beginners/beginners-docs-test.ps1`; the `.dil` blocks are compiled by dilc |

## Contents

**Part 1 — The C++ you need**

1. [Files: headers, sources and includes](#1-files-headers-sources-and-includes)
2. [Types and values](#2-types-and-values)
3. [Functions and references](#3-functions-and-references)
4. [Lambdas: functions you pass around](#4-lambdas-functions-you-pass-around)
5. [Lifetime: who owns what](#5-lifetime-who-owns-what)
6. [Errors are values](#6-errors-are-values)
7. [Threads](#7-threads)

**Part 2 — Where C++ and DIL meet**

8. [What dilc generates](#8-what-dilc-generates)
9. [The entry point](#9-the-entry-point)
10. [From the screen to C++: bind, native functions, native blocks](#10-from-the-screen-to-c-bind-native-functions-native-blocks)
11. [From C++ to the screen: setters, globals, callbacks](#11-from-c-to-the-screen-setters-globals-callbacks)
12. [Models: rows that C++ owns](#models-rows-that-c-owns)
13. [Timers and the frame thread](#13-timers-and-the-frame-thread)
14. [Your own classes in a .dil: native types, objects and elements](#14-your-own-classes-in-a-dil-native-types-objects-and-elements)
15. [Building: where C++ files go](#15-building-where-c-files-go)
16. [Common mistakes](#16-common-mistakes)

---

# Part 1 — The C++ you need

## 1. Files: headers, sources and includes

C++ code lives in two kinds of file:

- a **header** (`.h`) says what exists: "there is a function
  `int with_tax(int, int)`", "there is a class `Library`";
- a **source** (`.cpp`) holds the code itself.

Other files use something by **including** its header:

```cpp
// prices.h
#pragma once                       // include this file only once, however often it is named

int with_tax(int cents, int percent);
```

```cpp
// prices.cpp
#include "prices.h"

int with_tax(int cents, int percent)
{
    return cents + cents * percent / 100;
}
```

`#include "dil/net/dil_net.h"` is how you use a DIL module: every module's
header is under `dil/<module>/`, and each beginners' guide names it.

**Namespaces** group names so that two libraries can both have a `Request`.
DIL's own are `dil::net`, `dil::json`, `dil::sql` and so on; dilc puts your
screens in `ui`. `dil::net::get` is "the `get` in `dil::net`". Put your own
code in a namespace of its own (`app::`, `myapp::`) for the same reason.

## 2. Types and values

C++ is **typed**, like DIL: each variable has one type, fixed when it is
declared.

```cpp checked
#include <string>
#include <vector>

void types()
{
    int count = 3;                              // a whole number (32 bits)
    double price = 19.90;                       // a number with a fraction
    bool done = false;
    std::string name = "Ada";                   // text, or any bytes
    std::vector<int> scores = { 3, 5, 8 };      // a list that can grow
    auto total = count * price;                 // auto: the type of what it is given (double)

    scores.push_back(13);                       // append
    name += " Lovelace";                        // strings join with +
    for (int s : scores)                        // for each element
        total += s;
    printf("%s %d %zu %d %f\n", name.c_str(), count, scores.size(), (int)done, total);
}
```

What each DIL type is in C++ — what you will see in generated code:

| DIL | C++ |
| --- | --- |
| `int` | `int` |
| `real` | `double` |
| `bool` | `bool` |
| `string` | `std::string` (UTF-8) |
| `color` | `dil::Color` |
| `list<T>` | `std::vector<T>` |
| `struct Person { ... }` | `struct Person` in namespace `ui`, with `==` |
| `enum Mood { ... }` | `enum class Mood : int` in namespace `ui` |
| `point`, `size`, `rect` | `dil::Point`, `dil::Size`, `dil::Rect` (`width`/`height` are `w`/`h`) |
| `model<T>` | `dil::Model<T>*` |

A few C++ habits to know:

- `std::string` holds **bytes**, so it also carries binary data (a file, an
  encrypted blob) — DIL's APIs use it that way.
- `int64_t` (from `<cstdint>`) is a 64-bit whole number: database ids,
  milliseconds since 1970.
- `(int)x` converts `x` to an `int`, cutting off the fraction.
- `printf("%s", name.c_str())` prints; `%d` an int, `%f` a double, `%s` a
  string's `c_str()`.
- To build text from values, `dil::fmt` (`dil/runtime/dil_fmt.h`) is written
  the way a `.dil` writes one, and its values are checked when it is compiled:
  `dil::fmt("{} of {}", done, total)` is `"3 of 12"`, `dil::fmt("{:.1} MB", mb)`
  is `"12.5 MB"`. It takes the place of `std::to_string(a) + " of " + ...` and
  of `snprintf` into a buffer.
- The everyday string operations are `dil::text`
  (`dil/runtime/dil_text.h`): `trimmed(s)`, `split(s, ',')`, `join(parts, ", ")`,
  `lower(s)`, `starts_with(s, "http")`, `replaced(s, a, b)`, `to_int(s, n)`.
  They take and return ordinary `std::string`s, so there is nothing to convert.
- Files are `dil::fs` (`dil/runtime/dil_fs.h`): `fs::read_file(path, text)`,
  `fs::replace_file(path, text)`, `fs::list(folder)`, `fs::make_folders(path)`,
  `fs::join(folder, name)`. A path is a UTF-8 `std::string` on every platform,
  and a call that fails answers `false` and says why.
- A struct a `.dil` declares goes to JSON and back by its fields' names:
  `dil::json::write(contact).dump()` and `dil::json::read(value, contact)`
  (`dil/json/dil_json_struct.h`).
- DIL's own string functions -- `dil::str_trim`, `str_split`, `str_join`,
  `str_replace_all`, `str_starts_with` and the rest a `.dil` has -- are in
  `dil/runtime/dil_builtins.h`, for C++ to call too; they count and cut in
  code points, as a `.dil` does.

## 3. Functions and references

```cpp checked
#include <string>
#include <vector>

// const std::string& : "the caller's string itself, which I promise not to change".
// No copy is made, and the compiler holds me to the promise.
int count_words(const std::string& text)
{
    int words = 0;
    bool in_word = false;
    for (char ch : text)
    {
        const bool letter = ch != ' ' && ch != '\n';
        if (letter && !in_word)
            ++words;
        in_word = letter;
    }
    return words;
}

// std::vector<int>& (no const): the caller's list, which this changes.
void double_all(std::vector<int>& xs)
{
    for (int& x : xs)                 // int& : each element itself, not a copy
        x *= 2;
}
```

The rule of thumb DIL's own headers follow:

- small values (`int`, `double`, `bool`) are passed as they are;
- bigger ones you only read (`std::string`, `std::vector`, structs) as
  `const T&`;
- ones the function fills in or changes as `T&`.

So `bool dil::json::parse(const std::string& text, Value& out, Error* err)`
reads `text`, fills `out`, and fills `*err` when you give it one. A `T*`
(pointer) parameter is usually "optional": pass `nullptr` for "I do not care".

## 4. Lambdas: functions you pass around

DIL's modules never make you wait: you give them a function to call when the
answer is ready. That function is usually a **lambda** — a function written
in place:

```cpp checked
void lambdas()
{
    auto twice = [](int x) { return x * 2; };      // a function with no name
    printf("%d\n", twice(21));                     // 42

    dil::net::get("https://example.com/", [](const dil::net::Response& r) {
        printf("%s\n", r.summary().c_str());       // runs later, when the answer comes
    });
}
```

The `[ ]` is the **capture list**: which of the surrounding variables the
lambda can use. This matters, because the lambda usually runs *after* the
function that made it has returned:

```cpp checked
void captures()
{
    std::string label = "status";
    int attempt = 1;

    // [label, attempt]: copies, taken now. Safe: the lambda owns its copies.
    dil::net::get("https://example.com/", [label, attempt](const dil::net::Response& r) {
        printf("%s (try %d): %s\n", label.c_str(), attempt, r.summary().c_str());
    });

    // [&label] would capture a *reference* to `label`, which no longer exists
    // when the answer arrives: a crash, or garbage. Never capture by reference
    // in a callback that runs later.
}
```

The rule: **in a callback, capture by value** (`[x]`, `[x, y]`, or `[=]` for
everything used). To reach a screen, capture a pointer to it — a screen lives
as long as the app, so the pointer stays good:

```dil
native {
#include "dil/net/dil_net.h"
}

Status : Column {
    property string status: ""

    function check() native {
        auto* screen = &self;                   // a pointer to this screen
        dil::net::get("https://example.com/", [screen](const dil::net::Response& r) {
            screen->set_status(r.summary());     // -> : a member, through a pointer
        });
    }

    Button { text: "Check"; onClicked: { check() } }
    Text { text: status }
}
```

## 5. Lifetime: who owns what

C++ has no garbage collector. Every object is destroyed at a definite moment,
and using it after that is a bug. Three cases cover DIL apps:

**A local variable** lives until the closing `}` of its block.

**A `std::unique_ptr<T>`** owns one object, alone; when the pointer goes, the
object goes. `dil::dyn::build()` hands you a tree this way.

**A `std::shared_ptr<T>`** is shared ownership: the object lives while any
copy of the pointer does. DIL uses it for things that stay running — a
Bluetooth scan or connection:

```cpp checked
#include "dil/bt/dil_bt.h"

std::shared_ptr<dil::bt::Scan> g_scan;   // a global: lives as long as the program

void scan()
{
    dil::bt::ScanOptions so;
    // Keep the result: the scan runs exactly as long as this pointer is held.
    g_scan = dil::bt::Scan::start(so,
        [](const dil::bt::Advert& a) { printf("%s\n", a.name.c_str()); },
        [](const std::string& why) { printf("ended: %s\n", why.c_str()); });
}

void stop() { g_scan.reset(); }          // dropping it stops the scan
```

The same idea, under other names: a `dil::net::Handle` (a request), a
`dil::audio::Out` (a sound stream), a `dil::process::Process` (a program).
**If you do not keep it, it stops** (or, for `dil::net`, you can no longer
cancel it). Store it in a member or a global.

Screens are owned by DIL: `app.run<ui::Main>()` builds the screen and keeps
it for the life of the app.

## 6. Errors are values

DIL is built **without C++ exceptions** (`-fno-exceptions`) and without
run-time type information (`-fno-rtti`), which keeps apps small. So nothing in
DIL throws; a call that can fail tells you so in what it returns:

```cpp checked
#include "dil/sql/dil_sql.h"

bool open_store(dil::sql::Database& db, const std::string& path)
{
    if (!db.open(path.c_str()))                         // false: it failed...
    {
        printf("cannot open %s: %s\n", path.c_str(), db.error().c_str());   // ...and here is why
        return false;
    }
    return true;
}

void parse_it(const std::string& text)
{
    dil::json::Value v;
    dil::json::Error err;
    if (!dil::json::parse(text, v, &err))
        printf("%s\n", err.summary().c_str());          // "3:17: expected ',' or '}'"
}
```

The patterns: a `bool` plus an `error()`; a result struct with `ok()`,
`success` or `failed()` and a `message`; or a default value (`dil::json`'s
`to_int(-1)`). Your own code should follow suit: do not use `throw`, `try` or
`dynamic_cast` (they do not compile in the app).

## 7. Threads

A **thread** runs code at the same time as other code. A DIL app has one
thread that matters most, the **frame thread**: it runs every binding,
handler and screen update. Two rules keep an app correct:

1. **Only the frame thread touches screens and globals.**
2. **Slow work goes elsewhere**, so the frame thread keeps drawing.

DIL's modules already follow them: a network answer, a Bluetooth notification,
a process's output — every callback arrives on the frame thread. For a thread
of your own, `dil::post()` hands work back:

```cpp checked
#include "dil/runtime/dil_after.h"
#include <thread>

int slow_count(const std::string& path);   // yours: takes seconds

void count_in_background(const std::string& path)
{
    std::thread([path] {                    // a new thread; `path` copied in
        int n = slow_count(path);           // slow, off the frame thread
        dil::post([n] {                     // back on the frame thread, next frame
            screen.set_count(n);            // now it is safe to touch the screen
        });
    }).detach();                            // let it run on its own
}
```

That pattern -- a thread, the slow work, a `dil::post()` back -- is one call,
`dil::async` (`dil/runtime/dil_async.h`): the first function runs on a
background thread, the second on the frame thread with what the first returned.

```cpp
#include "dil/runtime/dil_async.h"

void count_in_background(const std::string& path)
{
    dil::async([path] { return slow_count(path); },     // off the frame thread
               [](int n) { screen.set_count(n); });     // back on it
}
```

Given an owner first -- `dil::async(this, work, done)`, the owner a
`dil::Receiver` or a component -- `done` is not called once the owner has gone,
which is the usual way a callback comes to touch something that no longer
exists. Work that reports as it goes posts through a `dil::Alive` member
instead (`alive_.post([this, i] { set_progress(i); })`), dropped the same way.

For a steady stream of background work, `dil::SerialWorker`
(`dil/runtime/dil_worker.h`) is one thread with a queue: `io.post(task)` runs
tasks in order on it, and `dil::async(io, work, done)` does the same with an
answer. Do not share one `dil::sql::Database` between threads:
open one per thread.

Data that two threads both touch goes in a `dil::Guarded<T>`
(`dil/runtime/dil_guarded.h`), a value with its lock: `stats.with([&](Stats&
s) { s.done += 1; })` runs with the lock held, `stats.get()` is a copy, and
`inbox.take()` empties a queue in one step. The value cannot be reached
without the lock, so there is no `lock_guard` to forget.

---

# Part 2 — Where C++ and DIL meet

## 8. What dilc generates

For every `.dil` file, dilc writes `<file>.dil.h` and `<file>.dil.cpp`. For
this component:

```dil
struct Person { name: string, age: int }
enum Mood { Happy, Sad }

Profile : Column {
    property int    visits: 0
    property real   score: 1.5
    property string title: "Hi"
    property list<string> tags: []
    property Person who
    property Mood   mood: Mood.Happy
    readonly property int twice: visits * 2

    signal picked(int which)
    function bump() { visits += 1 }
}
```

the header declares (abridged):

```cpp
namespace ui {

enum class Mood : int { Happy = 0, Sad = 1 };

struct Person
{
    std::string name{};
    int age = 0;
};

class Profile final : public dil::Component
{
public:
    int visits() const;                        // a getter per property...
    void set_visits(int v);                    // ...and a setter, which updates the screen
    double score() const;
    void set_score(double v);
    const std::string& title() const;
    void set_title(const std::string& v);
    const std::vector<std::string>& tags() const;
    void set_tags(const std::vector<std::string>& v);
    const Person& who() const;
    void set_who(const Person& v);
    Mood mood() const;
    void set_mood(Mood v);
    int twice() const;                         // readonly: no setter

    dil::SignalRef<int> picked_signal() const;   // listen to a signal: connect(...)
    void emit_picked(int a0);                    // raise it

    void fn_bump(...);                         // functions are fn_<name>
};

} // namespace ui
```

The parts you use from C++: **getters** (`visits()`), **setters**
(`set_visits()`), **`<signal>_signal()`** and **`emit_<signal>`**. Always change
a property through its setter: that is what marks everything that depends on
it to be recomputed.

It is also what wakes the component. A component with nothing to recompute
*rests*: its holder leaves it out of the frame's recompute until something marks
it, and a component in a page that is not shown leaves out its sync as well
while no global and no scale has changed (`dil::Wake`, `dil/README.md`). A
setter, a global's setter, a model's `changed()`/`inserted()`, and creating
into it all mark it. Writing a generated class's members directly — its
`title_` field, or an element's fields through its members — marks nothing:
the component may go on showing, and computing from, what it had. A field of a
runtime element that has no binding (a `ListView`'s `cache_buffer` written from
C++) is different: the runtime reads those itself.

## 9. The entry point

Every app has one C++ entry point, the same on every platform:

```cpp
#include "dil/app/dil_app.h"
#include "main.dil.h"

int dil_main(dil::Application& app)
{
    // Once, before the first frame: open the database, register image
    // providers, set globals from saved state.
    app_setup();

    // Build the screen and run until the app closes.
    return app.run<ui::Main>();
}
```

`run()` takes an optional lambda called at the top of every frame drawn
(`app.run<ui::Main>([](dil::Application& a) { ... })`). While it runs,
`app.screen_as<ui::Main>()` is the screen, so C++ can call its setters.

## 10. From the screen to C++: bind, native functions, native blocks

**A `native { }` block** at the top of a `.dil` is C++ pasted into the
generated code. It is where your header is included:

```dil
native {
#include <string>
namespace app {
inline int unread = 0;
inline std::string greeting(const std::string& name) { return "Hello, " + name; }
}
}

Inbox : Column {
    // bind: read this C++ expression every frame drawn; update when it changes.
    property int unread: 0 bind "app::unread"

    property string name: "Ada"
    property string line: ""

    // A native function: its body is C++. `self` is this component.
    function greet() native {
        self.set_line(app::greeting(self.name()));
    }

    // One a binding calls must list what it reads, and is const.
    function initials() -> string reads(name) native {
        return self.name().empty() ? std::string() : self.name().substr(0, 1);
    }

    Text { text: "{unread} unread" }
    Text { text: "{initials()}: {line}" }
    Button { text: "Greet"; onClicked: { greet() } }
}
```

Inside a native body:

| name | is |
| --- | --- |
| `self` | the component: `self.name()` reads, `self.set_line(v)` writes, `self.emit_x(...)` raises a signal |
| an element's id | that element, as its runtime type (`list` is a `dil::ScrollView&`) |
| the parameters | by their `.dil` names |

`reads(...)` matters: dilc cannot see inside C++, so a native function used
in a binding must say which properties it reads, and the binding is
recomputed exactly when one of them changes. Without the list, a native
function may only be called from handlers.

A C++ error inside a native body is reported at its line in the `.dil` file.

**A function that is a C++ function.** Most native functions only pass their
parameters on: `function cancel(id: int) native { app::jobs::cancel(id); }`.
Name the C++ function instead of writing the call, or name the namespace once
for a whole global and leave the bodies out:

```dil fragment
global Jobs native "app::jobs"
{
    function cancel(id: int)                                   // app::jobs::cancel(id)
    function isRunning(id: int) -> bool reads()                // a binding may call it
    function resume(id: int) native "app::jobs::resume_cut"    // another name
}
```

Each is a direct call, as if written by hand; a mismatch between the two
signatures is a compile error at the `.dil` line.
`native "app::jobs::{snake}"` calls `next_name` for `nextName`, and
`native "app::store().{name}"` a member of an object
([the reference](../dil/README.md#globals-over-c-functions)).

## 11. From C++ to the screen: setters, globals, callbacks

**Setters on the screen.** From `dil_main`'s per-frame lambda, or from any
callback holding a pointer to the screen:

```cpp
ui::Main& main = app.screen_as<ui::Main>();   // a reference; only once run() has built it
main.set_title("Inbox");
```

**Globals** are the simpler path for app-wide state: every screen that reads
`Session.user` follows `ui::Session::set_user(...)`, with no pointer needed:

```dil
global Session {
    property string user: ""
    property bool   online: false
}

Header : Row {
    Text { text: Session.online ? "Signed in as {Session.user}" : "Offline" }
}
```

```cpp
ui::Session::set_user("ada");    // static: no object needed
ui::Session::set_online(true);
```

**Signals heard in C++.** `<signal>_signal()` connects as `connect` does
(`dil/runtime/dil_signal.h`): any number of listeners, a lambda with captures
or a member function, one that takes only the first arguments, and a
`dil::Connection` back to disconnect it. The connection goes when the screen
does, or when a `dil::Receiver` it belongs to does:

```cpp
struct Basket : dil::Receiver { int picks = 0; void pick(int) { picks += 1; } };
Basket basket;

screen->picked_signal().connect([](int which) { printf("picked %d\n", which); });
screen->picked_signal().connect(&basket, &Basket::pick);   // dropped when basket goes
```

A global's signal is the same: `ui::Session::loggedOut_signal().connect(...)`.
Your own C++ classes declare theirs as `dil::Signal<Args...>` members.

**State that C++ holds.** When the truth lives in your C++ and the screens
only show it, let the global read it instead of copying it across field by
field:

```dil fragment
global Sync native "app::sync"
{
    property bool running read              // app::sync::running()
    property int  total read                // app::sync::total()
    signal finished(ok: bool) native        // app::sync::finished, a dil::Signal<bool>
}
```

```cpp
ui::Sync::attach();     // once, in dil_main: connects the signals and reads the properties
ui::Sync::refresh();    // after the state changed: reads them again; what moved updates the screens
```

`refresh()` is every `set_...()` you would have written, and a property that
did not change costs nothing further
([the reference](../dil/README.md#globals-over-c-functions)).

**Doing it later.** A setter may be called between frames (from a network
callback, a timer); the change is drawn in the next frame, which DIL asks for
by itself.

## Models: rows that C++ owns

A screen shows a list that C++ fills through a `model<T>` property. The
easiest model is `dil::VecModel<T>`, which announces its own changes:

```dil
native {
#include "dil/runtime/dil_model.h"
namespace app { dil::Model<ui::Contact>* contacts(); }
}

struct Contact { name: string, phone: string }

People : Item {
    property model<Contact> contacts bind "app::contacts()"

    ListView {
        id: list
        anchors.fill: parent
        model: contacts
        delegate: ItemDelegate { width: list.width; text: "{model.name}  {model.phone}" }
    }
}
```

```cpp
#include "dil/runtime/dil_model.h"
#include "people.dil.h"

namespace app {

dil::VecModel<ui::Contact> g_contacts;
dil::Model<ui::Contact>* contacts() { return &g_contacts; }

void load()
{
    ui::Contact c;
    c.name  = "Ada";
    c.phone = "555-0100";
    g_contacts.append(c);      // the ListView shows a new row
    g_contacts.remove(0);      // and removes it
}

} // namespace app
```

The model must outlive the screens that show it (a global, as here, does).
For rows that live elsewhere — a database cursor, a big array — derive from
`dil::Model<T>`, implement `count()` and `row(i)`, and call `inserted()`,
`removed()`, `changed()` after each change: see
[A model from C++](../dil/README.md#a-model-from-c).

## 13. Timers and the frame thread

`dil/runtime/dil_after.h` is the C++ side of a `Timer`:

```cpp checked
#include "dil/runtime/dil_after.h"

dil::TimerHandle g_tick;

void start_polling()
{
    g_tick = dil::every(60000, [] { printf("a minute passed\n"); });   // every 60 s
    dil::after(0, [] { printf("next frame\n"); });                      // once, soon
}

void stop_polling() { g_tick.cancel(); }
```

Both run on the frame thread, so they may touch screens. An idle app sleeps
until the next one is due.

## 14. Your own classes in a .dil: native types, objects and elements

When a C++ class should appear in a `.dil` as if it were part of the
language — declare it at file scope:

- **`native type`** — a pointer to an object your app owns, passed around
  through properties and functions.
- **`native object`** — an object the component creates and destroys, with
  properties (your getters and setters), functions and signals. Write it like
  an element: `ProfileModel { id: model }`, then `model.load(7)`.
- **`native element`** — a visible element your class paints with
  `dil::Painter` (a painter's everyday calls).

```dil fragment
native object Counter class "app::Counter" header "counter.h"
{
    property int value read value write setValue
    function reset()
    signal overflowed()
}
```

The details, with the class shapes each needs, are in
[Native elements, native objects and native types](../dil/README.md#native-elements-native-objects-and-native-types).

## 15. Building: where C++ files go

List your `.cpp` files under `SOURCES`; headers are found from the app's
folder:

```cmake
dil_app(
    SOURCES  main.cpp src/store.cpp src/sync.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src)     # for the preview's build of native blocks
```

DIL compiles as **C++17**, with `-fno-exceptions` and `-fno-rtti` on the
device, and optimises for size. The desktop preview builds the same code with
the host's compiler; `PREVIEW_HARNESS` adds `.cpp` files only the preview
needs (fake data, for instance).

## 16. Common mistakes

| symptom | cause |
| --- | --- |
| a crash in a callback, or garbage text | a lambda captured a local by reference (`[&]`) and ran after the function returned: capture by value |
| a crash when a slow answer arrives after its page was closed | the callback's object was gone: `dil::async(owner, ...)`, `connect(owner, ...)` or a `dil::Alive` member drop the answer instead |
| a scan, sound, process or request stops at once | the handle `start`/`open`/`connect` returned was not kept |
| the screen does not update | a value was changed some way other than its setter (`self.set_x()`, `ui::Global::set_x()`), a native function used in a binding has no `reads(...)`, or a global's `read` properties were not read again (`ui::Global::refresh()`) |
| a random crash under load | a screen or global was touched from another thread: go through `dil::post()` |
| `cannot use 'throw' with exceptions disabled` | DIL builds without exceptions: return a `bool` or a result struct |
| `undefined reference to dil::...` | a module needs a word in `dil_app()` (`SQL`, `PROCESS`, `BLUETOOTH`, ...): the module's guide names it |

## Where next

- [Talking to C++](beginners/06-talking-to-cpp.md) — the short version, for a
  first screen
- [State and data flow](STATE_AND_DATA_FLOW.md) — where state should live in
  a growing app
- [Creating an app](CREATING_AN_APP.md) — a complete app, C++ and all
