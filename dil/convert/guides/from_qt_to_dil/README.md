# From Qt to DIL

A guide for developers who know Qt / QML and want to write (or port) an
Android app in **DIL**, the Declarative Interface Library in this repository.

It starts with the basics — what DIL is, how a project is built, how the
language maps onto QML — and then goes module by module through the parts
where DIL and Qt differ most: C++ integration, models, networking, SQL, files,
Bluetooth, testing.

This guide is a *bridge*, not a second reference. Every DIL feature it mentions
is specified in [`dil/README.md`](../../../README.md) (the reference, ~9,000
lines); when a chapter says "see the reference" that is where to look.

## How to read it

| If you... | read |
| --- | --- |
| have never seen DIL | chapters 1–3 in order, then skim 4–7 |
| are porting a QML screen | 3, 4, 5, 6, 7, then 13 (checklist) |
| are porting a C++ back end (QObject, models, QNetworkAccessManager, QSql...) | 8, 10, 11 |
| want the "what is *not* there" list | 13 |

## Chapters

**Part 1 — the basics**

1. [The mental model](01-mental-model.md) — what DIL is, and the five big differences from Qt
2. [A project: build, run, preview](02-project-build-run.md) — CMake, `main.cpp`, `.qrc`, the desktop preview
3. [The language](03-language-basics.md) — components, properties, bindings, types, functions, statements, units
4. [Layout](04-layout.md) — anchors, positioners, `Layout.*`, sizes, scrolling
5. [Controls and styles](05-controls-and-styles.md) — Qt Quick Controls names, `Material.*`, `Theme`, slots
6. [Models and views](06-models-and-views.md) — `ListModel`, `Repeater`, `ListView`, `QAbstractItemModel`
7. [Input, animation and states](07-input-animation-states.md)

**Part 2 — the modules where DIL differs from Qt**

8. [C++ back ends](08-cpp-backend.md) — `QObject`, `Q_PROPERTY`, `qmlRegisterType`, threads, timers, `QSettings`
9. [Text, images, i18n and the platform](09-text-images-i18n-platform.md)
10. [Networking](10-networking.md) — `dil::net`, `.req`, the `Request` element, `dil::json`
11. [Data, files and devices](11-data-files-devices.md) — `dil::sql` and `.qry`, zip, XML, PDF, pickers, Bluetooth
12. [Testing and tooling](12-testing-and-tooling.md) — `dil::test`, the preview, hot reload
13. [Porting checklist and gaps](13-porting-checklist.md) — workflow, lookup tables, what DIL does not have
14. [The converter: `qt2dil`](14-the-converter.md) — the workflow of chapter 13 as a tool: what it converts, the report, its limits

## The one-page summary

- DIL **compiles** `.dil` files to C++ with `dilc` at build time. There is no QML
  engine, no JavaScript engine and no `QObject` on the device.
- The language is **QML-shaped and statically typed**. Most QML you know
  (`Rectangle`, `anchors`, `Layout.fillWidth`, `onClicked`, `Repeater`,
  `states`, `Behavior`, `Connections`, `qsTr`) works, spelled the same way.
- Bindings are analysed **at build time**: each property write is one bitmask OR,
  and only what actually depends on it is recomputed.
- The app runs on Android as a `NativeActivity` with DIL's **own renderer**
  (OpenGL ES) — not Qt Quick's scene graph. The APK for an empty app is ~230 KB.
- There is a **desktop preview** (Windows) with hot reload and an inspector; it
  runs the same generated C++ as the phone.
- C++ is plain C++ (`std::string`, `std::vector`, lambdas). The Qt containers,
  signals/slots and `QVariant` have no counterpart; DIL has smaller, typed
  replacements — covered in chapter 8.
- Networking, JSON, SQLite, ZIP, XML, PDF, Bluetooth, tests: all **DIL modules
  you opt into**; an app that never names one links none of it.

## Conventions used in this guide

- Snippets marked `qml` are Qt/QML as you would write it today; snippets marked
  `dil` are DIL. Most `dil` snippets also work if you paste the QML form —
  DIL accepts both spellings (see chapter 3, "Two dialects").
- Paths are relative to the repository root.
- The examples were written from the reference and from apps converted by hand; they follow constructs the reference documents, but they are
  not all compiled as part of this guide. When one disagrees with `dilc`, the
  compiler wins — and please fix the guide.

## Worked examples in this repository

The `samples/` (`blank`, `notes`, `fetch`, `sql`, `btprobe`, `docpage`,
`pickprobe`, ...) each isolate one module.
