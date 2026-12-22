# dil/README.md: Image, Button, and the background a container can be given.
import io

p = 'dil/README.md'
s = io.open(p, encoding='utf-8').read()

old = """| | |
|---|---|
| `Rectangle` | `color`, `radius`, `border`, `borderColor` |
| `Text` | `text`, `color`, `pixelSize`, `wrap`, `horizontalAlignment` |
| `VerticalLayout` | `spacing`, `padding`, `clip`, and children |
| `HorizontalLayout` | `spacing`, `padding`, `clip`, and children |
| `GridLayout` | `columns`, `spacing`, `rowSpacing`, `padding`, `clip`, and children |
| `ScrollView` | `orientation`, `padding`, `friction`, and exactly one child |

Every element also has `width`, `height`, `minWidth`, `maxWidth`, `minHeight`,
`maxHeight`, `stretch`, `alignment`, `visible`, `columnSpan`, `rowSpan`, and
`onClicked`."""
assert old in s, 'elements table'

new = """| | |
|---|---|
| `Rectangle` | `color`, `radius`, `border`, `borderColor` |
| `Text` | `text`, `color`, `pixelSize`, `wrap`, `horizontalAlignment` |
| `Image` | `source`, `decode` |
| `VerticalLayout` | `spacing`, `padding`, `clip`, a background, and children |
| `HorizontalLayout` | `spacing`, `padding`, `clip`, a background, and children |
| `GridLayout` | `columns`, `spacing`, `rowSpacing`, `padding`, `clip`, a background, and children |
| `ScrollView` | `orientation`, `padding`, `friction`, a background, and exactly one child |

Every element also has `width`, `height`, `minWidth`, `maxWidth`, `minHeight`,
`maxHeight`, `stretch`, `alignment`, `visible`, `columnSpan`, `rowSpan`, and
`onClicked`.

"A background" means the four a `Rectangle` has — `color`, `radius`, `border`
and `borderColor` — painted behind the children and outside the clip, so a
border is not shaved by the box it draws. They are the same runtime fields, on a
shared `dil::Panel` base; a container given no colour paints nothing, so this
costs a container that does not want one a single test. It is what makes a label
on a filled, rounded shape expressible before v5 brings free positioning, and so
what `Button` is built out of."""
s = s.replace(old, new, 1)

old = """**ScrollView** clips its one child and scrolls it with drag and flick inertia."""
assert old in s, 'scrollview para'

new = """**Image** draws a picture into the box layout gives it. Its natural size is its
pixel size read as dp — a 240×80 PNG is 240×80 dp — so it covers the same
fraction of every screen and a denser display simply draws it into
proportionally more physical pixels. Give it a `width` or a `height` to scale
it; it stretches to whatever box it ends up with, and `fillMode` arrives in
v7.3. Bear in mind that `alignment` defaults to `"stretch"`, so an Image in a
row fills the row's height unless told otherwise.

`source` is a path relative to the .dil that names it:

```dil
Image { source: "images/logo.png" }                      // read at build time
Image { source: on ? "images/on.png" : "images/off.png" } // read while running
```

A **literal** source is resolved by dilc, which reads the file, decodes it, and
puts it in the binary — either the pixels or the PNG itself, whichever is the
better trade. It embeds pixels when they are small in absolute terms (under 4 KB)
or no more than twice the size of the file, and otherwise embeds the PNG and
decodes it once, the first time it is drawn. dilc says which it chose per
picture, and `decode: "build"` or `decode: "load"` forces either:

```
ui/main_screen.dil: images/logo.png  240x80  pixels 76800 / png 2026 -> png embedded, decoded at startup
ui/main_screen.dil: images/chevron.png  24x24  pixels 2304 / png 192 -> pixels embedded
```

Anything **not** a literal is a path worked out while running and read through
the platform: `assets/<path>` inside the APK on Android, the directory of the
.dil in the preview. dilc lists every literal picture in `<name>.dil.assets`
beside the generated code and the build packs those; a picture only a run-time
source can name has to be packed because someone said so, which is what
`dil_add_ui(... ASSETS <dir>)` is for. C++ can also hand an Image encoded bytes
it got from anywhere, with `set_png()`.

The decoder is DIL's own, in `dil/runtime/dil_png.cpp`: 8-bit PNG, the five
filter types, grey, RGB, palette, grey+alpha and RGBA, not interlaced. It is
written rather than pulled in because the same bytes have to decode to the same
pixels in three places — dilc on the build machine, the app on the phone, the
preview on Windows — and the NDK ships zlib where Windows does not. Anything it
cannot read is refused by name. A source that fails to load draws nothing,
measures to nothing, and says why once in logcat or on the preview's console.

`dil_image.cpp` is the only translation unit in DIL that calls OpenGL, and both
it and the decoder are their own; a screen with no picture in it links neither.
Textures are shared between Images naming the same source and are never freed.
When the graphics context goes away — on Android, every rotation — the host
calls `dil::graphics_lost()` and each Image uploads again the next time it is
drawn.

**ScrollView** clips its one child and scrolls it with drag and flick inertia."""
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('ok')
