# Creating an app with DIL

This guide builds one app from an empty folder to something you could ship: a
habit tracker called **Habits**. Each step adds one idea to the step before it,
so by the end you will have seen how a DIL app is laid out, how data gets from
C++ to the screen and back, and the habits that keep a DIL codebase easy to
change.

<p align="center"><img src="images/creating-an-app/final-home.png" width="300" alt="The finished Habits app: a quote card, three habits with check boxes and streaks, and a New habit button"></p>

| | |
| --- | --- |
| **The finished app** | [`samples/habits`](../samples/habits) — build it, run it, read it |
| **Every step as it was** | `tools/docs-guides/creating-an-app/step1` … `step9`, each a complete copy of the app at the end of that step |
| **The reference** | [`dil/README.md`](../dil/README.md) — every element and option this guide mentions is specified there |

What you need: the repository's toolchain set up as
[`docs/BUILD_ENVIRONMENT.md`](BUILD_ENVIRONMENT.md) describes (the Android SDK
and NDK, and Visual Studio for the desktop preview). No phone is needed until
you want to see the app on one.

## Contents

1. [What a DIL app is](#1-what-a-dil-app-is)
2. [Step 1 — A project from nothing](#2-step-1--a-project-from-nothing)
3. [Step 2 — Components, callbacks and state that survives](#3-step-2--components-callbacks-and-state-that-survives)
4. [Step 3 — Moving the data into C++](#4-step-3--moving-the-data-into-c)
5. [Step 4 — Keeping it: SQLite through a `.qry`](#5-step-4--keeping-it-sqlite-through-a-qry)
6. [Step 5 — Pages and routes](#6-step-5--pages-and-routes)
7. [Step 6 — Time, threads and the platform](#7-step-6--time-threads-and-the-platform)
8. [Step 7 — The network: a `.req`](#8-step-7--the-network-a-req)
9. [Step 8 — Tests](#9-step-8--tests)
10. [Step 9 — Other languages](#10-step-9--other-languages)
11. [Architecture: the rules of thumb](#11-architecture-the-rules-of-thumb)
12. [Common mistakes](#12-common-mistakes)
13. [Where to go next](#13-where-to-go-next)

---

## 1. What a DIL app is

Five facts shape everything else in this guide. Keep them in mind and most of
DIL's rules stop looking arbitrary.

**1. `.dil` files are compiled, not interpreted.** `dilc`, the DIL compiler,
turns every `.dil` file into a C++ header and source at build time. Each
component becomes a C++ class, each property a member with a getter and a
setter, each function a method. There is no interpreter, no JavaScript engine
and no reflection on the device. A mistake that a scripting UI would show you
at run time — a misspelt property, a string where a number belongs, a call to
a function that does not exist — is a build error here, with a file and a line.

**2. The language is statically typed.** A property is an `int`, a `real`, a
`bool`, a `string`, a `color`, an enum, a struct, a `list<T>`, a `model<T>`
and so on, and it stays that type. Functions have typed parameters and return
types (dilc can infer them, but writing them is the house style). This is why
the C++ side can trust the shapes it receives: a `struct HabitInfo` in a
`.dil` *is* a `ui::HabitInfo` in C++, field for field.

**3. Bindings are worked out at build time.** When you write
`text: "{app.doneCount} done"`, dilc records that this text depends on
`doneCount`. At run time, setting `doneCount` sets one bit, and only the
bindings that read it are recomputed — in the same frame. Nothing is
re-evaluated "just in case". The flip side: dilc must be able to *see* what a
binding reads, which is why C++ called from a binding must declare what it
reads (`reads(...)`), and why a binding may not change anything (only handlers
write).

**4. There is one thread for everything the UI does.** Bindings, handlers,
timers, network callbacks and model notices all run on the frame thread. Work
of your own on another thread hands its result back with `dil::post()`. There
are no locks to take around UI state because no other thread is allowed to
touch it.

**5. An idle app draws nothing.** DIL renders on demand: a frame is drawn when
input arrives, when something animates, when a timer falls due, or when C++
says something changed. A screen that sits still costs no CPU. C++ that changes
what is shown from *outside* a frame has to say so — the mechanisms in this
guide (`dil::post`, model notices, global setters) do that for you.

And the shape of the files, which the rest of the guide fills in:

```
samples/habits/
├── CMakeLists.txt         which files make the app, and which DIL modules it opts into
├── AndroidManifest.xml    the Android package, label and permissions
├── WindowsManifest.json   … and the same for Windows, Linux, macOS, iOS
├── main.cpp               the C++ entry point: dil_main()
├── ui/                    the screens: .dil files, and routes.nav
├── src/                   the app's own C++, and the declared .qry / .req files
├── i18n/                  translations (.po)
└── tests/                 the app's tests, on DIL Test
```

The guide follows a layering that every larger DIL app has arrived at:

```
┌──────────────────────────────────────────────┐
│  screens (.dil)                              │  what is shown, and what was asked
│    read globals and models; call functions   │
├──────────────────────────────────────────────┤
│  globals.dil + bridge (.cpp)                 │  the contract between the two sides
│    global properties, native functions,      │
│    dil::Model<T>s, global signals            │
├──────────────────────────────────────────────┤
│  the app's C++ (store, engine, rules)        │  what is true; no DIL types at all
│    .qry / .req declared beside it            │
└──────────────────────────────────────────────┘
```

You do not need all three layers on day one. Step 1 and step 2 are screens
alone; step 3 is where the C++ arrives, and you will see why.

---

## 2. Step 1 — A project from nothing

`samples/blank` is the template every DIL app starts from. Copying it and
renaming four things is genuinely all a new app takes; this section writes the
files out in full so you know what each line is for.

### The files

**`CMakeLists.txt`** says what the app is made of:

```cmake
cmake_minimum_required(VERSION 3.22)
project(habits CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/ui/habits.dil)
```

- `include()` (not `add_subdirectory()`) brings DIL in *as a framework*: it
  defines `dil_app()` and builds `dilc` for the host. The path is the only
  thing tying the app to the DIL tree; the app folder itself can live anywhere
  (`build.ps1 -Project <dir>`).
- `dil_app()` is one call for every platform. Under the Android toolchain it
  makes `libmain.so` for a `NativeActivity`; on Windows an `.exe`; on Linux and
  macOS their programs. It also makes the desktop **preview** target.
- `DIL` lists the screens. **The first one is the app's screen** — the one
  `main.cpp` runs and the preview opens first.
- Everything else DIL can do (SQL, Bluetooth, audio, accessibility,
  notifications, routes…) is a keyword you add to `dil_app()` later. An app
  that does not ask for a module links none of it.

**`main.cpp`** is the C++ entry point on every platform:

```cpp
#include "dil/app/dil_app.h"

#include "habits.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Habits>();
}
```

`habits.dil.h` is what dilc generated from `ui/habits.dil`; `ui::Habits` is the
component inside it (the `ui` namespace is the default). `run<>()` builds the
screen and does not return until the app closes. The screen is a *template
argument* rather than an object you create because building it is when its
saved settings are read back, and that can only happen once the platform is up
— which `dil::Application` arranges before calling you.

**`AndroidManifest.xml`** is copied from `samples/blank` with the package and
label changed (`com.example.dil.habits`, `Habits`). `android.app.lib_name` must
stay `main`. `build.ps1` reads the package, the label and the permissions from
it; DIL itself never does. **`WindowsManifest.json`** is its desktop
counterpart:

```json
{
  "name": "Habits",
  "id": "habits",
  "publisher": "",
  "description": "Habits",
  "min_size": [320, 400],
  "default_size": [420, 720]
}
```

`id` names the executable and the data folder (`%LOCALAPPDATA%\habits`).
`LinuxManifest.json`, `MacManifest.json` and `IosManifest.json` follow the same
idea; copy them from `samples/blank` and change the names. [`TARGETS.md`](TARGETS.md)
covers what each platform's manifest can say.

### The first screen

`ui/habits.dil`:

```dil
// Habits, step 1: one screen, its state in properties, the list drawn from it.

struct Habit {
    name: string
    doneToday: bool
    streak: int
}

Habits : Item {
    id: app

    property list<Habit> habits: [
        { name: "Drink water", doneToday: true,  streak: 4 },
        { name: "Read 20 pages", doneToday: false, streak: 0 },
        { name: "Walk", doneToday: false, streak: 12 }
    ]

    // Derived: recomputed whenever `habits` changes, and only then.
    readonly property int doneCount: app.countDone()

    function countDone() -> int {
        let n = 0
        for h in app.habits {
            if h.doneToday {
                n += 1
            }
        }
        return n
    }

    Component.onCompleted: { Theme.dark = Screen.darkMode }

    ApplicationWindow {
        anchors.fill: parent

        header: ToolBar {
            Label {
                stretch: 1
                leftPadding: 16
                text: dTr("Habits")
                fontSize: Theme.titleFontSize
            }
            Label {
                rightPadding: 16
                text: dTr("%1 / %2 today").arg(app.doneCount).arg(app.habits.length)
                color: Theme.onSurfaceVariant
            }
        }

        ListView {
            width: fill
            height: fill
            model: app.habits
            delegate: CheckDelegate {
                width: ListView.view.width
                text: modelData.streak > 0 ? dTr("%1  ·  %2 days").arg(modelData.name).arg(modelData.streak)
                                           : modelData.name
                checked: modelData.doneToday
                onToggled: { app.habits[index].doneToday = checked }
            }
        }
    }
}
```

Reading it top to bottom:

- **`struct Habit { … }`** declares a value type at file scope. Every component
  in the file can use it, and C++ sees it as `ui::Habit` with the same three
  members and an `==`.
- **`Habits : Item { … }`** declares a component called `Habits` whose root
  element is an `Item`. *The component is its root element*: `Habits` has
  everything an Item has, plus what it declares. By convention the component's
  name is the file's name with a capital letter.
- **`id: app`** names the root so the rest of the file can say `app.habits`.
  Prefixing reads with the id (`app.countDone()` rather than `countDone()`) is
  the house style: it makes it obvious, at the point of use, whose property is
  being read.
- **`property list<Habit> habits: [ … ]`** is state with an initial value. The
  literal rows are `Habit`s — dilc knows, because the list's element type says
  so, which is why `{ name: … }` needs no type name.
- **`readonly property int doneCount: app.countDone()`** is *derived*. dilc
  follows `countDone()` into its body, sees that it reads `app.habits`, and so
  recomputes `doneCount` whenever `habits` changes. `readonly` means no one
  outside may assign it, and it keeps its binding for good.
- **`function countDone() -> int`** has typed parameters and a typed result.
  Its body uses DIL's statements: `let`, `for x in list`, `if` without
  parentheses, `+=`. (JavaScript spellings — `var`, `for (…;…;…)`,
  `if (…)` — are accepted too; this guide sticks to DIL's.) A function that only
  reads may be called from a binding; one that writes may only be called from a
  handler.
- **`Component.onCompleted`** runs once, in the first frame. `Theme` is the
  controls' global (colours, sizes, fonts) and `Screen.darkMode` is the
  system's dark-mode setting.
- **`ApplicationWindow`** is the whole window: a `header`, a `footer`, and what
  is written inside fills the rest. **`ToolBar`** lays its children in a row;
  **`stretch: 1`** makes the title take the spare width.
- **`width: fill`, `height: fill`** are DIL's lengths: *fill what the parent
  gives me*. `content` (as tall as what is inside) and plain numbers (dp) are
  the others.
- **`ListView`** with a `list<T>` model makes one **delegate** per row. Inside
  the delegate, `modelData` is the row and `index` its position.
  `onToggled: { app.habits[index].doneToday = checked }` writes one field of one
  row: the list changes in place, `doneCount` recomputes, and the header updates
  in the same frame.
- **`dTr("%1 / %2 today").arg(…).arg(…)`** marks text for translation. Note
  the `%1` placeholders: writing `dTr("{a} / {b} today")` with `{ }`
  interpolation compiles, but dilc warns, because a translator would be handed
  the already-formatted text. Placeholders keep the sentence translatable;
  step 9 comes back to this.

### Building and running

```powershell
.\build.ps1 samples\habits              # the APK: out\habits.apk
.\tools\preview.ps1 -Project samples\habits      # the same app in the desktop preview
.\build.ps1 samples\habits -Install     # build, install and start it on a phone
.\build.ps1 samples\habits -Platform windows -Run   # a native Windows program
```

The app is named by its folder, `samples\habits` (the first argument is `-Project`). The first build
configures `build\arm64-v8a-habits\` and compiles DIL's controls; after that a
change to a `.dil` recompiles only what it touched. The preview hangs off the
same build directory (`preview` target), so run `build.ps1` once before
`preview.ps1`.

<p align="center"><img src="images/creating-an-app/step1.png" width="300" alt="Step 1: a tool bar reading Habits and 1 / 3 today, and three rows with check boxes"></p>

**The preview** runs the very same generated C++ on your desktop, inside a
phone-shaped frame, with an inspector and a property panel. Its most useful
switches:

| | |
| --- | --- |
| `--zoom 0.5` | draw at half size |
| `--dark` | turn the system's dark mode on |
| `--set hideDone=true` | set a property of the screen before the first frame |
| `--shot step1.bmp` | draw, write a screenshot, and exit (how the pictures in this guide were made) |
| `F5`, or saving a `.dil` while it runs | hot reload: the screen is rebuilt, its property values kept |

Try changing a colour or a string while the preview runs, and save. The change
appears in a second or two and the list keeps its state. A typo shows dilc's
message over the screen instead, with the last good build still running
underneath.

> **Exercise.** Add a fourth habit to the literal list, and a `Label` in the
> header that says "All done!" when `doneCount == habits.length`. You will only
> need a `visible:` binding.

---

## 3. Step 2 — Components, callbacks and state that survives

One file holding everything does not last long. This step splits the row out
into a **component** of its own, adds and removes habits, filters the list,
and keeps one setting across restarts.

### A row component: data down, events up

`ui/habit_row.dil`:

```dil
// One habit in the list: a check box, then its name and streak, which slide
// aside to show Delete.
//
// The row decides nothing. It is given what to show (required properties) and
// says what was asked of it (callbacks); the screen that owns the habits does
// the changing.
//
// The check box sits beside the SwipeDelegate rather than inside it, so it
// stays put while the rest of the row slides. (Inside its contentItem works
// too since 2026-10-19; before, the delegate took the tap -- see step 8.)

HabitRow : HorizontalLayout {
    id: row

    required property string name
    required property bool   doneToday
    required property int    streak

    callback check()
    callback open()
    callback remove()

    spacing: 0
    height: content

    CheckBox {
        leftPadding: Theme.padding
        checked: row.doneToday
        onClicked: { row.check() }
        Accessible.name: dTr("Done today")
    }

    SwipeDelegate {
        stretch: 1
        onClicked: { row.open() }

        Accessible.role: "ListItem"
        Accessible.name: row.name

        swipe.right: Rectangle {
            width: 96
            height: fill
            color: Theme.error
            onClicked: { row.remove() }

            Label {
                anchors.centerIn: parent
                text: dTr("Delete")
                color: Theme.onError
            }
        }

        contentItem: VerticalLayout {
            padding: Theme.padding
            spacing: 2

            Label {
                text: row.name
                fontSize: Theme.largeFontSize
                elide: "ElideRight"
            }
            Label {
                text: row.streak == 0 ? dTr("No streak yet")
                                      : dTr("%n day(s) in a row", "", row.streak)
                color: Theme.onSurfaceVariant
            }
        }
    }
}
```

This is the most important pattern in DIL UI code, so it is worth spelling out:

- **`required property`** — whoever uses a `HabitRow` *must* give it these, or
  the build fails. Inside a `ListView` delegate, required properties are filled
  from the row's fields of the same name automatically : the
  delegate below never writes `name: …`.
- **`callback check()`** (also spelt `signal`) — the row *says* something
  happened and leaves the decision to its user, who writes `onCheck: { … }`.
- The row **never changes the data it shows.** The CheckBox's `onClicked` does
  not flip `doneToday`; it reports. The owner updates the data, and the new
  value flows back down through `checked: row.doneToday`. One source of truth,
  no feedback loops.

`SwipeDelegate` is a list row that slides aside; `swipe.right:` is the element
uncovered on the right when it slides left. `contentItem:` is a **slot**: the
control draws what you hand it in place of its default content.

The check box sits *beside* the SwipeDelegate, in a `HorizontalLayout`, rather
than inside its `contentItem`. The first version had it inside, and looked
right — but the row's test (step 8) showed that a tap on it opened the row
instead of ticking it: a control inside a SwipeDelegate's `contentItem` did not
get its own taps (fixed in DIL on 2026-10-19; it does now, as an
`ItemDelegate`'s does). Beside the delegate, the check box also stays still
while the rest of the row slides, which is the better design anyway. `Accessible.*`
describes the row to screen readers — and is only compiled in when the app asks
for accessibility, so `CMakeLists.txt` gains a keyword and the new file:

```cmake
dil_app(
    ACCESSIBILITY
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/ui/habits.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/ui/habit_row.dil)
```

Without `ACCESSIBILITY`, dilc warns that the `Accessible.*` lines are left out
— a reminder, not an error.

### Using it, with a filter

In `ui/habits.dil`, `import "habit_row.dil"` makes `HabitRow` known, and the
list becomes:

```dil
    persist property bool hideDone: false

    // What the list shows. A filter is a function of the component that takes
    // a row; what it reads (hideDone) is followed, so flipping the setting
    // filters again.
    function shown(h: Habit) -> bool {
        return !app.hideDone || !h.doneToday
    }

    SortFilterModel {
        id: visibleHabits
        model: app.habits
        filter: shown
    }
```

```dil
            ListView {
                width: fill
                height: fill
                model: visibleHabits
                delegate: HabitRow {
                    width: ListView.view.width
                    onCheck: { app.toggle(visibleHabits.mapToSource(index)) }
                    onOpen: { Toast.show(name) }
                    onRemove: { app.remove(visibleHabits.mapToSource(index)) }
                }
            }
```

`SortFilterModel` is a *view* of another model: its rows, minus the ones the
filter rejects, optionally sorted. It never copies or changes the source. The
delegate's `index` is a row of the filtered model, so changes go through
`mapToSource(index)` to reach the right habit.

### Functions that write

```dil
    function toggle(i: int) {
        let h = app.habits[i]
        h.doneToday = !h.doneToday
        h.streak = h.doneToday ? h.streak + 1 : Math.max(0, h.streak - 1)
        app.habits[i] = h
    }

    function add(name: string) {
        let n = name.trim()
        if n == "" {
            return
        }
        app.habits.append({ name: n, doneToday: false, streak: 0 })
        Toast.show(dTr("Added"))
    }

    function remove(i: int) {
        app.habits.removeAt(i)
    }
```

- These functions **write** (they assign properties), so dilc only lets
  handlers call them — a binding calling `toggle()` is a compile error. This is
  how DIL guarantees that working out the screen never changes the screen.
- `let h = app.habits[i]` takes a **copy** of the row (structs are values).
  Change the copy, then assign it back: one write, one notification, and only
  that row's delegate recomputes. Writing a field directly
  (`app.habits[i].streak = 3`) works too; the copy-then-assign form is better
  when several fields change together.
- `append`, `insert(i, v)`, `removeAt`, `clear` and `xs[i] = v` change exactly one row of a
  list, so the delegates of the other rows are kept (with their scroll position,
  half-open swipe, running animation).
- `Toast.show(…)` is a built-in: a short message at the bottom of the screen.

### A dialog, and a setting that survives

```dil
    Dialog {
        id: editor
        modal: true
        title: dTr("New habit")
        acceptText: dTr("Add")
        rejectText: dTr("Cancel")
        onAccepted: { app.add(nameField.text) }

        TextField {
            id: nameField
            width: fill
            placeholderText: dTr("What do you want to do every day?")
            onAccepted: { editor.accept() }
        }
    }
```

A `Dialog` is written where it belongs (here, at the end of the component) and
drawn over everything when `editor.open()` is called. Its `onAccepted` reads the
field by id. The footer's button opens it:

```dil
        footer: ToolBar {
            position: ToolBar.Footer
            Label {
                stretch: 1
                leftPadding: 16
                text: dTr("%1 of %2 done today").arg(app.doneCount).arg(app.habits.length)
            }
            Button {
                text: dTr("New habit")
                highlighted: true
                onClicked: { nameField.text = ""; editor.open() }
            }
        }
```

`persist property bool hideDone: false` is the one-word way to keep a small
setting. It is read back when the component is built — so a first run gets
`false` — and written to the app's settings file every time it changes. It
works for `bool`, `int`, `real`, `string` and `color`, on a component's own
properties. It is *not* a database: the habits themselves are still lost on
restart, which is one of the reasons for the next step.

<p align="center"><img src="images/creating-an-app/step2.png" width="300" alt="Step 2: rows with a check box, the name and a streak line; a footer with 1 of 3 done today and a New habit button"></p>

> **Exercise.** Give `HabitRow` a `best` property and show "best: N" beside the
> streak. Notice that the delegate in `habits.dil` does not change at all —
> but the `Habit` struct needs the field, because required properties are
> filled from the row.

---

## 4. Step 3 — Moving the data into C++

Step 2's app keeps everything in the screen, which is the right place for a
calculator or a settings panel. It stops being right as soon as any of these
appear:

- the data has to **outlive** the screen (a database, a file, a server);
- it has **rules** worth testing on their own (a streak is not "+1 when ticked"
  — it depends on which days were ticked);
- something has to happen **off the frame thread** (disk, network, a device);
- **another screen** needs the same data;
- the logic is big enough that you want a debugger, a profiler and the whole of
  C++ for it.

Habits has the first two, so the habits move into C++. The screen keeps what is
genuinely the screen's: whether done habits are hidden, which dialog is open.

### The three files

The split is the one sketched in section 1:

| file | knows | does not know |
| --- | --- | --- |
| `src/habit_store.h/.cpp` | habits, days, streaks | anything about DIL or screens |
| `ui/globals.dil` + `src/bridge.h/.cpp` | both sides: it is the contract | how habits are stored |
| `ui/habits.dil`, `ui/habit_row.dil` | what to show, what to ask for | where the data comes from |

**The store** is plain C++ — no DIL header, no `ui::` type:

```cpp
// src/habit_store.h
namespace habits {

// A calendar day in the phone's own time zone, as a count of days. Only
// differences and order matter: today() - 1 is yesterday.
using Day = int;

Day today();

struct Habit
{
    int64_t          id = 0;
    std::string      name;
    std::vector<Day> done;     // the days it was done, ascending, no repeats
};

int  streak(const std::vector<Day>& done, Day today);   // days in a row, up to today
int  best_streak(const std::vector<Day>& done);
bool done_on(const Habit& h, Day day);

class Store
{
public:
    static Store& get();

    const std::vector<Habit>& all() const { return habits_; }
    const Habit*              find(int64_t id) const;

    int64_t add(const std::string& name);       // 0 for an empty name
    void    rename(int64_t id, const std::string& name);
    void    remove(int64_t id);
    void    set_done(int64_t id, Day day, bool done);
    void    toggle_today(int64_t id);

    // Called after every change, on the thread that made it.
    void on_changed(std::function<void()> fn) { changed_ = std::move(fn); }

private:
    void notify();

    std::vector<Habit>    habits_;
    int64_t               next_id_ = 1;
    std::function<void()> changed_;
};

} // namespace habits
```

Notice what the model changed: a habit no longer *has* a `doneToday` flag and a
`streak` counter. It has the **days it was done**, and both of those are
*computed* from them. That is what makes the streak right (tick yesterday after
the fact and the streak grows by two, not one) — and it is exactly the kind of
rule that belongs in C++, where it can be tested without a screen (step 8).
`today()` uses `dil::date_now()` and the civil-date arithmetic in
`habit_store.cpp`; read it there.

**The contract**, `ui/globals.dil`:

```dil
// What the screens see of the app's C++: the state the store publishes, as
// the properties of one global, and everything the screens may ask of it, as
// the global's native functions. src/bridge.cpp writes the properties; the
// screens only read them.

native {
#include "src/bridge.h"
#include "src/habit_store.h"
}

// One row of the home screen's list.
struct HabitInfo {
    id: int
    name: string
    doneToday: bool
    streak: int
    best: int
}

global Tracker {
    // ---- read by the screens, written by C++ ----------------------------------
    readonly property int total: 0
    readonly property int doneToday: 0

    // ---- asked by the screens, answered by C++ --------------------------------
    function start() native { habits::bridge::ensure(); }
    function add(name: string) -> int native { return (int)habits::Store::get().add(name); }
    function rename(id: int, name: string) native { habits::Store::get().rename(id, name); }
    function remove(id: int) native { habits::Store::get().remove(id); }
    function toggleToday(id: int) native { habits::Store::get().toggle_today(id); }
}
```

Three new constructs:

- **`native { … }`** at file scope is C++ pasted into the generated `.cpp` —
  here, the includes the native functions below need.
- **`global Tracker { … }`** is a singleton every `.dil` file that imports
  `globals.dil` can read as `Tracker.total`. In C++ it is `ui::Tracker`, with
  static getters and setters: `ui::Tracker::set_total(3)`. A `readonly`
  property of a global **cannot be assigned by any `.dil` handler — only C++
  sets it.** That is the point: the screen cannot get out of step with the
  store by writing its own idea of the total.
- **`function add(name: string) -> int native { … }`** is a function whose body
  is C++. It is called from `.dil` like any other (`Tracker.add(text)`), and
  inside it the parameters are C++ values (`name` is a `const std::string&`).
  A native function with no `reads(...)` list may do anything, so only handlers
  can call it — the same rule as a DIL function that writes.

The row type is `HabitInfo`, not `HabitRow`. In DIL, components, structs,
enums and globals share one namespace, and `HabitRow` is already the row
*component*; dilc says `'HabitRow' is the name of both a component and a type`.

**The bridge** turns the store into what the screens read, and runs again every
time the store changes:

```cpp
// src/bridge.h
#include "globals.dil.h"          // ui::Tracker and ui::HabitInfo, generated by dilc
#include "dil/runtime/dil_model.h"

namespace habits::bridge {

void ensure();                              // open the store, fill the globals; once
dil::Model<ui::HabitInfo>* rows();          // the list the home screen shows

} // namespace habits::bridge
```

```cpp
// src/bridge.cpp (the heart of it)
namespace {

dil::VecModel<ui::HabitInfo> g_rows;
bool                         g_ensured = false;

ui::HabitInfo row_of(const Habit& h, Day day)
{
    ui::HabitInfo r;
    r.id        = (int)h.id;
    r.name      = h.name;
    r.doneToday = done_on(h, day);
    r.streak    = streak(h.done, day);
    r.best      = best_streak(h.done);
    return r;
}

void refresh()
{
    const Day                  day = today();
    std::vector<ui::HabitInfo> rows;
    int                        done = 0;
    for (const Habit& h : Store::get().all())
    {
        rows.push_back(row_of(h, day));
        done += rows.back().doneToday ? 1 : 0;
    }
    sync_rows(rows);                          // below

    ui::Tracker::set_total((int)rows.size());
    ui::Tracker::set_doneToday(done);
}

} // namespace

void ensure()
{
    if (g_ensured)
        return;
    g_ensured = true;
    seed();                                   // three habits to look at on the first run
    Store::get().on_changed(&refresh);
    refresh();
}

dil::Model<ui::HabitInfo>* rows()
{
    ensure();
    return &g_rows;
}
```

`dil::VecModel<T>` is a `std::vector<T>` that **announces its changes**:
`append`, `insert`, `remove`, `move`, `set`, `clear`, `assign`. A screen
following it updates exactly the rows that changed. `sync_rows()` walks the new
rows against the old ones by `id` and turns the difference into those calls, so
ticking one habit is one `set()` — one delegate recomputed, every other row's
state (a half-open swipe, a check box's animation) untouched:

```cpp
// Brings the model in step with `next` row by row, matched by id, so a row
// that is still there keeps its delegate and only what changed is redrawn.
void sync_rows(const std::vector<ui::HabitInfo>& next)
{
    for (size_t i = 0; i < next.size(); ++i)
    {
        const std::vector<ui::HabitInfo>& cur = g_rows.rows();
        if (i < cur.size() && cur[i].id == next[i].id)
        {
            if (!(cur[i] == next[i]))
                g_rows.set((int)i, next[i]);
            continue;
        }
        int found = -1;
        for (size_t j = i + 1; j < cur.size(); ++j)
            if (cur[j].id == next[i].id)
            {
                found = (int)j;
                break;
            }
        if (found >= 0)
        {
            g_rows.remove((int)i, found - (int)i);
            if (!(g_rows.rows()[i] == next[i]))
                g_rows.set((int)i, next[i]);
        }
        else
            g_rows.insert((int)i, next[i]);
    }
    if (g_rows.rows().size() > next.size())
        g_rows.remove((int)next.size(), (int)(g_rows.rows().size() - next.size()));
}
```

(`g_rows.assign(rows)` would also be correct — and would rebuild every
delegate on every tick. For a ten-row list you would not notice; for a long one,
or rows with state, you would. The same function, made a template keyed by a
lambda, serves every model in the app from step 5 on; an app's `bridge.cpp` has
it too.)

### The screen, following C++

```dil
// Habits, step 3: the habits live in C++. This screen shows them and asks for
// changes; it no longer owns them.

native {
#include "src/bridge.h"
}

import "globals.dil"
import "habit_row.dil"

HabitsApp : Item {
    id: app

    persist property bool hideDone: false

    // C++ owns the rows: the bridge hands over a dil::Model and announces every
    // change to it, row by row.
    property model<HabitInfo> rows bind "habits::bridge::rows()"

    function shown(h: HabitInfo) -> bool {
        return !app.hideDone || !h.doneToday
    }

    SortFilterModel {
        id: visibleHabits
        model: app.rows
        filter: shown
    }

    function add(name: string) {
        if Tracker.add(name) != 0 {
            Toast.show(dTr("Added"))
        }
    }

    Component.onCompleted: {
        Theme.dark = Screen.darkMode
        Tracker.start()
    }
    ...
                delegate: HabitRow {
                    width: ListView.view.width
                    onCheck: { Tracker.toggleToday(model.id) }
                    onOpen: { Toast.show(dTr("Best streak: %1").arg(model.best)) }
                    onRemove: { Tracker.remove(model.id) }
                }
    ...
                text: dTr("%1 of %2 done today").arg(Tracker.doneToday).arg(Tracker.total)
```

- **`property model<HabitInfo> rows bind "habits::bridge::rows()"`** — a
  `model<T>` is a `dil::Model<T>*` that C++ owns. `bind "…"` gives a C++
  expression the property is read from. The `native { }` block at the top
  declares what that expression names.
- The delegate reads the row's `id` as `model.id` — it is a role, not one of
  `HabitRow`'s properties — and hands it to `Tracker`. Ids, not indexes, cross
  the boundary: an index means nothing once the list is filtered or reordered.
- `HabitRow` itself did not change at all. It never knew where its data came
  from.
- The component is now `HabitsApp` (the global took the short name), so
  `main.cpp` runs `ui::HabitsApp`.

**`main.cpp`** opens the store before the first frame, so that frame already
shows the habits:

```cpp
#include "dil/app/dil_app.h"

#include "habits.dil.h"
#include "src/bridge.h"

int dil_main(dil::Application& app)
{
    habits::bridge::ensure();
    return app.run<ui::HabitsApp>();
}
```

**`CMakeLists.txt`** lists the C++ twice — once for the app, once for the
preview:

```cmake
set(_habits_cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/habit_store.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/bridge.cpp)

dil_app(
    ACCESSIBILITY
    SOURCES         main.cpp ${_habits_cpp}
    DIL             ${CMAKE_CURRENT_SOURCE_DIR}/ui/habits.dil
                    ${CMAKE_CURRENT_SOURCE_DIR}/ui/globals.dil
                    ${CMAKE_CURRENT_SOURCE_DIR}/ui/habit_row.dil
    INCLUDES        ${CMAKE_CURRENT_SOURCE_DIR}
    PREVIEW_HARNESS ${_habits_cpp})
```

The preview does not compile `main.cpp` (it has its own host), so the C++ the
screens call has to be handed to it: **`PREVIEW_HARNESS`**. `INCLUDES` is where
the `native { #include "src/…" }` lines are found from. With both, the preview
runs the real store — the same habits, the same streak arithmetic — which is
why `rows()` calls `ensure()` itself: in the preview, nothing else would.

### The channels between C++ and the screens

Every app uses some mix of these. Habits uses the first column's top three and
the second column's first, and adds a global signal in step 6.

| C++ → screen | screen → C++ |
| --- | --- |
| **global property** — `ui::Tracker::set_total(n)`; screens read `Tracker.total`. Best for app-wide state. Each read compares a version counter once a frame, so it is nearly free. | **native function on a global** — `Tracker.toggleToday(id)`. Best for commands. |
| **`model<T>`** — a `dil::Model<T>*` (usually a `dil::VecModel<T>`); notices per row. Best for lists. | **native object** — `native object Editor class "app::Editor" header "…"`: a C++ object a component owns, with properties read through getters, functions, and signals. Best for per-screen helpers (a view-model). |
| **`bind "expr"`** on a property — read once per frame drawn, setter called only when it changed. Best for a C++ value that has no notification of its own (a counter, a status). | **signals to C++** — every `callback`/`signal` of a component, and of a global, has `<name>_signal().connect(...)` (`dil/runtime/dil_signal.h`). Rarely needed in apps; useful for embedding. |
| **global signal** — `ui::Tracker::exported(path)`; screens listen with `Connections`. Best for events ("export finished"). | **component setters** — `app.screen_as<ui::HabitsApp>()->set_hideDone(true)`. Mostly for tests and hosts. |
| **`reads(...)` native function** — a C++ function called *from a binding*, re-run when what it lists changes. Best for a cheap derived value (formatting, hashing). | |

And the rules that keep them working:

1. **Set through setters.** `ui::Tracker::set_total(n)`, a model's `set()`,
   a component's `set_x()`. A setter compares, and only a real change dirties
   what reads it. Writing an element's field from C++ (`label.text = …`) goes
   around all of that: nothing recomputes, and the next binding overwrites it.
2. **Only from the frame thread.** Native functions and handlers already are.
   Another thread uses `dil::post([]{ … })` (step 6).
3. **Ids across the boundary, not indexes or pointers.** A row index is the
   view's business; a pointer outlives nothing.
4. **The screen asks; C++ decides.** `Tracker.add()` returns `0` for a blank
   name; the screen does not duplicate the check, it reacts to the answer.

> **Exercise.** Add `readonly property int bestEver: 0` to `Tracker`, set it in
> `refresh()` to the highest `best` of any habit, and show it in the footer.
> You will touch `globals.dil` (declare), `bridge.cpp` (set) and `habits.dil`
> (read) — and nothing else, which is the point of the contract.

---

## 5. Step 4 — Keeping it: SQLite through a `.qry`

The habits still vanish when the app closes. DIL's answer for structured data
is SQLite, and its preferred way to talk to SQLite is a **`.qry` file**: the
schema and every statement the app runs, declared in one place and **checked
when the app is built**. dilc creates the schema in a SQLite of its own,
prepares every statement against it, and writes a C++ class per statement. A
misspelt column is a build error, not a crash on someone's phone.

### Choosing where data lives

Before writing it, the decision this step is about:

| what | where | why |
| --- | --- | --- |
| a few settings of one screen (a toggle, a tab, a sort order) | `persist property` | one word; read back when the component is built |
| settings several screens or C++ need | `dil::settings` (C++, `dil/runtime/dil_settings.h`) or the `Settings { }` element | one key-value store, the same file `persist` uses |
| records: many of them, queried, related | SQLite through a `.qry` | transactions, indexes, migrations, checked SQL |
| a document the user owns (an export, a backup) | a file under `dil::platform::files_dir()` | the app's private storage; no permission needed |
| secrets (tokens, keys) | `dil::secret::seal()` / `open()` (`dil/support/dil_secret.h`: the Android Keystore, DPAPI, the Keychain, the Secret Service) | never in a settings file |

Habits' records are habits and check-ins, so: SQLite.

### `src/habits.qry`

```qry
// habits.qry -- the app's database, and every statement it runs.

Database {
    id: habitsdb
    connection: per_thread        // each thread that runs a query gets its own connection

    Migration {
        version: 1
        sql: "CREATE TABLE habit(
                  id       INTEGER PRIMARY KEY,
                  name     TEXT NOT NULL,
                  position INTEGER NOT NULL DEFAULT 0);
              CREATE TABLE checkin(
                  habit_id INTEGER NOT NULL REFERENCES habit(id) ON DELETE CASCADE,
                  day      INTEGER NOT NULL,
                  PRIMARY KEY (habit_id, day))"
    }
}

Habits {
    database: habitsdb
    table:    "habit"

    // Every habit, in the order they were added. `returns: list` with no
    // entity: dilc writes the Row struct from the columns (id, name).
    AllHabits {
        query: "SELECT id, name FROM {{table}} ORDER BY position, id"
        returns: list
    }

    AddHabit {
        kind: insert
        property string name
        require name != "" "a habit needs a name"
    }

    RenameHabit {
        property int    id
        property string name
        require name != "" "a habit needs a name"
        query: "UPDATE {{table}} SET name = {name} WHERE id = {id}"
        returns: changes
    }

    DeleteHabit {
        property int id
        query: "DELETE FROM {{table}} WHERE id = {id}"
        returns: changes
    }
}

Checkins {
    database: habitsdb
    table:    "checkin"

    AllCheckins {
        query: "SELECT habit_id, day FROM {{table}} ORDER BY habit_id, day"
        returns: list
    }

    MarkDone {
        property int habitId
        property int day
        query: "INSERT OR IGNORE INTO {{table}}(habit_id, day) VALUES ({habitId}, {day})"
        returns: changes
    }

    Unmark {
        property int habitId
        property int day
        query: "DELETE FROM {{table}} WHERE habit_id = {habitId} AND day = {day}"
        returns: changes
    }

    ForgetHabit {
        property int habitId
        query: "DELETE FROM {{table}} WHERE habit_id = {habitId}"
        returns: changes
    }
}
```

The essentials (the [`.qry` documentation](qry/README.md) has the rest):

- **`Database`** names a database (`habitsdb`) and its **migrations**: numbered
  SQL scripts run once each, in order. To change the schema later, *add*
  `Migration { version: 2; sql: "ALTER TABLE …" }`; never edit version 1, which
  phones in the field already ran.
- A **group** (`Habits`, `Checkins`) sets defaults for the blocks inside it —
  here the database and the table, which `{{table}}` writes into the SQL.
- **`{name}` binds a value** (a `?` parameter, never spliced into the text), so
  there is no SQL injection to think about. `{{ … }}` is the one that writes
  text, and it only takes things dilc can check.
- **`kind: insert`** has dilc write the statement from the properties.
- **`require`** lines are checked before the database is touched; a failure
  comes back as `Failure::Require` with the message.
- **`returns:`** shapes the result: `list` (rows), `one`, `scalar int`,
  `exists`, `changes`, `map K -> V`…

`CMakeLists.txt` names the file; that is also what links SQLite in:

```cmake
dil_app(
    ...
    QUERIES         ${CMAKE_CURRENT_SOURCE_DIR}/src/habits.qry
    ...)

# The store includes the generated habits.qry.h, which a custom command
# writes: saying so keeps a clean build from compiling it before it exists.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/src/habit_store.cpp PROPERTIES
    OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/gen/habits.qry.h")
```

### The store, now backed by the database

dilc wrote `habits.qry.h` with a class per block, in namespace `qry`:
`qry::Habits::AddHabit().set_name(n).run()` returns an `Outcome` with
`success`, `failure`, `message`, `last_rowid` and `summary()`;
`qry::Habits::AllHabits().run().rows` is a `std::vector` of a `Row` struct with
`id` and `name`. Nothing throws.

The store's *interface* gains one function — `open()` — and otherwise stays
exactly as it was, which is why nothing above it changes:

```cpp
    // Opens (or creates) the database file and reads it. "" when it went
    // well, else what went wrong, for the screen to say.
    std::string open(const std::string& path);
    bool        empty() const { return habits_.empty(); }
```

```cpp
std::string Store::open(const std::string& path)
{
    const auto opened = qry::habitsdb::open(path.c_str());
    if (!opened.success)
        return opened.summary();
    const auto migrated = qry::habitsdb::migrate();
    if (!migrated.success)
        return migrated.summary();

    habits_.clear();
    const auto all = qry::Habits::AllHabits().run();
    if (!all.success)
        return all.summary();
    for (const auto& r : all.rows)
    {
        Habit h;
        h.id   = r.id;
        h.name = r.name;
        habits_.push_back(h);
    }

    const auto days = qry::Checkins::AllCheckins().run();
    if (!days.success)
        return days.summary();
    for (const auto& r : days.rows)
        for (Habit& h : habits_)
            if (h.id == r.habit_id)
                h.done.push_back((Day)r.day);     // ordered by day already
    notify();
    return std::string();
}
```

Each change writes to the database first and to the copy in memory only if
the database took it — so the two never disagree, and reading never touches
the disk:

```cpp
int64_t Store::add(const std::string& name)
{
    const std::string n = trimmed(name);
    if (n.empty())
        return 0;
    const auto r = qry::Habits::AddHabit().set_name(n).run();
    if (!ok(r, "add"))
        return 0;
    Habit h;
    h.id   = r.last_rowid;
    h.name = n;
    habits_.push_back(h);
    notify();
    return h.id;
}
```

Removing a habit is two statements that must both happen, so they run in a
**transaction**:

```cpp
void Store::remove(int64_t id)
{
    const auto it = std::find_if(habits_.begin(), habits_.end(), [&](const Habit& h) { return h.id == id; });
    if (it == habits_.end())
        return;
    // Both, or neither: a habit gone with its check-ins left behind would be
    // rows nothing reads.
    dil::sql::Database* db = qry::habitsdb::connection();
    if (!db)
        return;
    dil::sql::Transaction tx(*db);
    if (!tx.ok() || !ok(qry::Checkins::ForgetHabit().set_habitId(id).run(), "forget")
        || !ok(qry::Habits::DeleteHabit().set_id(id).run(), "delete"))
        return;
    tx.commit();          // otherwise the destructor rolls back
    habits_.erase(it);
    notify();
}
```

`ok()` is a two-line helper that logs a failed outcome with
`dil::log_warning("habits", …)` — which lands in logcat on Android and on
stderr on the desktop.

### Opening it, and saying when it failed

The bridge opens the database in the app's private storage:

```cpp
void ensure()
{
    if (g_ensured)
        return;
    g_ensured = true;
    Store& s  = Store::get();
    s.on_changed(&refresh);
    const std::string problem = s.open(dil::platform::files_dir() + "/habits.db");
    ui::Tracker::set_problem(problem);
    if (problem.empty() && s.empty())
        seed();
    refresh();
}
```

`dil::platform::files_dir()` is the right folder on every platform (Android's
internal storage, `%LOCALAPPDATA%\<id>\files` on Windows, the XDG data folder
on Linux). It needs no permission. `seed()` now runs only when the database is
new.

An error the user should know about is **state**, so it is a property:
`readonly property string problem: ""` on `Tracker`, and the home screen's
empty-state label shows it:

```dil
            Label {
                anchors.centerIn: parent
                width: parent.width - 32
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                visible: visibleHabits.count == 0 || Tracker.problem != ""
                color: Tracker.problem != "" ? Theme.error : Theme.onSurfaceVariant
                text: Tracker.problem != "" ? dTr("Could not open the habits: %1").arg(Tracker.problem)
                    : Tracker.total == 0    ? dTr("No habits yet")
                                            : dTr("All done for today")
            }
```

### Blocking or not?

`run()` blocks the calling thread. For a handful of rows on the frame thread
that is a fraction of a millisecond, and keeping the store synchronous keeps it
simple — an app does the same. When a query can be slow (thousands of rows, a
`LIKE` over text), use one of:

- `run_async(done)` from C++: the query runs on the database's worker thread and
  `done` is called back on the frame thread;
- the **`Query` element** in a `.dil`, which does the same declaratively:

```dil
Query {
    id: count
    query: "countNotes"                  // a block's id from the .qry
    onFinished: { app.notes = result.value }
    onFailed:   { app.notice = message }
}
Button { text: "Count"; onClicked: { count.run() } }
```

  `samples/qry` is a whole screen written that way;
- `into model "expr"` in the `.qry`, which lands rows straight into a
  `dil::VecModel` — see [Threads and models](qry/09-threads-and-models.md).

> **Exercise.** Add a `position` to habits: a `MoveHabit` block that sets it,
> a `Store::move(id, to)`, and up/down entries in the row's swipe. The
> `ORDER BY position, id` is already there.

---

## 6. Step 5 — Pages and routes

A second screen raises the question every app meets: *how does a page ask for
another page?* The page that holds the "Open" button usually cannot see the
`StackView` it is in. DIL's answer is a **route table** — a `.nav` file — and a
**`Navigator`** that turns a call like `Nav.habit(3)` into the push.

### `ui/routes.nav`

```nav
// Habits' routes: the pages opened over the home screen. Any .dil of the app
// calls them as Nav.habit(3) and Nav.settings(); dilc checks every call.
routes Nav

route habit(habitId: int) -> HabitPage    path "habit/{habitId}"
route settings()          -> SettingsPage
```

Each `route` has a name, typed parameters, and the component it shows. A
parameter must be a property of that component, of the same type: the route
writes it there before the page is pushed. `path` makes the route reachable
from a link too (`Nav.open("habit/3")`, or a deep link when the app declares
`LINKS`). `Nav` is the name the app chose; every `.dil` sees it as a global.
`CMakeLists.txt` gains `ROUTES ${CMAKE_CURRENT_SOURCE_DIR}/ui/routes.nav`.

| | |
| --- | --- |
| `Nav.habit(3)` | open the route |
| `Nav.back()` | pop the newest routed page (its `onBackPressed` asked first) |
| `Nav.current`, `Nav.depth`, `Nav.canGoBack` | readable in bindings |
| `Nav.open(url)` | match a link against every `path` |
| `ui::Nav::fn_habit(3)` | the same from C++, served at the next frame |

Calls are checked like any call: `Nav.habit("3")` and `Nav.habbit(3)` are
build errors.

### The shell

The home screen becomes the first page of a `StackView`, and a `Navigator`
serves the routes into it:

```dil
    ApplicationWindow {
        anchors.fill: parent

        StackView {
            id: stack
            anchors.fill: parent
            initialItem: home

            Page {
                id: home

                header: ToolBar { ... }
                footer: ToolBar { ... }

                Item {
                    anchors.fill: parent

                    ListView {
                        anchors.fill: parent
                        model: visibleHabits
                        delegate: HabitRow {
                            width: ListView.view.width
                            onCheck: { Tracker.toggleToday(model.id) }
                            onOpen: { Nav.habit(model.id) }
                            onRemove: { Tracker.remove(model.id) }
                        }
                    }
                    ...
                }
            }

            // Held: written here, so it is built with the app and its settings
            // are read back at start, before anyone opens it.
            SettingsPage { id: settingsPage }

            // HabitPage is written nowhere: the route makes one when it opens.
        }

        Navigator {
            routes: Nav
            stack: stack
        }
    }
```

Where a page is written decides how it lives, and dilc says which for every
route as it builds (`route settings -> SettingsPage: held by settingsPage`,
`route habit -> HabitPage: created on demand`):

- **Held** — written inside the stack. One instance for the app's life; opening
  it again pops back to it. Use it for a page that must exist (or hear things)
  while it is not shown. `SettingsPage` is held because its `persist`
  properties must be read back at start, before anyone opens it.
- **Created** — written nowhere. Made when the route opens it, destroyed after
  it slides out. Each opening is a fresh page. Use it for pages that only matter
  while they are up — most detail pages.

### The habit page

`ui/habit_page.dil` shows one habit: three numbers, five weeks of days to tick,
the name to edit, and Delete.

```dil
native {
#include "src/bridge.h"
}

import "globals.dil"

// A number with a word under it. A component this small can live in the file
// that uses it; it is still a component of its own, with its own C++ class.
StatCard : Pane {
    required property int    value
    required property string label

    VerticalLayout {
        width: fill
        height: content
        Label { text: "{value}"; fontSize: Theme.headlineFontSize }
        Label { text: label; color: Theme.onSurfaceVariant }
    }
}

HabitPage : Page {
    id: page

    // Written by the route before the page is pushed.
    required property int habitId

    property model<DayCell> days bind "habits::bridge::days()"

    readonly property real cell: Math.floor((page.width - 32) / 7)

    // The Navigator calls this every time the route is served.
    function routed() {
        Tracker.select(page.habitId)
        nameField.text = Tracker.selName
    }

    function save() {
        if nameField.text.trim() != "" && nameField.text != Tracker.selName {
            Tracker.rename(page.habitId, nameField.text)
        }
    }

    function remove() {
        Tracker.remove(page.habitId)
        Toast.show(dTr("Deleted"))
        Nav.back()
    }

    // Back leaves the page; a changed name is kept on the way out.
    onBackPressed: {
        page.save()
        return false
    }

    header: ToolBar {
        ToolButton {
            text: dTr("Back")
            onClicked: { page.save(); Nav.back() }
        }
        Label {
            stretch: 1
            text: Tracker.selName
            fontSize: Theme.titleFontSize
            elide: "ElideRight"
        }
        ToolButton {
            text: dTr("Delete")
            onClicked: { confirm.open() }
        }
    }

    Flickable {
        anchors.fill: parent
        contentHeight: body.height

        VerticalLayout {
            id: body
            width: parent.width
            height: content
            padding: 16
            spacing: 16

            HorizontalLayout {
                width: fill
                height: content
                spacing: 12

                StatCard { stretch: 1; value: Tracker.selStreak; label: dTr("Streak") }
                StatCard { stretch: 1; value: Tracker.selBest; label: dTr("Best") }
                StatCard { stretch: 1; value: Tracker.selTotal; label: dTr("Days done") }
            }

            Label {
                text: dTr("The last five weeks. Tap a day to tick it off or undo it.")
                wrapMode: Text.Wrap
                width: fill
                color: Theme.onSurfaceVariant
            }

            Grid {
                columns: 7
                spacing: 0

                Repeater {
                    model: page.days
                    delegate: Rectangle {
                        width: page.cell
                        height: page.cell
                        radius: page.cell / 2
                        color: model.done ? Theme.primary : "transparent"
                        border.width: model.isToday ? 2 : 0
                        border.color: Theme.primary
                        opacity: model.future ? 0.35 : 1

                        Label {
                            anchors.centerIn: parent
                            text: model.label
                            color: model.done ? Theme.onPrimary : Theme.onSurface
                        }

                        TapHandler {
                            enabled: !model.future
                            onTapped: { Tracker.setDone(page.habitId, model.day, !model.done) }
                        }
                    }
                }
            }

            TextField {
                id: nameField
                width: fill
                placeholderText: dTr("Name")
                onAccepted: { page.save() }
            }
        }
    }

    MessageDialog {
        id: confirm
        title: dTr("Delete this habit?")
        text: dTr("Its whole history goes with it.")
        buttons: MessageDialog.Ok | MessageDialog.Cancel
        onAccepted: { page.remove() }
    }
}
```

What is new here:

- **`required property int habitId`** is the route's parameter. Because the
  page is *created*, every required property has to be a route parameter.
- **`function routed()`** is called by the Navigator after it has written the
  arguments, every time the route is served — the place to load what the page
  shows. Do not bind a routed property where the page is written
  (`HabitPage { habitId: something }`): the route and the binding would fight.
- **One page, one selection.** The page asks `Tracker.select(id)`; the bridge
  publishes the selected habit as `selName`, `selStreak`, `selBest` and
  `selTotal` and fills the `days()` model. When the store changes — a day
  ticked here, a name changed — `refresh()` refreshes the selection too, so
  the page needs no code to stay current.
- **`onBackPressed`** returns `true` to keep the key (an unsaved-changes
  prompt), `false` to let the Navigator pop.
- **`Grid` + `Repeater`** lays out 35 day cells, seven to a row. Each reads its
  row through `model.<field>`. `TapHandler` makes an element tappable without
  making it a button.
- **`StatCard`** is a second component in the same file — fine for a small
  helper only this file uses.
- **`Flickable`** scrolls its content when it is taller than the page;
  `contentHeight: body.height` says how tall that is, and `height: content` on
  the layout makes it as tall as what it holds.
- **`MessageDialog`** is a ready-made confirmation with button flags.

The contract grows to match. In `globals.dil`:

```dil
// One day of the habit page's calendar.
struct DayCell {
    day: int           // the store's day number, handed back by setDone()
    label: string      // "17"
    done: bool
    isToday: bool
    future: bool
}

global Tracker {
    ...
    // The habit the habit page shows (select()), kept up to date as it changes.
    readonly property int    selId: 0         // 0: none, or it was deleted
    readonly property string selName: ""
    readonly property int    selStreak: 0
    readonly property int    selBest: 0
    readonly property int    selTotal: 0      // days done, ever
    ...
    function setDone(id: int, day: int, done: bool) native { habits::Store::get().set_done(id, day, done); }
    function select(id: int) native { habits::bridge::select(id); }
}
```

and in `bridge.cpp`, `refresh_selected()` fills them and the five weeks of
`DayCell`s, starting the week on the day the active language starts it on
(`dil::date_first_day_of_week()`). Read it in `samples/habits/src/bridge.cpp`;
it is the same `sync_rows()` over a second `dil::VecModel`, keyed by `day`.

### A page that owns its settings

```dil
// Settings: how the app looks. The page owns its own settings -- `persist`
// keeps them across restarts -- and the shell reads them by the page's id, so
// nothing else has to carry them.

SettingsPage : Page {
    id: page

    persist property int themeMode: 0      // 0 follow the system, 1 light, 2 dark

    header: ToolBar {
        ToolButton {
            text: dTr("Back")
            onClicked: { Nav.back() }
        }
        Label {
            stretch: 1
            text: dTr("Settings")
            fontSize: Theme.titleFontSize
        }
    }

    VerticalLayout {
        anchors.fill: parent
        padding: 16
        spacing: 4

        Label {
            text: dTr("Theme")
            fontSize: Theme.largeFontSize
        }
        RadioButton {
            text: dTr("Follow the system")
            checked: page.themeMode == 0
            onClicked: { page.themeMode = 0 }
        }
        RadioButton {
            text: dTr("Light")
            checked: page.themeMode == 1
            onClicked: { page.themeMode = 1 }
        }
        RadioButton {
            text: dTr("Dark")
            checked: page.themeMode == 2
            onClicked: { page.themeMode = 2 }
        }
        Item { height: fill }
    }
}
```

and the shell turns it into the theme with one binding:

```dil
    // The theme follows the settings page's choice, and the system's dark mode
    // while it says so: Screen.darkMode is reactive, so this recomputes when the
    // phone switches.
    readonly property bool dark: settingsPage.themeMode == 0 ? Screen.darkMode
                               : settingsPage.themeMode == 2
    onDarkChanged: { Theme.dark = app.dark }
```

Step 2's `onActivated: { Theme.dark = Screen.darkMode }` is gone: a binding on
`Screen.darkMode` already follows the system, and `onDarkChanged` (a
*watcher*: it runs when the value really changed) pushes it into the `Theme`.

The RadioButtons are bound *to* `themeMode` and write it in `onClicked` — the
same "data down, events up" shape as `HabitRow`, inside one component.

<p align="center">
<img src="images/creating-an-app/final-habit.png" width="300" alt="The habit page: Streak, Best and Days done cards over a five-week grid of days, today ringed">
&nbsp;
<img src="images/creating-an-app/final-settings.png" width="300" alt="The settings page: Theme and Language, each a set of radio buttons">
</p>

> **Exercise.** Add a route `about() -> AboutPage` with the app's version. Make
> it *created*, and call it from a fourth item in the settings page. Then make
> it *held* instead and watch dilc's note line change.

---

## 7. Step 6 — Time, threads and the platform

Three things every real app needs sooner or later: reacting to time passing,
doing work off the frame thread, and calling something the platform offers.

### Time: a new day under a running app

"Done today" is about *today*. If the app is open at midnight — or sits in the
background overnight — the list must start over. Two hooks cover it:

```cpp
// bridge.cpp
dil::TimerHandle g_midnight;          // looks for a new day once a minute
Day              g_today = 0;         // the day the screens were last worked out for

void ensure()
{
    ...
    refresh();                        // sets g_today

    // "Done today" and the streaks are about today: when the date moves on
    // under a running app, work them out again. A minute is soon enough, and
    // an idle app still sleeps between the checks.
    g_midnight = dil::every(60 * 1000, &activated);
}

void activated()
{
    if (g_ensured && today() != g_today)
        refresh();
}
```

```dil
// globals.dil
    function activated() native { habits::bridge::activated(); }

// habits.dil
    onActivated: { Tracker.activated() }
```

- **`dil::every(ms, fn)`** and **`dil::after(ms, fn)`** (`dil/runtime/dil_after.h`)
  are C++'s timers. The callback runs on the frame thread. The host is asked for
  a frame at the next deadline, so the app sleeps until then — a one-minute
  timer costs one wake-up a minute, nothing in between. Keep the
  `TimerHandle`: dropping it does not cancel, `cancel()` does.
- **`onActivated`** runs when the app comes back to the foreground; its twin
  **`onSuspended`** runs when it goes away — the last moment to save on a
  phone, which kills apps rather than quitting them.
- In a `.dil`, the equivalent of `dil::every` is the `Timer` element
  (`Timer { interval: 1000; repeat: true; running: true; onTriggered: … }`).
  Use the element for screen behaviour (a clock, a debounce), and C++ timers
  for app behaviour that should not depend on a screen being up.

### Threads: an export on a worker

**Export as CSV** writes every check-in to a file. Disk I/O does not belong on
the frame thread, so it runs on a **`dil::SerialWorker`** — one thread with a
queue — and hands the result back with **`dil::post()`**:

```cpp
// The thread files are written on: one, so two exports never interleave.
// Started on the first post(), stopped (dropping what is queued) at exit.
dil::SerialWorker& io()
{
    static dil::SerialWorker w;
    return w;
}

void export_csv()
{
    // The worker gets a copy: it never touches the store, which belongs to the
    // frame thread.
    const std::vector<Habit> snapshot = Store::get().all();
    const std::string        path     = dil::platform::files_dir() + "/habits.csv";
    ui::Tracker::set_exporting(true);

    io().post([snapshot, path] {
        // On the worker's thread: nothing here may touch a screen or a global.
        bool  ok = false;
        FILE* f  = std::fopen(path.c_str(), "wb");
        if (f)
        {
            ok = std::fputs("habit,day\n", f) >= 0;
            for (const Habit& h : snapshot)
                for (Day d : h.done)
                    ok = ok && std::fprintf(f, "\"%s\",%s\n", h.name.c_str(), iso_date(d).c_str()) > 0;
            ok = std::fclose(f) == 0 && ok;
        }
        // Back to the frame thread, at the top of the next frame.
        dil::post([ok, path] {
            ui::Tracker::set_exporting(false);
            ui::Tracker::exported(ok ? path : std::string());
        });
    });
}
```

The three rules this code follows are the whole of DIL's threading model:

1. **Hand the worker a copy.** `snapshot` is copied into the lambda. The worker
   never reads the store, so the store needs no lock.
2. **Touch nothing of the UI off the frame thread.** No global setter, no
   model, no screen.
3. **Come back with `dil::post()`.** It is the one call any thread may make: the
   task runs at the top of the next frame, on the frame thread, and wakes an
   idle app to do it.

(`std::thread` + `dil::post` is fine for a one-off; `SerialWorker` is better
for anything repeated, because the work is ordered and the thread is reused.
`dil::Coalescer` batches high-rate writes — a slider dragged against a device —
if you ever need it.)

### Saying "it happened": a global signal

The export finishes later, and the screen has to hear about it. A property says
"this is now true" (`exporting`); a **signal** says "this happened":

```dil
global Tracker {
    ...
    readonly property bool   exporting: false // an export is being written

    // ---- said by C++ ------------------------------------------------------------
    // An export finished: where the file went, or "" when it could not be written.
    signal exported(path: string)
    ...
}
```

C++ raises it as a plain call, `ui::Tracker::exported(path)`. A screen hears
it with **`Connections`**:

```dil
    // What C++ says, heard where the screen can show it.
    Connections {
        target: Tracker
        function onExported(path: string) {
            if path == "" {
                Toast.show(dTr("Could not write the export"), Toast.Long)
            } else {
                Toast.show(dTr("Saved to %1").arg(path), Toast.Long)
            }
        }
    }
```

A signal raised between frames (from a `dil::post` task, a network callback) is
held and delivered as the next frame starts. Every live `Connections` hears it,
in the order they connected; one in a page that has been destroyed simply
stops listening.

The menu item uses the property to stay honest while the export runs:

```dil
                    ToolButton {
                        id: moreButton
                        text: dTr("More")
                        onClicked: { more.open() }

                        Menu {
                            id: more
                            MenuItem {
                                text: dTr("Share progress")
                                onTriggered: {
                                    if !Tracker.shareProgress() {
                                        Toast.show(dTr("Nothing to share with here"))
                                    }
                                }
                            }
                            MenuItem {
                                text: Tracker.exporting ? dTr("Exporting...") : dTr("Export as CSV")
                                enabled: !Tracker.exporting
                                onTriggered: { Tracker.exportCsv() }
                            }
                            MenuSeparator {}
                            MenuItem {
                                text: dTr("Settings")
                                onTriggered: { Nav.settings() }
                            }
                        }
                    }
```

A `Menu` written inside a button opens under that button.

### The platform: sharing

`dil::platform` (`dil/platform/dil_platform.h`) is the C++ face of what the
operating system offers: the app's folders, the system language, the share
sheet, files the system asks the app to open, permissions. Some of it is
reachable from `.dil` directly (`Screen.*`, `Platform.vibrate()`,
`Platform.requestPermission()`, `Clipboard`); the rest is one native function
away. Sharing the current streaks as text:

```cpp
bool share_progress()
{
    const Day   day = today();
    std::string text;
    for (const Habit& h : Store::get().all())
    {
        const int n = streak(h.done, day);
        if (n > 0)
            text += h.name + ": " + std::to_string(n) + (n == 1 ? " day\n" : " days in a row\n");
    }
    if (text.empty())
        text = "Starting my habits today.\n";
    return dil::platform::share_text(text, "My habits");
}
```

```dil
    function shareProgress() -> bool native { return habits::bridge::share_progress(); }
```

`share_text()` is Android's share sheet, the Windows share UI, and so on — and
returns `false` where there is none, which the screen turns into a toast.
Sharing the CSV *file* instead is `dil::platform::share_file()`, which on
Android needs `dil_app(… FILE_PROVIDER)` and a provider in the manifest;
[`TARGETS.md`](TARGETS.md) walks through that and the rest of each platform's
particulars (permissions, saving to user-visible places, opening files).

> **Exercise.** Add `onSuspended: { … }` to the shell and a C++
> `bridge::suspended()` that cancels `g_midnight`; restart it in `activated()`.
> Then decide whether it was worth it — what does a one-minute timer cost an
> app the system has already stopped drawing?

---

## 8. Step 7 — The network: a `.req`

Habits greets you with a quote of the day, fetched from a public API. As with
SQL, DIL prefers requests **declared** in a file the build checks — a `.req` —
over URLs and JSON keys scattered through the code.

### `src/quotes.req`

```req
// quotes.req -- the one request Habits makes: a quote to start the day with.
//
// dilc compiles this into a class, and checks the screen's `Request { request:
// "quote" }` against it: a misspelled field is a build error.

Quote {
    id: quote

    url     "https://dummyjson.com/quotes/random"
    header  string "Accept": "application/json"
    timeout connect 10000 read 15000
    retry   1

    // {"id": 12, "quote": "...", "author": "..."}: the two members the screen
    // shows, into a struct dilc writes. A missing member is "" rather than a
    // failure, so a changed answer degrades instead of breaking.
    result json object {
        type "QuoteOfTheDay"
        member string "quote": ""
        member string "author": ""
    }
}
```

A block is one request: where it goes, its headers, timeouts and retries,
its parameters (none here; `param get int "userId"` would add a typed query
parameter), and how the answer maps into a C++ type. `CMakeLists.txt` names the
file with `REQUESTS ${CMAKE_CURRENT_SOURCE_DIR}/src/quotes.req`, and the
manifest needs `android.permission.INTERNET` (Habits' has it from step 1).

### Sending it from the screen

```dil
    // The last quote that came, kept so a phone offline still shows one.
    persist property string quote: ""
    persist property string quoteAuthor: ""

    // GET the quote. The request's url, headers, timeouts and the walk into
    // `result` were compiled from src/quotes.req; this only says when to send
    // it and what to do with the answer. Its handlers run on the frame thread.
    Request {
        id: quoteReq
        request: "quote"
        onFinished: {
            if result.quote != "" {
                app.quote = result.quote
                app.quoteAuthor = result.author
            }
        }
        onFailed: { console.log("quote: {failure} {status} {message}") }
    }

    Component.onCompleted: {
        Theme.dark = app.dark
        Tracker.start()
        quoteReq.send()
    }
```

- The **`Request` element** names a block by its id. Fields the block declares
  are properties of the element, checked by dilc; `result` is the typed
  answer (`result.quote` is a `string` because the `.req` says so).
- **`onFinished` / `onFailed`** run on the frame thread, so they may set
  properties directly. `busy`, `status` and `cancel()` are there too.
- The answer is **cached in `persist` properties**: the screen shows yesterday's
  quote immediately, and the new one replaces it when it arrives. Offline, the
  user still sees something. That one decision — *show what you have, then
  update* — is most of what makes a networked app feel fast.
- `console.log()` goes to logcat on Android and stderr on the desktop.

The quote sits above the list as the `ListView`'s `header`, and exists only
while there is a quote:

```dil
                        // An `if` block: the card exists while there is a quote,
                        // and the header, sized to its content, is empty without it.
                        header: VerticalLayout {
                            width: list.width
                            height: content

                            if app.quote != "" {
                                Pane {
                                    width: fill

                                    VerticalLayout {
                                        width: fill
                                        height: content
                                        spacing: 4
                                        Label {
                                            width: fill
                                            text: "“{app.quote}”"
                                            wrapMode: Text.Wrap
                                            font.italic: true
                                        }
                                        Label {
                                            width: fill
                                            horizontalAlignment: Text.AlignRight
                                            text: app.quoteAuthor
                                            color: Theme.onSurfaceVariant
                                        }
                                    }
                                }
                            }
                        }
```

An **`if` block** makes its element while the condition holds and destroys it
when it stops — unlike `visible: false`, which keeps the element (and its room
in some layouts). A first attempt wrote `height: app.quote != "" ? content : 0`
on the Pane: dilc refuses it, because `content` is a size *rule*, not a value
an expression can produce. The `if` block is the DIL way to say "this part of
the screen exists only sometimes".

### When the request belongs in C++

The `Request` element is right when a screen owns the request. When the answer
feeds the app's model — a sync, a download the store keeps — send it from C++
instead: dilc wrote a class per block (`req::Quote` here), with a `send()` that
calls back on the frame thread, or use `dil::net` directly. The reference's
[Networking](../dil/README.md#networking) and
[Declared requests](../dil/README.md#declared-requests-req) sections cover both,
with `samples/api` and `samples/fetch` as worked examples.

---

## 9. Step 8 — Tests

DIL has its own test framework, **DIL Test** (`dil/test`), in the spirit of
the usual C++ and UI test frameworks. Habits gets two kinds of test, the two kinds almost
every app wants:

- **Plain C++ tests** of the rules: the day arithmetic and the streaks.
- **Screen tests** of a component, driven headless the way a finger would
  drive it.

### Making the rules testable

A test is easiest when the code under test opens nothing. Step 8 moves the day
arithmetic out of `habit_store.cpp` and `bridge.cpp` into its own file,
`src/days.h` / `src/days.cpp`, where every function is pure:

```cpp
// Days and streaks: the arithmetic the app is about, with no database, no
// clock it cannot be handed and no UI. Everything here is a pure function, so
// tests/tst_days.cpp checks it without opening anything.

namespace habits {

using Day = int;

struct Civil
{
    int y, m, d;      // m 1..12, d 1..31
};

Day         days_from_civil(int y, int m, int d);
Civil       civil(Day day);
std::string iso_date(Day day);         // "2026-10-19"
int         weekday(Day day);          // 0 Sunday .. 6 Saturday

Day today();

int streak(const std::vector<Day>& done, Day today);
int best_streak(const std::vector<Day>& done);

} // namespace habits
```

Note `streak(done, today)` takes *today* as a parameter instead of calling
`today()` itself. That one choice is what lets a test say "suppose today is day
100" — the most common reason code is hard to test is that it reads the clock.

### `tests/CMakeLists.txt`

```cmake
cmake_minimum_required(VERSION 3.22)
project(habits_tests CXX C)

get_filename_component(HABITS_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
get_filename_component(REPO "${HABITS_DIR}/../.." ABSOLUTE)

include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

# One program: a screen under test links DIL's real runtime, which the day
# arithmetic needs anyway (dil::date_now()).
dil_add_test(habits_tests
    ACCESSIBILITY
    SOURCES  tst_days.cpp
             ${HABITS_DIR}/src/days.cpp
    INCLUDES ${HABITS_DIR}
    DIL      ${HABITS_DIR}/ui/habit_row.dil
             ${CMAKE_CURRENT_LIST_DIR}/habit_row.test.dil)
```

`dil_add_test()` makes a desktop executable and registers it with `ctest`
under the label `dil`. `DIL` lists the screens under test and any `TestCase`
files. The tests are a separate CMake project from the app, so they build for
the desktop with the desktop's compiler.

### C++ tests

```cpp
// tests/tst_days.cpp
#include "src/days.h"

#include "dil/test/dil_test.h"

using namespace habits;

DIL_TEST(Days, civil_round_trip)
{
    COMPARE(days_from_civil(1970, 1, 1), 0);
    COMPARE(iso_date(days_from_civil(2026, 10, 19)), std::string("2026-10-19"));
    COMPARE(iso_date(days_from_civil(2024, 2, 29) + 1), std::string("2024-03-01"));   // a leap year
    COMPARE(iso_date(days_from_civil(2025, 12, 31) + 1), std::string("2026-01-01"));
}

DIL_TEST(Streaks, yesterday_keeps_it_alive)
{
    // Not done yet today: the streak that reached yesterday still counts...
    const std::vector<Day> done = { 98, 99 };
    COMPARE(streak(done, 100), 2);
    // ...but one that stopped the day before is broken.
    COMPARE(streak(done, 101), 0);
}

DIL_TEST(Streaks, best_is_the_longest_run)
{
    COMPARE(best_streak({ 1, 2, 3, 10, 11, 20, 21, 22, 23 }), 4);
    COMPARE(best_streak({ 5 }), 1);
}
```

`VERIFY(cond)` and `COMPARE(actual, expected)` fail the test and stop it;
`EXPECT` and `EXPECT_COMPARE` report and carry on. A failing `COMPARE` prints
both values.

### A screen test, written in DIL

`HabitRow`'s whole job is to show what it is given and to say what was tapped,
so that is what its test checks. A **`TestCase`** is a component whose
`test_*` functions are tests, with actions (`tap`, `swipe`, `type`, `back`,
`keyClick`) and checks (`compare`, `verify`, `tryCompare`) built in:

```dil
// tests/habit_row.test.dil
import "../ui/habit_row.dil"

HabitRowTest : TestCase {
    id: tc

    property int checks: 0
    property int opens: 0
    property int streakDays: 3

    Column {
        width: 360

        HabitRow {
            id: row
            width: 360
            name: "Walk"
            doneToday: false
            streak: tc.streakDays
            onCheck: { tc.checks += 1 }
            onOpen: { tc.opens += 1 }
        }
    }

    function init() {
        tc.checks = 0
        tc.opens = 0
        tc.streakDays = 3
    }

    function test_shows_the_name() {
        verify(row.name == "Walk")
        tap("text:'Walk'")
        compare(tc.opens, 1)
        compare(tc.checks, 0)
    }

    function test_check_box_says_check() {
        tap("CheckBox")
        compare(tc.opens, 0)
        compare(tc.checks, 1)
    }

    rows test_streak_line {
        row "none" { days: 0; want: "No streak yet" }
        row "some" { days: 5; want: "5 day(s) in a row" }
    }
    function test_streak_line(days: int, want: string) {
        tc.streakDays = days
        wait(50)
        // The label is found by its text: a tap on a missing one fails the test.
        tap(`text:'${want}'`)
        compare(tc.opens, 1)
    }
}
```

- **Selectors** find what to act on: `"CheckBox"` (a type — the first one),
  `"text:'Walk'"` (by text — the text is quoted; `"text:Walk"` is a "bad
  selector"), `"#id"`, `"role:"`/`"name:"` (by `Accessible.*`),
  `"Column > HabitRow"`, `"Button{text='Save'}"`, `"Label:nth(1)"`.
- **`init()`** runs before each test. The `TestCase` instance is kept for the
  whole file, so reset what tests change.
- **`rows test_x { row "name" { … } }`** is data-driven: the function runs once
  per row, with the row's values as arguments.
- **`wait(ms)`** advances a *virtual* clock: animations and timers run, but the
  test does not actually sleep.

The same thing from C++ uses `dil::test::Screen<T>`, which is handy when a test
needs C++ state set up first (`tests/tst_habit_row.cpp`):

```cpp
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include "habit_row.dil.h"

DIL_TEST(HabitRowScreen, check_box_says_check)
{
    dil::test::ScreenOptions opts;
    opts.width  = 360;
    opts.height = 120;
    dil::test::Screen<ui::HabitRow> s(opts);
    s->set_name("Walk");
    s.settle();                          // frames until nothing moves
    auto checks = s.spy("check");        // the component's own callback
    auto opens  = s.spy("open");
    s.tap("CheckBox");
    COMPARE(checks->count(), 1);
    COMPARE(opens->count(), 0);
}

DIL_TEST(HabitRowScreen, streak_line_follows_the_streak)
{
    dil::test::Screen<ui::HabitRow> s;
    s->set_name("Read");
    s.settle();
    COMPARE(s.find("Label:nth(1)").text(), std::string("No streak yet"));
    s->set_streak(12);
    s.settle();                          // one frame recomputes what reads it
    COMPARE(s.find("Label:nth(1)").text(), std::string("12 day(s) in a row"));
}
```

`s->` is the generated `ui::HabitRow` itself — its getters and setters, typed.
A value set from outside a frame is only recomputed into what reads it at the
next frame; `settle()` always runs one before it waits for the screen to go
idle, so reading the label after it sees the new streak. (A plain `s.frame()`
does the same when nothing animates.)

### What the tests found

The first run of this suite failed, and it is worth saying how, because it is
why tests are worth writing even for a row of a list:

- `test_check_box_says_check` reported `opens: 1, checks: 0`. In the first
  version of `HabitRow` the check box was *inside* the SwipeDelegate's
  `contentItem`, and a tap there went to the delegate. The app looked right and
  every tap on a check box opened the habit instead of ticking it. A probe
  (`tests/guide-creating-an-app/delegate-tap`) narrowed it down: an
  `ItemDelegate`'s content gets its own taps, a `SwipeDelegate`'s does not.
  `HabitRow` now keeps the check box beside the delegate (step 2 shows the
  final version). The DIL bug was fixed on 2026-10-19, so the test is also a
  regression test: a test that catches a framework bug is worth keeping.
- The text selectors were unquoted, and the C++ test set a property without
  drawing a frame — both mistakes in the tests, both now shown corrected
  above.

### Running them

```powershell
.\tests\dil-test.ps1 -Suites samples\habits\tests     # configure, build, ctest; one table
```

or by hand, with any CMake:

```powershell
cmake -S samples\habits\tests -B build\dt-habits
cmake --build build\dt-habits --config Release
ctest --test-dir build\dt-habits -C Release -L dil --output-on-failure
```

`tests\dil-test.ps1` with no arguments runs every suite in the repository —
yours included, since it finds every `CMakeLists.txt` that calls
`dil_add_test()`.

**What about the store?** Testing `Store` means a database. An engine suite
compiles its `.qry` into the test, opens a SQLite
file in a temporary folder per test and fakes the clock — read its
`CMakeLists.txt` when your store grows rules worth that. Pictures can be
checked too: `s.grab().matches("golden/row.png")` compares a rendering with a
stored PNG.

---

## 10. Step 9 — Other languages

Every string a person reads has gone through `dTr()` since step 1, so the app
is ready to be translated. Translations are gettext `.po` files, compiled into
the app as tables — a language costs its strings and nothing else, and one
that is not built in costs nothing.

### Writing translatable text

Three rules, all of which Habits already follows:

```dil
text: dTr("Habits")                                                  // a plain string
text: dTr("%1 of %2 done today").arg(Tracker.doneToday).arg(Tracker.total)   // values as %1, %2
text: dTr("%n day(s) in a row", "", row.streak)                      // a count: plural forms
```

- **Never interpolate inside `dTr`.** `dTr("{a} of {b} done")` would look up
  the *finished* sentence ("3 of 5 done") in the catalog, which is never there.
  dilc warns about it. Use `%1`…`%9` and `.arg()`.
- **Counts use `%n` and the third argument.** The catalog then picks the right
  plural form for the number — one form in Japanese, two in English and
  Portuguese, three in Polish. Without a catalog, the source text is shown as
  written, which is why English source strings are written "day(s)", the
  convention.
- **Do not translate a language's own name** ("English", "Português
  (Brasil)") — it is how its speakers find it in the list.

### The catalog

`dilc --extract-strings` writes a template of every `dTr()` literal. It
checks each file as a build would, so give it what the build gives the
screens: the routes, the queries and the requests.

```powershell
cd samples\habits
..\..\build\dilc\bin\dilc.exe --extract-strings i18n\habits.pot ui\habits.dil ui\habit_row.dil ui\habit_page.dil ui\settings_page.dil `
    --routes ui\routes.nav --queries src\habits.qry --requests src\quotes.req
```

(Before 2026-10-19 `--extract-strings` did not take `--routes`, and a screen
that calls `Nav.*` stopped it with "unknown name 'Nav'";
`tools/docs-guides/creating-an-app/extract_qstr.py`, which reads the source
text instead, is kept for that older dilc.)

Copy the template to `i18n/pt_BR.po`, fill in the header's `Language` and
`Plural-Forms`, and translate each `msgstr` — by hand or in any `.po` editor
(Poedit, Lokalize, Weblate):

```po
msgid ""
msgstr ""
"Content-Type: text/plain; charset=UTF-8\n"
"Language: pt_BR\n"
"Plural-Forms: nplurals=2; plural=(n > 1);\n"

#: ui/habits.dil:96
msgid "Habits"
msgstr "Hábitos"

#: ui/habits.dil:136
msgid "%1 of %2 done today"
msgstr "%1 de %2 feitos hoje"

#: ui/habit_row.dil:60
msgid "%n day(s) in a row"
msgid_plural "%n day(s) in a row"
msgstr[0] "%n dia seguido"
msgstr[1] "%n dias seguidos"
```

An entry left empty falls back to the source text, so a half-translated
catalog is never broken — just partly English.

### Building it in

`dilc --compile-catalog pt_BR.po -o <dir>` turns a `.po` into
`pt_BR.catalog.cpp`, which registers itself when the program starts.
`dil_app()`'s `TRANSLATIONS` does that for each `.po` it names, and adds the
result to the app's sources:

```cmake
# TRANSLATIONS   each i18n/<lang>.po, a table compiled into the app; a language not listed costs nothing
dil_app(
    ...
    SOURCES         main.cpp ${_habits_cpp}
    ...
    TRANSLATIONS    ${CMAKE_CURRENT_SOURCE_DIR}/i18n/pt_BR.po
    ...
    PREVIEW_HARNESS ${_habits_cpp})
```

The preview does not get the catalogs, so it shows the source text.

### Which language

With a catalog built in, **the app follows the system's languages without any
code**: before `dil_main()`, the host hands `dil::i18n` the person's list
(most preferred first) and picks the best match among what the app ships —
`pt-BR` matches `pt_BR`, `pt-PT` falls back to it too, and anything else gets
the source text. When the person changes the system language while the app
runs, it follows (on Android, add `locale` to the activity's
`android:configChanges`, as Habits' manifest does, or the activity is restarted
instead).

An app that lets the user choose calls `dil::i18n::set_language()`. Habits
puts that behind a native function and a setting:

```dil
// globals.dil
native {
#include "src/bridge.h"
#include "src/habit_store.h"
#include "dil/runtime/dil_i18n.h"
}
...
    // "" follows the system's languages; anything else is a language the app
    // ships a catalog for ("pt_BR"), or "en" for the source text.
    function setLanguage(tag: string) native {
        if (tag.empty())
            dil::i18n::set_follow_system(true);
        else
            dil::i18n::set_language(tag.c_str());
    }
```

```dil
// settings_page.dil
    persist property string languageTag: ""   // "" follow the system, "en", "pt_BR"

    // The language is C++'s to set (dil::i18n); the page only remembers it.
    // Applied when the page is built -- at start, since the page is held -- and
    // whenever it changes.
    Component.onCompleted: { Tracker.setLanguage(page.languageTag) }
    onLanguageTagChanged: { Tracker.setLanguage(page.languageTag) }
    ...
        // RadioButtons are exclusive with their siblings: each set of choices
        // is a column of its own, or picking a language would uncheck the theme.
        VerticalLayout {
            width: fill
            height: content
            RadioButton {
                text: dTr("Follow the system")
                checked: page.languageTag == ""
                onClicked: { page.languageTag = "" }
            }
            ...
            RadioButton {
                text: "Português (Brasil)"
                checked: page.languageTag == "pt_BR"
                onClicked: { page.languageTag = "pt_BR" }
            }
        }
```

The theme's three RadioButtons move into a column of their own too. Written as
six siblings, they were *one* exclusive set — the preview showed the theme
unchecked as soon as a language was picked.

Changing the language recomputes exactly the bindings that call `dTr()` and
lays the screen out again, in one frame — no restart.

> The property is `languageTag` because it is what the setting holds (a BCP 47
> tag). A property called `language` works too since 2026-10-19; before that,
> in a component that calls `dTr()`, it collided with the slot dilc uses for
> "the active language changed" (`redefinition of enumerator 'S_language'`;
> the old reproduction is in `tools/docs-guides/creating-an-app/dilc-bug-language/`).

Numbers and dates follow the language too: `n.toLocaleString()` in a binding
groups digits and picks the decimal separator, and `dil::date_format()` writes
dates the language's way. Right-to-left languages mirror the layout
automatically. See [Translations](../dil/README.md#translations) and
[Dates and calendars](../dil/README.md#dates-and-calendars) in the reference.

---

## 11. Architecture: the rules of thumb

Everything the steps did, as rules you can apply to the next app.

### Where state lives

| state | lives in | example in Habits |
| --- | --- | --- |
| what is true for the app (records, rules, results) | C++: a store or an engine | `habits::Store` |
| how that is shown (rows, counts, the selection) | a global's `readonly` properties and `dil::Model`s, written by the bridge | `Tracker.total`, `rows()`, `days()` |
| how *this screen* is shown (a filter, a tab, which dialog) | the screen's own properties | `hideDone`, `nameField.text` |
| a setting a page owns | `persist property` on that page | `SettingsPage.themeMode` |
| a cached answer from the network | `persist property` (small) or the store (large) | `quote`, `quoteAuthor` |
| an error the user should see | a property, not a log line | `Tracker.problem` |
| "this happened" (an export finished) | a global `signal` | `Tracker.exported` |

### The contract file

- **One `globals.dil` per domain**, holding the row structs, the global's
  `readonly` properties, its `signal`s and its native functions. A bigger app
  has several (`Tracker`, `Sync`, `Device`); an app has one, another app several.
- **Native functions are thin.** One line that calls into C++ — never logic.
  The logic is then testable and debuggable as ordinary C++, and the `.dil`
  shows at a glance everything the screens can ask for.
- **Readonly globals are written in one place**, the bridge's `refresh()`,
  driven by the store's change notice. Screens never compute what C++ already
  knows.
- **Ids cross the boundary.** Not row indexes (meaningless once a list is
  filtered), not pointers (nothing keeps them alive).

### Components

- **Data down, events up.** A component takes what it shows as properties
  (`required` when it cannot do without) and reports what happened as
  callbacks. It never reaches out to change what it was given.
- **Small and many.** A component is a C++ class; there is no cost in having
  dozens. One per file, named like the file, except for tiny helpers used by
  one file (`StatCard`).
- **Prefix reads with ids** (`app.habits`, `row.name`, `page.habitId`): it says
  whose property it is at the point of use, and it survives moving code
  between components.
- **Write in handlers, read in bindings.** If you want a binding to "do"
  something, you want a watcher (`onXChanged`) or a handler instead.

### C++

- **The store knows nothing of DIL.** No `ui::` type, no `globals.dil.h`.
  That is what makes it testable from a plain `DIL_TEST`, and reusable from a
  command-line tool or a background job.
- **Pure functions for rules**, with the clock passed in (`streak(done, today)`).
- **One thread owns the store**: the frame thread. Work elsewhere gets a copy
  and comes back with `dil::post()`.
- **Keep models in step, do not rebuild them.** A keyed `sync_rows()` turns
  "here is the new list" into minimal notices, so delegates keep their state.
- **Open things before the first frame** (`main.cpp` → `ensure()`), and make
  the preview's entry point (`rows()`) call the same `ensure()`.

### Build

- **Opt in to what you use** — `ACCESSIBILITY`, `QUERIES`, `REQUESTS`,
  `ROUTES`, `AUDIO`, `BLUETOOTH`, `NOTIFICATIONS`… An app pays (in size, in
  build time) only for the modules it names. `tools\size-report.ps1` shows what
  each costs.
- **Declare, do not scatter.** SQL in `.qry`, HTTP in `.req`, navigation in
  `.nav`: each is checked at build time, and each is the one place to look.
- **Give the preview the same C++** (`PREVIEW_HARNESS`), so what you see on the
  desktop is what the phone runs.

---

## 12. Common mistakes

| symptom | cause | fix |
| --- | --- | --- |
| `error: 'X' is the name of both a component and a type` | a struct and a component share a name (components, structs, enums and globals share one namespace) | rename one: `HabitInfo` for the row data, `HabitRow` for the component |
| `'bump' assigns 'n', so a binding cannot call it; call it from a handler` | a binding calls a function that assigns something | compute in the binding, assign in a handler or a watcher (`onXChanged`) |
| the screen does not update after C++ changed something | C++ wrote a field directly, or changed a model's vector without a notice, or did it off the frame thread | use the setter (`ui::Tracker::set_x`), the model's methods (`VecModel::set/insert/remove`), and `dil::post()` from other threads |
| the screen only updates when you touch it | C++ changed state from another thread without waking the app | `dil::post()` the change (it wakes the host), or `app.request_frame()` |
| a delegate loses its state (swipe, animation) on every change | the model is reset (`assign`, `reset()`) instead of updated row by row | sync by key, as `sync_rows()` does |
| `dTr over a string with { } holes cannot be translated` (warning) | `{x}` interpolation inside `dTr` | `dTr("%1 …").arg(x)` |
| `'Accessible.role' … are left out` (warning) | `Accessible.*` written without `ACCESSIBILITY` | add `ACCESSIBILITY` to `dil_app()`, or drop the lines |
| `'content' is only valid as a width: or height: value` | `content` inside an expression | an `if` block, or a fixed size |
| `'implicitHeight' of a Pane is placed by what it is attached to` | reading a size the layout decides | let the layout decide (`height: content`), or restructure |
| a routed page shows stale data | the page loads in `Component.onCompleted` (once) instead of `routed()` (every time) | load in `function routed()` |
| a held page's route argument flickers or is overwritten | the page is also given that property where it is written | do not bind a routed property where the page is written |
| a setting is lost on Android but not in the preview | saved in `Component.onDestruction`, which a killed app never runs | save as you go (`persist` does), or in `onSuspended` |
| the preview shows nothing from C++ | the C++ is not in `PREVIEW_HARNESS`, or nothing calls `ensure()` in the preview | list the sources there; make the model accessor call `ensure()` |
| a clean build fails on `habits.qry.h` not found | a source including a generated header compiled before it was written | `set_source_files_properties(… OBJECT_DEPENDS …/gen/habits.qry.h)` |
| two sets of RadioButtons uncheck each other | RadioButtons are exclusive with their siblings | put each set in a layout of its own, or a `ButtonGroup` |
| a tap on a control inside a `SwipeDelegate`'s `contentItem` opens the row instead | DIL before 2026-10-19: the delegate took the tap | update DIL; or put the control beside the SwipeDelegate |
| a test's `tap("text:Walk")` says "bad selector" | text selectors are quoted | `tap("text:'Walk'")` |
| a C++ test sees the old value right after `s->set_x(...)` | a setter between frames is recomputed into what reads it at the next frame | `s.frame()` or `s.settle()` before reading |
| `build.ps1` fails reading the manifest | `--` inside an XML comment (not allowed by XML) | use a different dash in manifest comments |

---

## 13. Where to go next

**In this repository**

| to … | read |
| --- | --- |
| know every control and its options | [`docs/dil_controls/`](dil_controls/README.md) |
| talk to Bluetooth devices | [`docs/BLUETOOTH.md`](BLUETOOTH.md) |
| play, record and synthesise sound | [`docs/AUDIO.md`](AUDIO.md) |
| handle what differs between Android, Windows, Linux and macOS (sharing, permissions, files) | [`docs/TARGETS.md`](TARGETS.md) |
| write SQL in `.qry` files in depth | [`docs/qry/`](qry/README.md) |
| chase a layout bug, or memory on Android | [`docs/debugging/`](debugging/) |
| look anything up | [`dil/README.md`](../dil/README.md) — the language, every element, every module |

**Apps to read, smallest first**

| app | what it adds to this guide |
| --- | --- |
| `samples/notes` | a complete app in DIL alone, no C++ |
| `samples/qry`, `samples/api` | the `Query` and `Request` elements, a screen each |

**Sections of the reference this guide leaned on**

[Properties](../dil/README.md#properties) ·
[Functions](../dil/README.md#functions) ·
[Native C++](../dil/README.md#native-c) ·
[Enums, structs and lists](../dil/README.md#enums-structs-and-lists) ·
[Models](../dil/README.md#models) ·
[Globals](../dil/README.md#globals) ·
[Controls](../dil/README.md#controls) ·
[Navigation](../dil/README.md#navigation-routes-and-the-navigator) ·
[Timers for C++](../dil/README.md#timers-for-c) ·
[A background thread](../dil/README.md#a-background-thread-serialworker-and-coalescer) ·
[An app project](../dil/README.md#an-app-project) ·
[The desktop preview](../dil/README.md#the-desktop-preview) ·
[Testing](../dil/README.md#testing)
