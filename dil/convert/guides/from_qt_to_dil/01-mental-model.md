# 1. The mental model

## What DIL is

DIL is a small declarative UI language plus a C++ runtime. You write `.dil`
files; a host tool, `dilc`, turns each one into a `.h`/`.cpp` pair; the pair is
compiled into your Android app like any other C++ and paints itself with DIL's
own draw list and OpenGL ES renderer.

```
 Qt Quick                                DIL
 --------                                ---
 main.qml ──► QML engine (V4 JS/JIT) ──► scene graph      main.dil ──► dilc ──► main.dil.cpp ──► your APK
              QObject + meta-object                                    (build time)     straight-line C++
              runtime binding tracking                                                  no interpreter
```

Everything that can be worked out at build time is. The device runs straight-line
C++; nothing interprets anything.

## The five differences that matter

If you remember only five things, remember these. Every later chapter is a
consequence of one of them.

### 1. There is no engine — so everything is statically known

In QML a binding is a JavaScript expression re-evaluated whenever something it
*happened to read* changes; dependencies are discovered at run time.

In DIL `dilc` reads every binding and works out its dependencies **statically**,
including the *transitive* set a change invalidates, and emits them as a constant
bitmask. A property write is one OR; a frame re-evaluates only the dirty slots,
in topological order, as compiled C++:

```cpp
void MainScreen::set_taps(int v)
{
    if (taps_ == v) return;
    taps_ = v;
    dirty_.or_mask(MainScreen_g::kMasks[MainScreen_g::S_taps]);
}
```

Consequences you will notice:

- **Types are static.** Every property has a type (`int`, `real`, `bool`,
  `string`, `color`, an enum, a `struct`, `list<T>`, ...). There is no
  `var`/`QVariant`, and no JS objects used as ad-hoc maps (there is a typed
  `map<K,V>` for that job).
- **Dependencies must be visible to the compiler.** A function's reads are found
  through every call it makes. When the reads happen in C++ (`native`), *you say
  what they are* with `reads(...)`. See chapter 8.
- **No dynamic features.** No `Qt.binding()` at run time, no `eval`, no storing a
  function in a property and assigning it later (there is `property function`
  for the common case), no loading `.qml` files by URL at run time — a `Loader`
  can only show what was compiled in. A screen a server arranges is a *data
  layout* instead: JSON naming primitives and the components you opt in, shown in
  a `Host` (`DYNAMIC`, chapter 6) — values and actions, never code.
- **Cycles and layout cost are compile-time diagnostics.** `dilc` reports binding
  loops and anchor cycles, and counts the layout passes a screen needs.

### 2. There is no `QObject` — C++ is plain C++

You will not find `Q_OBJECT`, `moc`, signals/slots, `QVariant`, `QString`,
`QList`, `QMetaObject`, `QQmlContext` or `QQmlApplicationEngine`.

- Your back-end classes are ordinary C++ classes (`std::string`, `std::vector`,
  lambdas).
- You expose them to a `.dil` with **`native type`**, **`native object`** and
  **`native element`** declarations, or through **globals** and **`bind`**
  expressions. That is DIL's answer to `qmlRegisterType`, context properties and
  singletons. Chapter 8 walks through each.
- A `signal` in DIL costs one test to emit while nobody listens. A handler
  written in the `.dil` is a direct call. C++ connects as in Qt
  (`screen.picked_signal().connect(lambda)`, `dil::Signal<int>` in your own
  classes): any number of listeners, connections dropped with either end, and
  no allocation per connection once a small pool has grown. No `moc`, no RTTI.

### 3. DIL draws for itself — it is not Qt Quick

The controls (`Button`, `TextField`, `ListView`, `Dialog`, ...) are written **in
DIL** in `dil/controls/`, on top of a small set of primitives. That has three
practical effects:

- Controls follow the same layout model as everything else and can be restyled
  by properties and by *slots* (`background:`, `contentItem:`).
- There are three shipped **styles**: `material`, `simple`, and `material2` —
  which reproduces what Qt Quick Controls' own Material style draws, "to the dp".
  If you are porting a Qt Material app, `material2` is what makes it look
  the same.
- The renderer is **render-on-demand**: an app that is not changing draws no
  frames and uses no CPU. Things that change by themselves (animations, timers,
  flicks, a blinking caret) say so, and the host wakes for them.

### 4. Android (and a Windows preview) — nothing else

The target is a `NativeActivity` on Android (arm64). There is no iOS, no Linux
or macOS desktop *app*, no WebAssembly. The Windows build is the **preview**: the
same generated C++ in a window, for iteration, screenshots and tests (chapter 12).

### 5. One frame thread

All DIL code — bindings, handlers, network callbacks, timers — runs on the
**frame thread**, in order. There is no per-thread `QObject` affinity and no
queued connection to reason about. Work on your own threads returns with
`dil::post(...)` (chapter 8). This makes writing a screen's property from a
network callback exactly as ordinary as writing it from `onClicked`.

## What you keep

Plenty of Qt carries over unchanged in *meaning*:

| Qt / QML | in DIL |
| --- | --- |
| Item tree, `id`, `parent`, `z`, `visible`, `opacity`, `enabled` | same |
| `anchors.*`, `Row/Column/Flow/Grid`, `RowLayout`, `Layout.*`, `StackLayout` | same names, same rules (chapter 4) |
| `Rectangle`, `Text`, `Image`, `Flickable`, `MouseArea`, `TapHandler`, ... | same names |
| Qt Quick Controls: `Button`, `Switch`, `Slider`, `ComboBox`, `Dialog`, `Menu`, `Drawer`, `StackView`, `SwipeView`, `TabBar`, `ToolBar`, `ApplicationWindow`... | same names (chapter 5) |
| `property`, `signal`, `alias`, `default property`, `required property`, `readonly property` | same |
| `Repeater`, `ListView`, `GridView`, `PathView`, `TableView`, `TreeView`, `ListModel`, `DelegateModel`, `SortFilterModel` | same names (chapter 6) |
| `states`, `Transition`, `Behavior`, `NumberAnimation`, `SpringAnimation`, ... | same (chapter 7) |
| `Connections`, `Binding`, `Timer`, `Loader`, `Instantiator`, `Component` | same |
| `qsTr`, `qsTranslate`, `.po` catalogs | same idea, `.po` compiled by `dilc` (chapter 9) |
| `Settings` (QtCore), `StandardPaths`, `Qt.platform.os`, `Qt.openUrlExternally` | present |

What changes is mostly the *typing discipline* and everything at the C++ side of
the fence.

## What you give up (headline list)

The long list is chapter 13. The items Qt developers hit first:

- No `QObject`, no meta-object system, no `Q_PROPERTY`; no `QVariant`.
- No Qt containers in the API; the model types are `dil::Model<T>` and
  `dil::VecModel<T>`.
- No `QNetworkAccessManager`, `QJsonDocument`, `QSqlDatabase`, `QXmlStreamReader`,
  `QtBluetooth`, `QtPdf`, `QtMultimedia`, `QtWebEngine` — DIL has its own modules
  with similar shapes (chapters 10–11), `QWebSocket` and audio (`MediaPlayer`,
  `SoundEffect`) among them. No WebView, no video.
- No Qt Quick 3D, Qt Charts, Qt Location, particles, `MapView`.
- No run-time loading of QML; no `Qt.createQmlObject` (there is a typed
  `Card.create(container, {...})` instead — see the reference's "Creating while
  running"). For layouts that arrive while running, JSON documents in a `Host`
  (the reference's "Layouts from data").
- Bidirectional text, shaping (Arabic, Indic, Thai), colour emoji, hyphenation and per-locale number
  and date formats exist but are **opt-in** in the build (`TEXT`, `LOCALES`, `HYPHENATION`, chapter 9);
  without them a line is laid out left to right, a glyph a character.
- Only one screen, and one window, unless you use the `Window` element (a second
  full-screen layer on Android).

## Two ideas worth internalising early

**A component is a named thing in a file, not a file.** In QML `Card.qml` *is*
the type `Card`. In DIL a file may declare several components, each named:

```dil
Badge : Rectangle {
    property string label: ""
    radius: 8
    Text { text: label }
}

Card : Item {
    Badge { label: "3" }
}
```

A component *is* its root element. `import "other.dil"` brings another file's
components, enums, structs and globals into scope; every `.dil` must also be
listed in the build (chapter 2).

**Assignment replaces a binding, as in QML.** Since the 2026-09 "QML semantics"
work, a handler that assigns a derived property replaces its binding — exactly
QML's rule. `readonly` properties, and properties driven by a state, an
animation or a repeated block, keep an error instead. For a value that must stay
linked both ways, use `<=>` (chapter 3).
