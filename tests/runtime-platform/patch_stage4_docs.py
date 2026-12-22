# v11 stage 4's documentation: render on demand as the host's real loop,
# static subtrees, `visible` being inherited, and the costs measured.

def patch(path, pairs):
    s = open(path, encoding='utf-8').read()
    for a, b in pairs:
        assert s.count(a) == 1, (path, a[:70])
        s = s.replace(a, b, 1)
    open(path, 'w', encoding='utf-8').write(s)

patch('dil/README.md', [
    # The frame-scheduling section: it is the loop now, not a plan.
    ("Input is the host's to wake on. The times are the clock `dil::set_frame_time()`\n"
     "is given, and a frame drawn after a pause is simply given the long `dt`: timers,\n"
     "animations and a fading scroll bar all catch up. Code of your own that changes\n"
     "what is on screen by itself calls `dil::want_next_frame()` or\n"
     "`dil::want_frame_at()`. The Android host still draws every frame; its loop starts\n"
     "using this in v11.4.\n",
     "Input is the host's to wake on. The times are the clock `dil::set_frame_time()`\n"
     "is given, and a frame drawn after a pause is simply given the long `dt`: timers,\n"
     "animations and a fading scroll bar all catch up. Code of your own that changes\n"
     "what is on screen by itself calls `dil::want_next_frame()` or\n"
     "`dil::want_frame_at()`.\n"
     "\n"
     "Since v11 stage 4 this is the Android host's loop: `src/main.cpp` turns the\n"
     "answer into the timeout it gives `ALooper_pollOnce()`, so a screen that is not\n"
     "changing costs no frames and no CPU at all. Work that finishes on another\n"
     "thread has to wake it, which is what `dil::wake_host()` is for:\n"
     "\n"
     "```cpp\n"
     "dil::set_wake_hook(&wake);   // the host's: ALooper_wake() on Android\n"
     "```\n"
     "\n"
     "A picture decoded on a worker, text from the input method and TalkBack's\n"
     "clicks all call it, and the frame that takes them follows. A host that draws\n"
     "every frame anyway installs no hook, and those places ask for a frame instead.\n"),
])

# A section of its own on static subtrees, after the renderer's own.
s = open('dil/README.md', encoding='utf-8').read()
anchor = "## Safe area\n"
assert s.count(anchor) == 1
s = s.replace(anchor, """### Static subtrees

A subtree nothing can change but its layout is painted once and drawn again
from what it painted. dilc finds them: an element is static when every property
it has is a literal or a length that follows only the display scale, and
nothing -- a binding, a state, an animation, a handler, a `Binding`, an alias,
native code naming it -- writes it afterwards. Layouts, `Item`, `Rectangle`,
`Text`, the positioners and gradients can be static; a picture, an editor, a
view, a handler, a layer or another component's instance stops it, and so does
anything inside it that does. The top of each static subtree gets a
`dil::PaintCache`, and only when there is text under it or three elements to
paint -- below that, painting is as cheap as copying.

A recording is kept as long as its key holds: where every item in the subtree
sits relative to the subtree's own corner, how big it is, whether it is drawn,
which way it reads, its stacking, opacity, rotation and scale, the display
scale, the opacity it is drawn at, the fonts, and the graphics generation.
Because the key is relative, a subtree that only *moves* -- a scrolled row, a
page sliding in -- is drawn from the same recording at the new place, with the
clip in force at the time applied on top. A binding that only places or sizes
an element (`x`, `y`, `z`, `width`, `height`, `visible`, `opacity`, `rotation`,
`scale`, `anchors.*`, `Layout.*`) does not stop it being static; an element that
*moves on its own* is recorded on its own rather than inside its parent's
recording.

What it saves is what painting costs: the demo's first page draws about 19%
faster per frame, its layouts page about 6%, and the controls gallery -- where
every colour comes from the theme, so nothing is static -- about 1% slower for
the bookkeeping. On the phone the recordings held 9 KB.

`dil::set_paint_caching(false)` paints everything the ordinary way, which is
what the tests compare against: `tests/runtime-platform/paint-cache-test.ps1` shoots
every page of the demo both ways and compares the images byte for byte, and
`tests/runtime-platform/screen-test.ps1 -Name paint-cache-test` checks the draw list
itself, moved, clipped, faded, resized and re-fonted. The preview's inspector
writes an element's fields from outside the component, so it calls
`dil::invalidate_paint_caches()`.

""" + anchor, 1)
open('dil/README.md', 'w', encoding='utf-8').write(s)

patch('dil/README.md', [
    # ImGui is gone from the cost section.
    ("The runtime is compiled `-fno-exceptions -fno-rtti -fno-unwind-tables`, so none\n"
     "of it — and none of ImGui — carries unwind data. But DIL uses `std::string`, and\n"
     "that is not free here.\n",
     "The runtime is compiled `-fno-exceptions -fno-rtti -fno-unwind-tables`, so none\n"
     "of it carries unwind data. But DIL uses `std::string`, and that is not free\n"
     "here.\n"),
    # Known limits: what stage 4 leaves.
    ("- The clipboard holds plain text only.\n",
     "- The clipboard holds plain text only.\n"
     "- A recording is dropped and made again whenever the subtree's own layout\n"
     "  changes, so a static subtree that is re-laid-out every frame is recorded\n"
     "  every frame -- a little slower than painting it would have been.\n"
     "- `visible` is inherited when it is *read* (v11 stage 4): a binding reading\n"
     "  `x.visible` sees false while anything holding `x` is hidden, or while `x` is\n"
     "  a page its StackLayout is not showing. Writing it still writes that item's\n"
     "  own flag, so a page keeps the `visible` it was given while it waits its\n"
     "  turn, and `laid_out()` -- what layout asks -- is the item's own flag too.\n"),
])
print('ok')
