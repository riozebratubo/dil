# -*- coding: utf-8 -*-
import io
import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

README = 'dil/README.md'

edit(README,
u'''it; it stretches to whatever box it ends up with, and `fillMode` arrives in
v7.4. Bear in mind that `alignment` defaults to `"stretch"`, so an Image in a
row fills the row's height unless told otherwise.''',
u'''it, and `fillMode` to say how the picture meets that box. Bear in mind that
`alignment` defaults to `"stretch"`, so an Image in a row fills the row's height
unless told otherwise. [Pictures](#pictures) has the rest: the fill modes, the
formats DIL decodes, decoding on a worker, nine-slice and animation.''')

edit(README,
u'''or no more than twice the size of the file, and otherwise embeds the PNG and
decodes it once, the first time it is drawn. dilc says which it chose per
picture, and `decode: "build"` or `decode: "load"` forces either:''',
u'''or no more than twice the size of the file, and otherwise embeds the file and
decodes it once, the first time the Image is measured. dilc says which it chose
per picture, and `decode: "build"` or `decode: "load"` forces either:''')

edit(README,
u'''ui/main_screen.dil: images/logo.png  240×80  pixels 76800 / png 2026 -> png embedded, decoded at startup
ui/main_screen.dil: images/chevron.png  24×24  pixels 2304 / png 192 -> pixels embedded
```''',
u'''ui/main_screen.dil: images/logo.png  240x80  pixels 76800 / file 2026 -> file embedded, decoded when first measured
ui/main_screen.dil: images/chevron.png  24x24  pixels 2304 / file 192 -> pixels embedded
```

Decoding waits for the first measure rather than happening where `source` is
assigned, because a screen writes its properties in the order the file writes
them: `sourceSize` after `source` would otherwise arrive once the picture had
already been decoded at its full size.''')

edit(README,
u'''The decoder is DIL's own, in `dil/runtime/dil_png.cpp`: 8-bit PNG, the five
filter types, grey, RGB, palette, grey+alpha and RGBA, not interlaced. It is
written rather than pulled in because the same bytes have to decode to the same
pixels in three places — dilc on the build machine, the app on the phone, the
preview on Windows — and the NDK ships zlib where Windows does not. Anything it
cannot read is refused by name. A source that fails to load draws nothing,
measures to nothing, and says why once in logcat or on the preview's console.''',
u'''The decoders are DIL's own — PNG, JPEG and GIF, a translation unit each — and
are described under [Pictures](#pictures). They are written rather than pulled in
because the same bytes have to decode to the same pixels in three places: dilc on
the build machine, the app on the phone, the preview on Windows. Anything they
cannot read is refused by name. A source that fails to load draws nothing,
measures to nothing, and says why once in logcat or on the preview's console.''')

print('ok')
