# DIL for beginners

Short, step-by-step guides — one per DIL module or feature — for someone who
has never used DIL, and has written little or no code before. Each one
explains the idea in plain words, shows the smallest example that works, and
points to the full guide and the reference for the rest.

Every example on these pages is compiled by `dilc` (and the C++ by a real
C++ compiler) whenever `tests/guide-beginners/beginners-docs-test.ps1` runs,
so what you copy from here builds.

## Read these first, in order

| | guide | you learn |
| --- | --- | --- |
| 1 | [Your first app](01-your-first-app.md) | copy the template, run it on the computer and a phone |
| 2 | [The DIL language](02-the-language.md) | elements, properties, bindings, handlers, functions |
| 3 | [Layout and controls](03-layout-and-controls.md) | rows, columns, anchors, buttons, fields, styles |
| 4 | [Lists and models](04-lists-and-models.md) | structs, lists, `for`, `ListView` |
| 5 | [The platform](05-the-platform.md) | screen size, dark mode, saved settings, clipboard, files, links |
| 6 | [Talking to C++](06-talking-to-cpp.md) | `bind`, native functions, globals, threads |

If C++ is new to you, read [C++ for DIL](../CPP_FOR_DIL.md) before guide 6 —
it teaches the part of C++ a DIL app uses.

## Then pick the modules you need

**Data and the network**

| | guide | module | switch on with |
| --- | --- | --- | --- |
| 7 | [Networking](07-networking.md) | `dil::net` | — |
| 8 | [JSON](08-json.md) | `dil::json` | — |
| 9 | [Declared requests](09-declared-requests.md) | `.req`, `Request` | `REQUESTS` |
| 10 | [SQL databases](10-sql.md) | `dil::sql`, `.qry`, `Query` | `SQL`, `QUERIES` |
| 11 | [ZIP and XML](11-zip-and-xml.md) | `dil::zip`, `dil::xml` | — |
| 12 | [Documents](12-documents.md) | `dil::doc`, `DocumentPage`, PDFium | `PDFIUM` for PDFs |
| 13 | [Encryption and secrets](13-crypto-and-secrets.md) | `dil::crypto`, `dil::secret` | — |

**Devices and the system**

| | guide | module | switch on with |
| --- | --- | --- | --- |
| 14 | [Bluetooth](14-bluetooth.md) | `dil::bt` | `BLUETOOTH` |
| 15 | [Audio](15-audio.md) | `dil::audio`, `Audio`, `SoundEffect` | `AUDIO` |
| 16 | [Notifications](16-notifications.md) | `dil::notify`, `Notification` | `NOTIFICATIONS` |
| 17 | [Background work and downloads](17-background-work.md) | `dil::work`, `Work` | `BACKGROUND_WORK`, `DOWNLOADS` |
| 18 | [Alarms](18-alarms.md) | `dil::alarm` | `ALARMS` |
| 19 | [Push messages](19-push.md) | `dil::push` | `PUSH` |
| 20 | [Keeping an app alive](20-keep-alive.md) | `dil::keepalive` | `KEEP_ALIVE` |
| 21 | [The photo library](21-photo-library.md) | `dil::media` | `MEDIA_LIBRARY` |

**Desktop apps**

| | guide | module | switch on with |
| --- | --- | --- | --- |
| 22 | [More than one window](22-windows.md) | `Window`, `Windows`, `dil::windows` | — |
| 23 | [The system tray](23-system-tray.md) | `SystemTrayIcon`, `dil::tray` | `SYSTEM_TRAY` |
| 24 | [Starting programs](24-processes.md) | `Process`, `dil::process` | `PROCESS` |

**More**

| | guide | module | switch on with |
| --- | --- | --- | --- |
| 25 | [Layouts from data](25-layouts-from-data.md) | `dil::dyn`, `Host` | `DYNAMIC` |
| 26 | [Translations](26-translations.md) | `dTr`, catalogs | `TRANSLATIONS` |
| 27 | [Testing](27-testing.md) | `dil::test` | `dil_add_test()` |
| 28 | [Debugging](28-debugging.md) | `dil/debug`, DILdbg, the inspector | — |

"Switch on with" is the word you add to `dil_app(...)` in your app's
`CMakeLists.txt`. A dash means nothing is needed: a module you do not use
costs your app nothing either way.

## After these

- [Creating an app](../CREATING_AN_APP.md) — one complete app, built step by
  step, with the architecture that keeps it easy to change
- [All the guides](../README.md) — controls, graphics, animation,
  accessibility, performance, release
- [The reference](../../dil/README.md) — everything, specified
