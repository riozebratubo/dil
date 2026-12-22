# 9. Text, images, i18n and the platform

## Translations

`qsTr()` and `qsTranslate()` are QML's, including plurals:

```qml
Text { text: qsTr("Inbox") }
Text { text: qsTr("%n unread message(s)", "", unread) }
Text { text: qsTranslate("Toolbar", "Open") }
Text { text: "{total.toLocaleString()} in all" }        // 1,234.50 or 1.234,50
```

| Qt | DIL |
| --- | --- |
| `.ts` files, `lupdate`, `lrelease` → `.qm` | gettext `.po` files; `dilc --extract-strings` → `.pot`; `dilc --compile-catalog fr.po -o gen` → `fr.catalog.cpp` |
| `QTranslator::load`/`installTranslator` | catalogs register themselves at start-up; `dil::i18n::set_language("fr")` |
| `QLocale` | `toLocaleString()` on numbers; dates follow the active language; `LOCALES` adds CLDR's tables for the locales listed |
| `Qt.locale(name)`, `toLocaleString(locale, format, precision)`, `Number.fromLocaleString` | the same, a Locale being its name (a string) to DIL; a locale not in `LOCALES` uses DIL's rules without a table |

```powershell
dilc --extract-strings build\app.pot ui\main_screen.dil ui\stat_card.dil
dilc --compile-catalog fr.po -o build\gen       # -> build\gen\fr.catalog.cpp
```

Compile the generated file into your app like any source. A language costs its
strings and nothing else. `Plural-Forms` picks one of four rules (one form,
one/other, zero-one/other, Slavic three). An untranslated entry falls back to the
source.

Things to know:

- A binding that calls `qsTr` reads the active language; switching recomputes
  exactly those bindings *and* re-lays out the screen (translated text measures
  differently), in one frame.
- **Neither host sets the language from the phone's own** — the app calls
  `set_language()`.
- Right-to-left languages (Arabic, Hebrew, Persian, Urdu, ...) also turn on
  layout mirroring for every screen that doesn't say otherwise. A `Text` that writes no
  `horizontalAlignment` is aligned by the direction of each paragraph, and one that writes
  `AlignLeft` is mirrored with the layout, as in QML.
- **Right-to-left and complex scripts are opt-in.** List `TEXT bidi` for Unicode's
  bidirectional algorithm (mixed Hebrew/Arabic and Latin, numbers, brackets; caret,
  selection and hit-testing in `TextInput`), `TEXT shaping` for HarfBuzz (Arabic joining,
  Indic conjuncts, Thai, combining marks) and `TEXT emoji` for colour emoji, in
  `dil_app()`; `LOCALES de ar-EG ...` for CLDR number, date and time formats
  (native digits, Indian grouping, month names in the genitive...); `HYPHENATION en de`
  with `hyphenation: true` on a `Text`. An app that lists none pays nothing. See the
  reference's "Complex text".
- `--extract-strings` only searches **bindings and property values**; a `qsTr` in
  a handler works at run time but isn't extracted (nor is one in an `onFinished`).
  Translator comments (`//:`) aren't extracted.
- **`dil::dyntr`** is a *separate*, hand-fed translator for apps that carry their
  own translation tables (an app, another app): a plain `Translator` class with
  `registerLanguages`, `setActiveLanguage` (unknown code = no-op), `t()`, `ts()`
  (`%1/%2` substitution) and a `revision()` a global publishes so that a language
  switch recomputes exactly the bindings that translate.

## Dates

A `date` is a day + time of day on a zone's clock -- the phone's unless it says
otherwise -- one 12-byte value type (`dil::Date`) with JS names:
`Date.ymd(2026, 8, 21)` (month 0-based, September), comparisons, and
language-aware formatting. It covers what `QDateTime` and `QTimeZone` do:
`toZone("Asia/Tokyo")`, `toUTC()`, `toLocalTime()`, `Qt.ISODate`/`Qt.RFC2822Date`,
`Date.fromString()` (ISO 8601 or a pattern), `addSecs`/`secsTo`, plus
`toRelative()` ("3 days ago"). Zones come from the system's own tz data. A date
is a value: `withTime(9, 30)` where JS writes `setHours(9, 30)`. See the
reference's "Dates and calendars".

## Strings and regular expressions

- String methods are JS-shaped; indexes count **code points**, not UTF-16 units
  (an emoji is one index); `characterCount` counts grapheme clusters. Case mapping
  is Unicode's, not a locale's (no Turkish dotless i); `localeCompare` has no
  collation tables; no `normalize`.
- **Regular expressions:** a literal `RegExp("...")` is compiled to C++ at build
  time and needs nothing. A pattern built at run time needs the `REGEX` keyword in
  CMake (links the parser + interpreter). No lookbehind, named groups or `\p{…}`
  classes, no `lastIndex`, and it gives up after four million backtracking steps.
  (Qt's `QRegularExpression` is PCRE2: expect to simplify patterns.)
- A string literal can't appear inside an interpolation hole.

## Images

```qml
Image {
    source: "images/photo.jpg"
    fillMode: Image.PreserveAspectCrop
    sourceSize.width: 240
    height: 96
    asynchronous: true
}
```

| Qt | DIL |
| --- | --- |
| `Image`, `fillMode` (Stretch, PreserveAspectFit/Crop, Tile*, Pad), `mirror`, `smooth` | same; `horizontalAlignment` / `verticalAlignment` |
| `sourceSize` | the size to **decode** at, a bound: a JPEG scales its IDCT by halves then box-filters; never enlarged. *Always set it for list thumbnails* |
| `status` (Null/Ready/Loading/Error) | same numbers 0..3 |
| `BorderImage`, `AnimatedImage` (GIF; animated WebP and AVIF with their words) | same; frames decoded one at a time, a frame ahead |
| `image://provider/...` | `dil::add_image_provider("swatch", &provider)`; paths, `file:///` URLs and byte providers also work |
| `.svg` | **compiled at build time to paths** (no rasteriser at run time); `tint` *replaces* an SVG's colours; `sourceSize` is meaningless; unsupported features (gradients, `use`, `text`, `clipPath`, `filter`, dashes, markers) are a **build error naming the file and line** |

Formats: PNG (every colour type and depth, 16-bit and 1/2/4-bit included, interlaced or not), JPEG (baseline and progressive, no 12-bit
or arithmetic), GIF. Opt-in, a `dil_app()` word each: WebP (`IMAGE_WEBP`: lossy,
lossless, alpha, animated), AVIF (`IMAGE_AVIF`: 8/10/12-bit, alpha, grids,
sequences, through dav1d) and HEIC (`IMAGE_HEIC`: the platform's decoder --
Android 9+, Apple, Windows with the Store's HEIF/HEVC extensions; none on Linux).
**Not supported:** APNG (its first frame shows). A tiled Image stops tiling above 4,096
quads.

Memory model: a texture is shared by every Image naming the same source at the
same `sourceSize`. Files shipped with the app are never freed; things found at
run time (paths, `file://`, providers) are evicted least-recently-shown-first
past a 64 MB decoded budget, never while an Image shows them. **A file replaced
under the same path isn't noticed while its old picture is held.** An
`AnimatedImage` keeps one canvas and reads its frames one at a time. Decode runs
on a worker pool sized by cores.

Writing images: `grab_to_file`, PNG/JPEG writers and deflate exist (`dil_png_write`,
`dil_jpeg_write`) — see the reference's "Writing images".

Layers and effects: an element can be a `layer` with one effect (blur up to ~48
px radius at half resolution, shadows, colorize...). A layer is drawn at the
element's size then transformed, so scaling up magnifies (no `layer.textureSize`).

## Icons

`icon.source` on controls and `Image { source: "icons/{name}.svg" }` go through
the SVG path compiler. Run-time-named icons need `ICONS <dir>` in CMake so they
are compiled and found by path relative to the asking `.dil`.

## Rich text and Markdown

`Text { textFormat: Text.StyledText / RichText / MarkdownText }` and `TextEdit`
(read-only selection and copy over rich text). A subset of HTML/Markdown. For
long reflowable documents there's a dedicated `dil::doc` module and
`DocumentPage` element (used by an app's port for EPUB/MOBI).

## Platform: `Screen`, `Application`, `Clipboard`, `Platform`

Instead of `QGuiApplication`/`QScreen`/`QClipboard`/Android JNI snippets:

| Want | Write |
| --- | --- |
| density, size, orientation, dark mode, font scale | `Screen.devicePixelRatio`, `.width/.height` (dp), `.orientation`, `.darkMode`, `.fontScale` |
| safe area / keyboard | `Screen.safeTop/Bottom/Left/Right`, `Screen.keyboardHeight`, `Screen.visibleHeight` |
| fullscreen / immersive | `ApplicationWindow { visibility: Window.FullScreen }` or `Platform.setFullScreen(b)`; read the live state with `Screen.fullScreen` (follows F11 too, DIL only) |
| edge to edge | `ApplicationWindow { edgeToEdge: true }`, `Platform.setEdgeToEdge(b)` |
| navigation bar hidden, status bar kept | `ApplicationWindow { hideNavigationBar: true }`, `Platform.setHideNavigationBar(b)` (DIL only) |
| top band colour (full screen / nav bar hidden) | `ApplicationWindow { topGapColor: header.color }` (DIL only; icons pick black/white) |
| keep awake | `Platform.setKeepAwake(b)` |
| haptics | `Platform.vibrate(ms)` (1..80 ms; needs `VIBRATE`) |
| runtime permissions | `Platform.hasPermission("android.permission.CAMERA")` (bindable), `Platform.requestPermission(name, ...)` |
| clipboard | `Clipboard.text`, `Clipboard.setText(s)` (reading shows Android 12+'s toast, so read only on demand) |
| clipboard picture / files (`QClipboard::image()`, `QMimeData::urls()`) | `Clipboard.hasImage`, `Image { source: Clipboard.image }`, `Clipboard.saveImage(path)`, `Clipboard.setImage(path)`, `Clipboard.files`, `Clipboard.setFiles(paths)` -- pictures travel as files |
| deep links (`QDesktopServices::setUrlHandler`, Android intent filters, `CFBundleURLTypes`) | `dil_app(... LINKS myapp: https://host/path)` and `Inbound { onLinkOpened: ... }`; `inbound.launchUrl` for the one that started the app |
| receiving a share (an `ACTION_SEND` activity, an iOS share extension) | `dil_app(... SHARE_IN text/plain image/*)` and `Inbound { onShared: ... }` (text, files as readable copies, MIME types) |
| open a link | `Qt.openUrlExternally(url)` |
| OS | `Qt.platform.os` (`"android"`, `"windows"`, ...) |
| paths | `StandardPaths.standardLocations(StandardPaths.DownloadLocation)` |

`Screen.name`, `manufacturer`, `model`, `serialNumber`, `virtualX`/`virtualY` and
`desktopAvailableWidth`/`Height` are there, as Qt's: they describe the screen the
item's window is on and follow it when the window moves. `Application.screens`
(Qt's `Qt.application.screens`) lists every screen, and a `Window`'s `screen`
moves it (Windows, X11, the Mac). `pixelDensity` comes from Android's density
bucket, not the panel's measured dpi.

An element whose id is `Screen`, `Application` or `Clipboard` shadows the
platform's.

`QMimeData` in general -- any MIME type on the clipboard, HTML, rich text -- has
no counterpart: DIL's clipboard is text, one picture and a file list. A Qt app
that registered a URL handler with `QDesktopServices::setUrlHandler` for its own
scheme declares the scheme in `dil_app(LINKS ...)` instead, and the handler's body
becomes `onLinkOpened` (README "Links, shares and drops").

## Picking files, camera

`FileDialog` (QML) and `dil::platform::open_file()`, `save_file()`,
`capture_photo()` (C++, `dil/runtime/dil_pick.h`) reach the system document picker,
document creator and camera. Each returns false at once if the host has none and
otherwise answers **exactly once, on the frame thread, never inside the call**.
The chosen file is copied to `dest_path` on a worker.

```cpp
dil::platform::OpenRequest q;
q.filters   = { { "Zip files", { "*.zip" } } };
q.dest_path = restore_zip_path;
dil::platform::open_file(q, [](const dil::platform::PickResult& r) {
    if (r.ok) restore_from(r.path);
});
```

Needs `RESULT_ACTIVITY` (and, for the camera and for sharing/opening files,
`FILE_PROVIDER`) in `dil_android_app()` **plus** the matching manifest entries.
`samples/pickprobe` is the device check.

## Toasts

`Toast.show("text", Toast.Long)` — a thread-safe queue painted by DIL (not the
system Toast), in the style's toast look and said to a screen reader. A
component of your own called `Toast` shadows it (the converted apps often do
this).

The controls' own words -- Dialog's standard buttons, ColorDialog's OK, Cancel
and Color, TimePicker's AM and PM -- are `qsTr()` defaults: translate "Cancel"
once in the app's catalog rather than writing `cancelText` on every dialog.

## Accessibility

`Accessible.*` is supported and feeds a TalkBack bridge (chapter 5).
