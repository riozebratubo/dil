# 13. Porting checklist and gaps

## Workflow that has worked five times

> The mechanical part of this loop is now a tool: see [chapter 14, `qt2dil`](14-the-converter.md). It writes
> the DIL project, numbers every TODO and reports the DIL gaps; the manual loop below is what you do with
> what it leaves.

Apps converted this way followed the same loop:

1. **Audit the QML against DIL.** List every QML element, property and handler
   the app uses that DIL lacks (`dilc --dump-schema` prints what DIL has; qt2dil's
   `CONVERSION.md` lists the gaps it meets, chapter 14). Fix the gaps **in DIL**,
   not with workarounds in the app — this was an explicit project rule.
2. **Port the C++ first, in plain C++.** Replace `QString` → `std::string`,
   `QList/QVector` → `std::vector`, `QMap/QHash` → `std::map/unordered_map`,
   `QDateTime` → your own or `std::chrono`, `QFile` → `<filesystem>`,
   `QJson*` → `dil::json`, `QSql*` → `dil::sql`. Keep the same design; unit-test
   it (an app: 309 tests green before any UI was touched).
3. **Add the bridge.** A `global` or `native object` exposing the C++ services to
   the `.dil` (chapter 8), with `reads()` on anything a binding calls.
4. **Port the QML screen by screen** in vertical slices. Keep the QML's structure
   (qt2dil's `CONVERSION.md` scores each screen's element sequence against its
   `.qml`, chapter 14). Set `STYLE material2` and `COLORS qml` first.
5. **Compare in the preview** at the device size, then on a phone, side by side
   with the Qt build.
6. Translations: reuse the string sheets via `dil::dyntr`, or migrate to `.po`.

## Type and class lookup

| Qt | DIL / C++ replacement |
| --- | --- |
| `QString` | `std::string` (UTF-8) |
| `QStringList` | `std::vector<std::string>` / `list<string>` |
| `QVariant`, `QVariantMap`, `QVariantList` | a typed `struct`, `list<T>`, `map<K,V>`; for open data `dil::json::Value` |
| `QList<T>`, `QVector<T>` | `std::vector<T>` |
| `QMap`, `QHash` | `std::map`, `std::unordered_map`; `map<K,V>` in `.dil` |
| `QDate`, `QDateTime`, `QTime` | `date` (in `.dil`), `std::chrono` / your own in C++ |
| `QUrl` | `std::string`; `dil::net::Url` for parsing/resolving |
| `QByteArray` | `std::string` (bytes) or `std::vector<uint8_t>` |
| `QColor` | `dil::Color` / `color` |
| `QPointF`, `QSizeF`, `QRectF` | `dil::Point/Size/Rect` (`w`/`h` in C++) |
| `QFont` | `dil::Font` / `font` |
| `QImage` | decoded by DIL's PNG/JPEG/GIF (WebP/AVIF/HEIC opt-in); `dil::Image` in `.dil` |
| `QPainter` | `dil::Painter` (a subset) in a `native element` |
| `QObject::connect` | callbacks / `connect(std::function)` on native objects |
| `QTimer` | `dil::every/after`, `Timer` element |
| `QSettings` | `persist property`, `dil::settings` |
| `QNetworkAccessManager` | `dil::net` |
| `QJsonDocument` | `dil::json` |
| `QSqlDatabase` | `dil::sql` (+ `.qry`) |
| `QXmlStreamReader` | `dil::xml::Reader` |
| `QRegularExpression` | `RegExp` (compiled; no lookbehind/named groups) |
| `QTranslator` | `.po` catalogs, `dil::i18n`, `dil::dyntr` |
| `QThread`/`QtConcurrent` | `std::thread` + `dil::post`, `dil::SerialWorker` |
| `QAbstractListModel` | `dil::Model<T>` |
| `QQuickPaintedItem` | `native element : PaintedItem` |
| `QQmlApplicationEngine` | `dil::Application` |
| `QGuiApplication::clipboard()` | `Clipboard` (text, a picture, files) |
| `QDesktopServices::setUrlHandler` | `dil_app(LINKS ...)` + `Inbound` |
| `QStandardPaths` | `StandardPaths` |
| `QtBluetooth` | `dil::bt` |
| `QtPdf` | PDFium module |
| `QtTest` / Qt Quick Test | `dil::test` |

## QML lookup

| QML | DIL |
| --- | --- |
| `import QtQuick`, `import QtQuick.Controls` | not needed (accepted and ignored) |
| `Item { }` file as a type | `Name : Item { }` in any file |
| `var x` property | typed property, `struct`, `list<T>`, `map<K,V>` |
| `function f(a, b)` | ok; types inferred from the first call |
| `Qt.binding(...)` | `<=>`, a bound property, or `Binding {}` |
| `Qt.createComponent(...).createObject(...)` | `Card.create(container, {...})` |
| `stack.push("X.qml", { a: 1 })` from another file, `Nav.push("X", {...})` singletons | a route in a `.nav` (`route x(a: int) -> X`), `Nav.x(1)`, and a `Navigator` beside the stack |
| a page's `Component.onCompleted` that loaded data each time it was pushed | `function routed()` on the page |
| `Loader { source: "x.qml" }` | `Loader { sourceComponent: ... }` (compiled-in); a layout a server sends: `Host { source: "x.json" }` with `DYNAMIC` (chapter 6) |
| `model.modelData` | same |
| `Qt.quit()` | `app.quit()` from C++ |
| `Qt.callLater` | `dil::after(0, ...)` from C++ |
| `console.log` | ok → logcat |
| `Qt.platform.os` | ok |
| `Qt.openUrlExternally` | ok |
| `Component.onCompleted` | ok |
| `Settings {}` | ok, or `persist property` |
| `Screen.*` | ok, in dp |
| `XMLHttpRequest`/`fetch` | `dil::net` / `.req` |
| `SoundEffect`/`Audio`/`MediaPlayer` | ok, with `AUDIO` (chapter 11) |
| `Video`/`VideoOutput` | **none** |
| `WebView` | **none** |

## What is *not* there

An honest inventory, collected from the reference's "Known limits" and the audits.
If your app needs one of these, decide early.

**Runtime / language**

- `Qt.binding()` at run time; storing a function in a property at run time (a
  replaceable `property function` covers common cases); `Loader.source` by URL;
  `Popup.contentChildren`; `Qt.createQmlObject`.
- A `ListModel` with no `ListElement` and no typed `append` (dilc can't know the
  row type); roles holding lists.
- `Repeater.itemAt`; `onItemRemoved` sees only the index.
- A string literal inside an interpolation hole; kebab-case identifiers.
- Regular expressions: lookbehind, named groups, `\p{}`, `lastIndex`.
- `map<K,V>` has no literal and no `for k, v in m`.
- A binding cannot read another instance's derived property through a handle.
- `on<Property>Changed` on a built-in element inside a repeated block/delegate is
  refused unless the runtime reports that property by itself (`active`,
  `contentY`, TextInput `text`); bind a property of your own and watch that.
- `Layout.fillWidth`, `LayoutMirroring.enabled`, anchors' lines, `layoutDirection`,
  `flow` cannot be read back.
- A `StackLayout` has no `count`.
- A `Flickable`'s `contentX/Y` are set from handlers, never bound.
- A `SplitView` pane's `Layout.preferredWidth` does nothing.

**Rendering / input**

- One `ShaderEffect` per element (a vertex stage, other items' layers and
  pictures as textures are all there); one `layer.effect` kind per layer -- chain
  them with `MultiEffect`; blurs reach 384 px.
- `PathPercent` inside a `ShapePath` is ignored; `PathText` is unshaped.
- A Canvas's `getImageData`/`toDataURL`/`save` inside `onPaint` on Vulkan or
  Metal give empty pixels; call them from a handler. Text with a gradient or
  pattern style is drawn in one colour.
- An element in perspective (`Rotation.axis`, `Matrix4x4`) is drawn back as a
  16x16 grid through a layer; a backdrop-reading `layer.blendMode` on it does not
  follow the projection.
- Complex text (bidi, shaping, emoji, hyphenation, CLDR locales) is opt-in: add `TEXT bidi shaping emoji`,
  `LOCALES ...` and `HYPHENATION ...` to `dil_app()` where the Qt app relied on QTextLayout/QLocale.
- PathView: no motion signals other than the polled `moving/flicking/dragging`.
- TableView/TreeView: no app-made `ItemSelectionModel` (the view holds the
  selection; `selectionModel:` is not there), `alternatingRows` only sets
  `alternate`, `AnyKeyPressed` does not type its key, an editor's `onAccepted`
  is replaced by the table's Return/Escape, and `expandToIndex`/`rootIndex` take
  a path of child indexes (`expandToPath`, `rootPath`).
- `DragHandler`/`PinchHandler` have no `target`; a Pinch follows two fingers.
- APNG (the first frame shows), 12-bit and arithmetic JPEG. WebP, AVIF and HEIC need
  `IMAGE_WEBP` / `IMAGE_AVIF` / `IMAGE_HEIC` in `dil_app()`.
- Text selection bar labels are English (not translated).

**Modules**

- No counterpart in DIL (none appears in the reference): Qt Quick 3D, Charts,
  Location, Positioning, Sensors, Multimedia video, WebEngine, NFC,
  SerialPort, Virtual Keyboard, Widgets, particle systems.
- Video, a media session (lock-screen controls), audio device lists; camera as a
  live preview stream (only capture via the system camera).
- iOS, desktop apps (only the Windows preview), Wayland/X11.

**Behaviour differences you will meet**

| Area | Qt | DIL |
| --- | --- | --- |
| Binding tracking | dynamic | static; `reads()` for native |
| Change notification from C++ | `NOTIFY` signal | `set_<name>()`, or poll via `bind`/`read` getters |
| `width`/`height` read | input value | laid-out result |
| Threads | QObject affinity, queued signals | one frame thread; `dil::post` |
| Idle CPU | scene graph tick when animating | render-on-demand; zero when nothing changes |
| Fling | Qt's | Android `OverScroller` |
| Colours (`#aarrggbb`) | QML order | CSS order unless `COLORS qml` |
| A child wider than a `Column`'s (or `Flow`'s) given width, or taller than a `Row`'s given height | keeps its own size and overflows | measured against the positioner's size, so shrunk to it (`Grid` keeps it) |
| Units | logical px (Qt) | dp; `sp` for text; `px` for device pixels |
| Translations | `.ts` / `.qm` | `.po`, compiled to C++ |
| Cleartext http | permitted by Qt | refused by Android unless allowed per request |
| Error handling | exceptions/`QSqlError`/signals | values (`Response::error`, `Outcome::failure`) |

## Gotchas people actually hit

1. **The screen only updates when I touch it.** Something changed off-frame
   without asking for one — call `request_frame()`/`dil::wake_host()`, or use
   `dil::post` from other threads.
2. **A native function used in a binding never re-evaluates.** Missing or wrong
   `reads(...)`.
3. **I set an element field from C++ and it snapped back.** You bypassed DIL. Use
   `self.set_<name>()`.
4. **Transparent colours look wrong.** `#aarrggbb` vs CSS order (`COLORS qml`).
5. **Icons show as empty boxes.** Private-use glyphs (Font Awesome) dropped when
   a file was rewritten by a tool; or a run-time-named SVG isn't in `ICONS`.
6. **A list thumbnail costs seconds.** Missing `sourceSize`.
7. **Layout flicker / one-frame-late values.** A binding reads a laid-out size that
   depends on itself; compute from inputs. Check the layout-pass count in the
   preview inspector.
8. **A `qsTr` inside a handler isn't in the `.pot`.** Move the text into a
   binding, or add the entry by hand.
9. **`ListModel` compile error about missing rows.** Add one `ListElement`, or
   `append` a typed literal.
10. **Cleartext server fails on Android.** Opt in per request (`tls cleartext on`)
    and set the manifest's network config as needed.
11. **Two `operator==` for a native struct** → ambiguous overload. Let dilc's one
    stand (or don't write yours).
12. **A component named like a built-in** (`Row`, `Item`, `StackLayout`) is
    refused; likewise a `global Theme` next to the shipped controls.
13. **Written in the wrong direction**: `{x}` in a `.qry` *binds*; in a `.dil`
    string it *writes text*.
14. **Case runners / suites use a stale dilc.** After changing the compiler,
    rebuild the dilc the suites use (see `tests/dil-test.ps1` notes) or they test
    the old one.
15. **A backgrounded phone lost a step.** Android may doze the device between
    `adb` steps; wake it before scripted taps.

## Where to go next

- The reference: [`dil/README.md`](../../../README.md).
- Working code: `samples/*`.
