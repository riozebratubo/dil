import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

README = 'dil/README.md'

# ---- the elements table ----------------------------------------------------
edit(README,
'''| `Image` | `source`, `decode` |''',
'''| `Image` | `source`, `decode`, `fillMode`, `sourceSize`, `mirror`, `asynchronous`; see [Pictures](#pictures) |
| `BorderImage` | a picture drawn as nine pieces, so its corners keep their shape at any size |
| `AnimatedImage` | a GIF, played |''')

# ---- the Image blurb -------------------------------------------------------
edit(README,
'''**Image** draws a picture into the box layout gives it. Its natural size is its
pixel size read as dp -- a 240x80 PNG is 240x80 dp -- so it covers the same
fraction of every screen and a denser display simply draws it into
proportionally more physical pixels. Give it a `width` or a `height` to scale
it; it stretches to whatever box it ends up with, and `fillMode` arrives in
v7.4. Bear in mind that `alignment` defaults to `"stretch"`, so an Image in a
row fills the row's height unless told otherwise.'''.replace('x80', chr(0xd7) + '80'),
'''**Image** draws a picture into the box layout gives it. Its natural size is its
pixel size read as dp -- a 240x80 PNG is 240x80 dp -- so it covers the same
fraction of every screen and a denser display simply draws it into
proportionally more physical pixels. Give it a `width` or a `height` to scale
it, and `fillMode` to say how the picture meets that box. Bear in mind that
`alignment` defaults to `"stretch"`, so an Image in a row fills the row's height
unless told otherwise. [Pictures](#pictures) has the rest: fill modes, the
formats DIL decodes, decoding on a worker, nine-slice and animation.'''.replace('x80', chr(0xd7) + '80'))

edit(README,
'''or no more than twice the size of the file, and otherwise embeds the PNG and
decodes it once, the first time it is drawn. dilc says which it chose per
picture, and `decode: "build"` or `decode: "load"` forces either:

```
ui/main_screen.dil: images/logo.png  240x80  pixels 76800 / png 2026 -> png embedded, decoded at startup
ui/main_screen.dil: images/chevron.png  24x24  pixels 2304 / png 192 -> pixels embedded
```'''.replace('240x80', '240' + chr(0xd7) + '80').replace('24x24', '24' + chr(0xd7) + '24'),
'''or no more than twice the size of the file, and otherwise embeds the file and
decodes it once, the first time the Image is measured. dilc says which it chose
per picture, and `decode: "build"` or `decode: "load"` forces either:

```
ui/main_screen.dil: images/logo.png  240x80  pixels 76800 / file 2026 -> file embedded, decoded when first measured
ui/main_screen.dil: images/chevron.png  24x24  pixels 2304 / file 192 -> pixels embedded
```

Decoding waits for the first measure rather than happening where `source` is
assigned, because a screen writes its properties in the order they are written
in the file: `sourceSize` after `source` would otherwise arrive after the
picture had already been decoded at its full size.'''.replace('240x80', '240' + chr(0xd7) + '80').replace('24x24', '24' + chr(0xd7) + '24'))

edit(README,
'''The decoder is DIL's own, in `dil/runtime/dil_png.cpp`: 8-bit PNG, the five
filter types, grey, RGB, palette, grey+alpha and RGBA, not interlaced. It is
written rather than pulled in because the same bytes have to decode to the same
pixels in three places -- dilc on the build machine, the app on the phone, the
preview on Windows -- and the NDK ships zlib where Windows does not. Anything it
cannot read is refused by name. A source that fails to load draws nothing,
measures to nothing, and says why once in logcat or on the preview's console.''',
'''The decoders are DIL's own -- PNG, JPEG and GIF, one translation unit each --
and are described under [Pictures](#pictures). They are written rather than
pulled in because the same bytes have to decode to the same pixels in three
places: dilc on the build machine, the app on the phone, the preview on Windows.
Anything they cannot read is refused by name. A source that fails to load draws
nothing, measures to nothing, and says why once in logcat or on the preview's
console.''')

print('ok')
