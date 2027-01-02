"""Ninth audit: the guides, after the fixes (accent on an element, solid
containers, children in the check and swipe rows, a held Space, ComboBox.step,
a navigation item tapped again, and the one thing left as it is: a handler on
a value written out of range).

    python tools/controls-audit/fix_0101f_docs.py [docs/dil_controls dir]
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from edit_lib2 import edit   # noqa: E402

D = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2] / 'docs' / 'dil_controls'

edit(D / '01-styles-and-theme.md', [
    ('''They are worked out **when the screen is compiled**, in the file that writes
them:''',
     '''`Material.accent` on a control, or on anything it is written inside, is what
that control draws its accent in: a highlighted Button, a CheckBox, a
RadioButton, a Switch, a Slider, a RangeSlider, a Dial, a ProgressBar, a
BusyIndicator, a TextField and a TextArea, a TabBar's line and its tab's label,
a SegmentedButton's chosen segment, a PageIndicator's dot, a NavigationItem's
mark, a checkable MenuItem's box, and the chosen day and the clock's hand of
the date and time pickers and their dialogs. What is written on it is black or
white, whichever reads. The style's softer colours made from its own accent --
a tonal button, a row's highlight -- stay the style's.

```dil
Pane {
    Material.accent: "#d81b60"
    CheckBox { text: "In the pane's colour"; checked: true }
    Slider { value: 0.5 }
}
```

They are worked out **when the screen is compiled**, in the file that writes
them:'''),
])

edit(D / '02-buttons.md', [
    ('''`pressAndHold`. Then the hold says `pressAndHold` and the release says nothing,
and it means you never get both:''',
     '''`pressAndHold`. Then the hold says `pressAndHold` and the release says nothing,
and it means you never get both (Space held as long is the same hold):'''),
])

edit(D / '05-sliders-and-pickers.md', [
    ('''  setValue does. A binding on `value` stays, overruled only until what it
  reads changes.''',
     '''  setValue does. A binding on `value` stays, overruled only until what it
  reads changes. (The screen's own `onValueChanged` may be run twice for such
  a write, first with the value as written and then with the end it was
  brought back to: write values in range where that matters.)'''),
])

edit(D / '07-containers.md', [
    ('''## Pane

A surface to put things on: the Theme's surface colour, rounded, with padding.
''',
     '''## Pane

A surface to put things on: the Theme's surface colour, rounded, with padding.
It is solid to a press, as a Frame, a GroupBox, a Page, a ToolBar, a MenuBar
and a TabBar are: a click on an empty part of one is not passed to what lies
under it. (A Label is not: it is text.)
'''),
])

edit(D / '08-navigation.md', [
    ('''A NavigationBar, a NavigationRail, a NavigationSuite and a SwipeView (a swipe, the wheel, Ctrl+PageUp and PageDown) say the same.''',
     '''A NavigationBar, a NavigationRail, a NavigationSuite and a SwipeView (a swipe, the wheel, Ctrl+PageUp and PageDown) say the same. A NavigationBar, rail or suite also says it for a tap on the item that is current already -- the tap that takes a screen back to its top.'''),
])

edit(D / '09-popups-dialogs-menus.md', [
    ('''Functions `open()`, `close()`, `pick(index)`, `textAt(index)`,
`valueAt(index)`, `indexOfValue(value)`, `find(text)`. Callbacks''',
     '''Functions `open()`, `close()`, `pick(index)` (as the user picks a row:
`activated` is said), `step(by)` (the row before or after; nothing is said),
`textAt(index)`, `valueAt(index)`, `indexOfValue(value)`, `find(text)`. Callbacks'''),
])

edit(D / '10-delegates-and-views.md', [
    ('''regular in Material, where an ItemDelegate's is 14 medium). Slot `indicator`
replaces the box, `background` the row.''',
     '''regular in Material, where an ItemDelegate's is 14 medium). Slot `indicator`
replaces the box, `background` the row. What is written inside it lies over
the row, as in an ItemDelegate: a Button there takes its own taps.'''),
    ('''A control a screen puts in a SwipeDelegate's own `contentItem` -- a CheckBox,
a Button -- takes its own taps;''',
     '''A control a screen puts in a SwipeDelegate's own `contentItem` -- a CheckBox,
a Button -- or simply writes inside the SwipeDelegate (it lies over the row and
moves with it) takes its own taps;'''),
])
print('guides done')
