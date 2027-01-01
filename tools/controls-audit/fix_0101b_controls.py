import sys; sys.path.insert(0, "tools/controls-audit")
from edit_lib2 import edit
# Fifth audit (2027-01-01): the fixes as they were made, in order (each edit
# asserts its old text, so this does not run twice). Run from the dil root.

# ---- f1
edit('dil/controls/common/button.dil', [(
'''                            : control.checked ? Theme.checkedButtonTextColor
                            : control.highlighted ? Theme.highlightedButtonTextColor''',
'''                            // Highlighted and checked, the ink of that fill: it kept the
                            // checked label's, the accent's own on an accent fill
                            // (materialp, neu; controls audit 2027-01-01).
                            : control.checked ? (control.highlighted ? Theme.highlightedCheckedButtonTextColor
                                                                     : Theme.checkedButtonTextColor)
                            : control.highlighted ? Theme.highlightedButtonTextColor''')])
edit('dil/controls/common/delay_button.dil', [(
'''    textColor: control.checked ? Theme.checkedButtonTextColor
''',
'''    textColor: control.checked ? (control.highlighted ? Theme.highlightedCheckedButtonTextColor
                                                      : Theme.checkedButtonTextColor)
''')])

# ---- f2
p='dil/controls/common/editable_tool_bar.dil'
edit(p, [(
'''    property color ghostBorderColor: Theme.accent
''',
'''    property color ghostBorderColor: Theme.accent
    // What the dragged piece's glyph or name is written in, on ghostColor.
    property color ghostTextColor: Theme.onSurface
'''),(
'''    property color  glyphColor: Theme.onSurface
''',
'''    // The bar's own button ink, as the ToolButtons beside them are drawn in
    // (it was the page's text colour: black dots beside accent buttons, and
    // on a coloured bar whatever the page had; controls audit 2027-01-01).
    property color  glyphColor: Theme.toolBarButtonColor
''')])
s=open(p,encoding='utf-8',newline='').read()
a=s.index('        id: ghost\n'); b=s.index('Shortcut { sequence: "Escape"',a)
part=s[a:b]; assert part.count('color: control.glyphColor')==2
s=s[:a]+part.replace('color: control.glyphColor','color: control.ghostTextColor')+s[b:]
open(p,'w',encoding='utf-8',newline='').write(s)
edit('docs/dil_controls/editable-toolbar.md', [(
'''| `ghostColor`, `ghostBorderColor` | `Theme.base`, `Theme.accent` | the piece under the pointer while it is dragged |
''',
'''| `ghostColor`, `ghostBorderColor` | `Theme.base`, `Theme.accent` | the piece under the pointer while it is dragged |
| `ghostTextColor` | `Theme.onSurface` | its glyph or name |
'''),(
'''| `glyphSize`, `glyphColor` | 16, `Theme.onSurface` | |''',
'''| `glyphSize`, `glyphColor` | 16, `Theme.toolBarButtonColor` | the ⋯ and ☰ buttons: the bar's button ink |''')])
edit('dil/compiler/dil_sema.cpp', [(
'''            if (based_on(c, "ToolBar") || based_on(c, "LargeTopAppBar"))
                return token;''',
'''            // An EditableToolBar too: its pieces had the page's ink, black on
            // a primary-coloured bar (controls audit 2027-01-01).
            if (based_on(c, "ToolBar") || based_on(c, "LargeTopAppBar") || based_on(c, "EditableToolBar"))
                return token;''')])

# ---- f2b
p='dil/controls/common/editable_tool_bar.dil'
s=open(p,encoding='utf-8',newline='').read()
a=s.index('        id: ghost'); b=s.index('Shortcut { sequence: "Escape"',a)
part=s[a:b]; assert part.count('color: control.glyphColor')==2
s=s[:a]+part.replace('color: control.glyphColor','color: control.ghostTextColor')+s[b:]
open(p,'w',encoding='utf-8',newline='').write(s)
edit('docs/dil_controls/editable-toolbar.md', [(
'''| `ghostColor`, `ghostBorderColor` | `Theme.base`, `Theme.accent` | the piece under the pointer while it is dragged |
''',
'''| `ghostColor`, `ghostBorderColor` | `Theme.base`, `Theme.accent` | the piece under the pointer while it is dragged |
| `ghostTextColor` | `Theme.onSurface` | its glyph or name |
'''),(
'''| `glyphSize`, `glyphColor` | 16, `Theme.onSurface` | |''',
'''| `glyphSize`, `glyphColor` | 16, `Theme.toolBarButtonColor` | the ⋯ and ☰ buttons: the bar's button ink |''')])
edit('dil/compiler/dil_sema.cpp', [(
'''            if (based_on(c, "ToolBar") || based_on(c, "LargeTopAppBar"))
                return token;''',
'''            // An EditableToolBar too: its pieces had the page's ink, black on
            // a primary-coloured bar (controls audit 2027-01-01).
            if (based_on(c, "ToolBar") || based_on(c, "LargeTopAppBar") || based_on(c, "EditableToolBar"))
                return token;''')])

# ---- f4
p='dil/controls/common/time_picker.dil'
edit(p, [(
'''    property string typeText: dTr("Type the time")
''',
'''    // The typed boxes' compact look: + above each number, - below it
    // (SpinBox's `stacked`). By itself where two full boxes and the colon
    // are wider than a dialog on this screen leaves them: on a 360 dp phone
    // the minutes' + was cut off at the dialog's edge in every style but
    // simple (controls audit 2027-01-01). A screen that knows its room
    // better writes it.
    property bool   stackedInput: control.dil_typedRow > Screen.width - 2 * Theme.popupMargin - 2 * Theme.dialogPadding - 8
    readonly property real dil_typedRow: 2 * 144 + 32
    property string typeText: dTr("Type the time")
'''),(
'''                value: control.is24Hour ? control.hour : control.hour12
                editable: true
''',
'''                value: control.is24Hour ? control.hour : control.hour12
                editable: true
                stacked: control.stackedInput
'''),(
'''                value: control.minute
                editable: true
''',
'''                value: control.minute
                editable: true
                stacked: control.stackedInput
''')])

# ---- f5
edit('dil/runtime/dil_flick.cpp', [(
'''        // The content rests with the gap open while refreshing.
        if (holding && v_.pos < 0.0f && !v_.flinging)
''',
'''        // The content rests with the gap open while refreshing -- also when
        // the app began the refresh with the list at its top and no pull:
        // the gap stayed shut and the spinner was drawn half above the
        // list's edge (controls audit 2027-01-01). Scrolled down, the list
        // is left where it is.
        if (holding && (v_.pos < 0.0f || (refreshing && v_.pos == 0.0f)) && !v_.flinging)
'''),(
'''    if (pull_ < 0.5f && !refreshing)
        return;
    pull::Look l;
    pull::look(l);
''',
'''    if (pull_ < 0.5f && !refreshing)
        return;
    pull::Look l;
    pull::look(l);
    // In the gap there is nothing to draw in while it is shut (a refreshing
    // list scrolled down): the spinner stood half over the first row.
    if (l.mode == 1 && pull_ < 0.5f)
        return;
''')])

# ---- f7
edit('dil/controls/cupertino/theme.dil', [(
'''    property real  toastFontSize:        15
''',
'''    // Subheadline, through textSize() as every other size here: a bare 15
    // took no notice of the system's text size (controls audit 2027-01-01).
    property real  toastFontSize:        textSize(15sp * 8 / 7)
''')])
edit('dil/controls/common/pull_to_refresh.dil', [(
'''        visible: control.pullDistance > 0.5 || control.refreshing
''',
'''        // In the gap (pullMode 1) only while the gap is open: a refreshing
        // list scrolled down has none, and the indicator stood half over its
        // first row.
        visible: control.pullDistance > 0.5 || (control.refreshing && Theme.pullMode != 1)
''')])

# ---- f6
edit('dil/controls/common/date_picker_dialog.dil', [(
'''        standardButtons: Dialog.Ok | Dialog.Cancel
        disabledButtons: picker.valid ? Dialog.NoButton : Dialog.Ok
''',
'''        standardButtons: Dialog.Ok | Dialog.Cancel
        disabledButtons: picker.valid ? Dialog.NoButton : Dialog.Ok
        // It opens in a field only where the date is typed. With the
        // calendar up the time's hour box was the "first field": it took the
        // focus, and a dialog taller than its window opened scrolled down to
        // it -- the month's row gone or cut through (controls audit
        // 2027-01-01).
        fieldFocus: picker.inputMode == "keyboard"
''')])

# ---- f8
edit('dil/controls/common/navigation_item.dil', [(
'''                height: Theme.navBadgeSize
                width: Math.max(Theme.navBadgeSize, badgeText.implicitWidth + 8)
                radius: Theme.navBadgeSize * 0.5
''',
'''                // As tall as its number asks at a large text size: the pill
                // kept navBadgeSize and the digits were cut at its foot
                // (controls audit 2027-01-01).
                height: Math.max(Theme.navBadgeSize, badgeText.implicitHeight + 2)
                width: Math.max(bigBadge.height, badgeText.implicitWidth + 8)
                radius: bigBadge.height * 0.5
''')])

# ---- f9
edit('dil/controls/common/combo_box.dil', [(
'''    readonly property real dil_floor: 112
''',
'''    // The floor grows with the system's text size, as what it holds does: at
    // 1.5 a word that fits at 1 was cut to three letters (controls audit
    // 2027-01-01, the second).
    readonly property real dil_floor: 112 * Math.max(1, Screen.fontScale)
''')])
p='dil/controls/common/time_picker.dil'
edit(p, [(
'''                    width: Math.max(96 * control.dil_hk, hourText.implicitWidth + 16)
                    height: Math.max(80 * control.dil_hk, hourText.implicitHeight + 8)
''',
'''                    // Room round the digits at a large text size too: they
                    // reached the box's edges (controls audit 2027-01-01).
                    width: Math.max(96 * control.dil_hk, hourText.implicitWidth + 28)
                    height: Math.max(80 * control.dil_hk, hourText.implicitHeight + 16)
'''),(
'''                    width: Math.max(96 * control.dil_hk, minuteText.implicitWidth + 16)
                    height: Math.max(80 * control.dil_hk, minuteText.implicitHeight + 8)
''',
'''                    width: Math.max(96 * control.dil_hk, minuteText.implicitWidth + 28)
                    height: Math.max(80 * control.dil_hk, minuteText.implicitHeight + 16)
''')])

# ---- f10
edit('dil/controls/common/tool_button.dil', [(
'''    background: !control.flat ? (control.checked ? (control.highlighted ? Theme.highlightedCheckedButtonColor
                                                                        : Theme.checkedButtonColor)
                                 : control.highlighted ? Theme.highlightedButtonColor
                                 : control.Material_background)
              : control.checked ? Theme.flatCheckedButtonColor
              : control.highlighted ? Theme.toolButtonHighlightedColor : Theme.flatButtonColor
''',
'''    background: !control.flat ? (control.checked ? (control.highlighted ? Theme.highlightedCheckedButtonColor
                                                                        : Theme.checkedButtonColor)
                                 : control.highlighted ? Theme.highlightedButtonColor
                                 : control.Material_background)
              : control.dil_barInk ? (control.checked ? Dil.alpha(control.Material_foreground, 0.24)
                                      : control.highlighted ? Dil.alpha(control.Material_foreground, 0.12)
                                      : Theme.flatButtonColor)
              : control.checked ? Theme.flatCheckedButtonColor
              : control.highlighted ? Theme.toolButtonHighlightedColor : Theme.flatButtonColor
    // On a bar whose ink is not the page's (a primary-coloured bar: dilc
    // hands Theme.toolBarButtonColor down as Material.foreground), checked,
    // highlighted and disabled keep the bar's ink and say their state with a
    // wash of it: the page's accent label was pink on indigo, and the page's
    // disabled grey all but gone there (controls audit 2027-01-01).
    readonly property bool dil_barInk: control.flat && Theme.toolBarButtonColor != Theme.flatButtonTextColor
                                       && control.Material_foreground == Theme.toolBarButtonColor
    textColor: control.dil_barInk ? control.Material_foreground
             : control.flat ? (control.checked ? Theme.flatCheckedButtonTextColor
                               : control.highlighted ? Theme.flatHighlightedButtonTextColor
                               : control.Material_foreground)
             : control.checked ? (control.highlighted ? Theme.highlightedCheckedButtonTextColor
                                                      : Theme.checkedButtonTextColor)
             : control.highlighted ? Theme.highlightedButtonTextColor
             : control.Material_foreground
    disabledTextColor: control.dil_barInk ? Dil.alpha(control.Material_foreground, 0.38)
                     : control.checked && !control.flat ? Theme.checkedDisabledButtonTextColor
                     : Theme.disabledButtonTextColor
''')])
edit('dil/controls/common/delay_tool_button.dil', [(
'''    textColor: control.checked ? Theme.flatCheckedButtonTextColor
             : control.highlighted ? Theme.flatHighlightedButtonTextColor
             : control.Material_foreground
    background: control.checked ? Theme.flatCheckedButtonColor
              : control.highlighted ? Theme.toolButtonHighlightedColor
              : control.Material_background
''',
'''    // On a bar with an ink of its own, as a ToolButton (tool_button.dil):
    // the bar's ink whatever the state, and a wash of it for checked.
    readonly property bool dil_barInk: Theme.toolBarButtonColor != Theme.flatButtonTextColor
                                       && control.Material_foreground == Theme.toolBarButtonColor
    textColor: control.dil_barInk ? control.Material_foreground
             : control.checked ? Theme.flatCheckedButtonTextColor
             : control.highlighted ? Theme.flatHighlightedButtonTextColor
             : control.Material_foreground
    background: control.dil_barInk ? (control.checked ? Dil.alpha(control.Material_foreground, 0.24)
                                      : control.highlighted ? Dil.alpha(control.Material_foreground, 0.12)
                                      : control.Material_background)
              : control.checked ? Theme.flatCheckedButtonColor
              : control.highlighted ? Theme.toolButtonHighlightedColor
              : control.Material_background
    disabledTextColor: control.dil_barInk ? Dil.alpha(control.Material_foreground, 0.38)
                     : Theme.disabledButtonTextColor
''')])

# ---- f11
edit('dil/controls/common/date_picker_dialog.dil', [(
'''                flat: true
                text: control.todayText
''',
'''                flat: true
                // In the ink of the dialog's own text buttons: it was black
                // beside an accent Cancel and OK where the two inks differ
                // (material2, materialp; controls audit 2027-01-01).
                Material.foreground: Theme.dialogButtonsFilled ? Theme.flatButtonTextColor : Theme.dialogButtonColor
                text: control.todayText
''')])
edit('dil/controls/common/time_picker.dil', [(
'''    property string typeText: dTr("Type the time")
''',
'''    // The mode button's ink: a flat button's; a TimePickerDialog gives it
    // its own text buttons'.
    property color  toggleColor: Theme.flatButtonTextColor
    property string typeText: dTr("Type the time")
'''),(
'''            flat: true
            text: control.inputMode == "dial" ? control.typeText : control.dialText
''',
'''            flat: true
            Material.foreground: control.toggleColor
            text: control.inputMode == "dial" ? control.typeText : control.dialText
''')])
edit('dil/controls/common/time_picker_dialog.dil', [(
'''                dialSize: control.dil_dial
''',
'''                dialSize: control.dil_dial
                toggleColor: Theme.dialogButtonsFilled ? Theme.flatButtonTextColor : Theme.dialogButtonColor
''')])

# ---- f9b
p='dil/controls/common/time_picker.dil'
edit(p, [(
'''                    // Room round the digits at a large text size too: they
                    // reached the box's edges (controls audit 2027-01-01).
                    width: Math.max(96 * control.dil_hk, hourText.implicitWidth + 28)
                    height: Math.max(80 * control.dil_hk, hourText.implicitHeight + 16)
''',
'''                    // The box grows with the system's text size as its digits
                    // do: at 1.5 they reached its edges (controls audit
                    // 2027-01-01).
                    width: Math.max(96 * control.dil_hk * control.dil_tk, hourText.implicitWidth + 16)
                    height: Math.max(80 * control.dil_hk * control.dil_tk, hourText.implicitHeight + 8)
'''),(
'''                    width: Math.max(96 * control.dil_hk, minuteText.implicitWidth + 28)
                    height: Math.max(80 * control.dil_hk, minuteText.implicitHeight + 16)
''',
'''                    width: Math.max(96 * control.dil_hk * control.dil_tk, minuteText.implicitWidth + 16)
                    height: Math.max(80 * control.dil_hk * control.dil_tk, minuteText.implicitHeight + 8)
'''),(
'''    readonly property real dil_cell: 40 * control.dil_k
''',
'''    readonly property real dil_tk: Math.max(1, Screen.fontScale)
    readonly property real dil_cell: 40 * control.dil_k
''')])

# ---- fd
edit('docs/dil_controls/05-sliders-and-pickers.md', [(
'''  (its words are `typeText` and `dialText`).
''',
'''  (its words are `typeText` and `dialText`; `toggleColor` is its ink). The
  typed boxes go compact -- + above each number, - below -- where two full
  ones do not fit a dialog on the screen (a 360 dp phone); `stackedInput`
  says so outright.
''')])
edit('docs/dil_controls/02-buttons.md', [(
'''toolbar toggle). A highlighted one takes `Theme.highlightedCheckedButtonColor`
when checked, so it reads differently on and off, and a disabled one stays''',
'''toolbar toggle). A highlighted one takes `Theme.highlightedCheckedButtonColor`
when checked (its label `Theme.highlightedCheckedButtonTextColor`), so it reads differently on and off, and a disabled one stays''')])

# ---- t1
for p in ['rdil/tests/controls/screens/wheel-1115-probe.dil','dil/tests/controls-core/wheel-1115-probe.dil']:
    edit(p, [('inputMode: "keyboard"; onEdited', 'inputMode: "keyboard"; stackedInput: false; onEdited')])
