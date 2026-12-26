"""Controls review 2026-12-25e, the focus part: the keyboard's ring only while the
keyboard is in use (Dil.application.keyboardNavigation), and the controls a key
adjusts take the focus from a mouse's click.

Run once from anywhere; a second run misses everything (the old text is gone).
"""
from edit_lib import sub, report

C = "dil/controls/common/"
KEYS = "Dil.application.keyboardNavigation"

# ---- visualFocus: the focus AND the keyboard in use; dil_hasFocus is the focus ----
NOTE = """    // visualFocus: it has the keyboard's focus and the keyboard is what is in
    // use (%s): a ring is for someone walking
    // the screen with keys. By the focus alone it stayed round whatever Tab had
    // last reached while a mouse went on working elsewhere, and came up round
    // a control a click had focused (controls review 2026-12-25e). What only
    // asks "is the focus here" reads dil_hasFocus.
""" % KEYS

for name, old in (
    ("button_base.dil", "control.activeFocus || control.dil_outerFocus"),
    ("slider.dil", "control.activeFocus"),
    ("range_slider.dil", "control.activeFocus || firstNode.activeFocus || secondNode.activeFocus"),
    ("dial.dil", "control.activeFocus"),
    ("swipe_delegate.dil", "control.activeFocus"),
    ("picker_slider.dil", "control.activeFocus"),
    ("saturation_lightness_picker.dil", "control.activeFocus || satNode.activeFocus || lightNode.activeFocus"),
    ("segmented_button.dil", "control.activeFocus"),
    ("tumbler.dil", "control.activeFocus"),
):
    sub(C + name, "    readonly property bool visualFocus: %s\n" % old,
        NOTE + "    readonly property bool dil_hasFocus: %s\n"
               "    readonly property bool visualFocus: control.dil_hasFocus && %s\n" % (old, KEYS))

# A combo box that is typed in is a text field: its box shows the focus however it came.
sub(C + "combo_box.dil", "    readonly property bool visualFocus: control.activeFocus\n",
    NOTE + "    // An editable box is a text field, whose box shows the focus however it\n"
           "    // came.\n"
           "    readonly property bool dil_hasFocus: control.activeFocus\n"
           "    readonly property bool visualFocus: control.dil_hasFocus && (control.editable || %s)\n" % KEYS)

# The number's field shows its focus as any field does; the box itself by the keys.
sub(C + "spin_box.dil", "    readonly property bool visualFocus: control.activeFocus || field.activeFocus\n",
    "    // The field's focus shows however it came, as a text field's; the box's own\n"
    "    // only while the keyboard is in use (ButtonBase's visualFocus).\n"
    "    readonly property bool visualFocus: field.activeFocus || (control.activeFocus && %s)\n" % KEYS)

# What asked "did the focus go" asks the focus.
sub(C + "button_base.dil", """    onVisualFocusChanged: {
        if !control.visualFocus && control.dil_spaceHeld {""", """    onDil_hasFocusChanged: {
        if !control.dil_hasFocus && control.dil_spaceHeld {""")
sub(C + "slider.dil", "    onVisualFocusChanged: { if !control.visualFocus { control.dil_keyHeld = false } }",
    "    onDil_hasFocusChanged: { if !control.dil_hasFocus { control.dil_keyHeld = false } }")
sub(C + "dial.dil", "    onVisualFocusChanged: { if !control.visualFocus { control.dil_keyHeld = false } }",
    "    onDil_hasFocusChanged: { if !control.dil_hasFocus { control.dil_keyHeld = false } }")
sub(C + "range_slider.dil", """    onVisualFocusChanged: {
        // (the key's release goes elsewhere once the focus has gone)
        if !control.visualFocus {""", """    onDil_hasFocusChanged: {
        // (the key's release goes elsewhere once the focus has gone)
        if !control.dil_hasFocus {""")
sub(C + "combo_box.dil", "    onVisualFocusChanged: { if !control.visualFocus { control.dil_spaceHeld = false } }",
    "    onDil_hasFocusChanged: { if !control.dil_hasFocus { control.dil_spaceHeld = false } }")
sub(C + "swipe_delegate.dil", """    onVisualFocusChanged: {
        if !control.visualFocus && control.dil_spaceHeld {""", """    onDil_hasFocusChanged: {
        if !control.dil_hasFocus && control.dil_spaceHeld {""")
sub(C + "swipe_delegate.dil", "            dil_outerFocus: control.visualFocus\n",
    "            dil_outerFocus: control.dil_hasFocus\n")

# The rings a control draws for itself.
sub(C + "page_indicator.dil", "        shown: control.activeFocus && control.interactive\n",
    "        shown: control.activeFocus && control.interactive && %s\n" % KEYS)
sub(C + "split_view.dil", "                readonly property bool keyed: activeFocus\n",
    "                readonly property bool keyed: activeFocus && %s\n" % KEYS)
sub(C + "bottom_sheet.dil", """                color: handleArea.activeFocus ? Theme.accent : Theme.sheetHandleColor
                opacity: handleArea.activeFocus ? 1.0 : 0.6
""", """                readonly property bool keyed: handleArea.activeFocus && %s
                color: keyed ? Theme.accent : Theme.sheetHandleColor
                opacity: keyed ? 1.0 : 0.6
""" % KEYS)
for box in ("hourBox", "minuteBox", "amBox", "pmBox"):
    sub(C + "time_picker.dil", "                        focused: %s.activeFocus\n" % box,
        "                        focused: %s.activeFocus && %s\n" % (box, KEYS))
sub(C + "color_picker_palette.dil", "            showKey: control.activeFocus\n",
    "            showKey: control.activeFocus && %s\n" % KEYS)
sub(C + "color_picker_palette.dil", "                focused: control.activeFocus || control.opened\n",
    "                focused: (control.activeFocus && %s) || control.opened\n" % KEYS)
sub(C + "date_picker.dil",
    "readonly property bool ringed: pages.activeFocus && control.dil_cursor.isValid()",
    "readonly property bool ringed: control.dil_keyed && control.dil_cursor.isValid()")
sub(C + "date_picker.dil", "ringed: pages.activeFocus && control.dil_yearBase + i == control.dil_yearCursor",
    "ringed: control.dil_keyed && control.dil_yearBase + i == control.dil_yearCursor")
sub(C + "date_picker.dil", "ringed: pages.activeFocus && i == control.dil_monthCursor",
    "ringed: control.dil_keyed && i == control.dil_monthCursor")
sub(C + "date_picker.dil", "    // The day the keys are on.\n    property date dil_cursor: Date.today()\n",
    "    // The day the keys are on, and whether its ring shows: the pages have the\n"
    "    // focus and the keyboard is in use (a click on a day gave them the focus,\n"
    "    // and its ring with it).\n"
    "    property date dil_cursor: Date.today()\n"
    "    readonly property bool dil_keyed: pages.activeFocus && %s\n" % KEYS)
sub(C + "editable_tool_bar.dil",
    "        visible: keyMark.shown && control.dil_editing && editArea.activeFocus && !editArea.moving\n",
    "        visible: keyMark.shown && control.dil_editing && editArea.activeFocus && !editArea.moving\n"
    "                 && %s\n" % KEYS)

# ---- a mouse's click gives the focus to what a key then adjusts --------------------
WHY = "// The keyboard comes with a mouse's press: the arrows then adjust what\n" \
      "            // was just clicked, not whatever had the focus before (controls\n" \
      "            // review 2026-12-25e). No ring comes with it: see visualFocus.\n"
for name in ("slider.dil", "picker_slider.dil", "saturation_lightness_picker.dil"):
    sub(C + name, "            if area.pressedByMouse {\n                control.dil_taken = true\n",
        "            " + WHY +
        "            if area.pressedByMouse {\n                control.forceActiveFocus()\n                control.dil_taken = true\n")
sub(C + "range_slider.dil", "            if area.pressedByMouse && !stacked {\n",
    "            " + WHY +
    "            if area.pressedByMouse { control.forceActiveFocus() }\n"
    "            if area.pressedByMouse && !stacked {\n")
sub(C + "dial.dil", "            if area.pressedByMouse && control.inputMode == Dial.Circular {\n",
    "            " + WHY +
    "            if area.pressedByMouse { control.forceActiveFocus() }\n"
    "            if area.pressedByMouse && control.inputMode == Dial.Circular {\n")

# SpinBox: its - and + (whichever look draws them) pressed by a mouse.
sub(C + "spin_box.dil", "    // Something typed and not yet taken:",
    "    // A mouse on the - or the +: the keyboard comes to the box (Up and Down\n"
    "    // then step what was just clicked; controls review 2026-12-25e). Not a\n"
    "    // finger's: an editable box's focus is its field's, which would raise the\n"
    "    // phone's keyboard under every tap of a button.\n"
    "    readonly property bool dil_buttonHeld: control.dil_upPressed || control.dil_downPressed\n"
    "    onDil_buttonHeldChanged: {\n"
    "        if control.dil_buttonHeld && !Dil.platform.isMobile && !control.activeFocus && !field.activeFocus {\n"
    "            control.forceActiveFocus()\n"
    "        }\n"
    "    }\n"
    "    // Something typed and not yet taken:")

sub(C + "tumbler.dil", "                        onClicked: { control.currentIndex = index }\n",
    "                        onClicked: { control.currentIndex = index; control.dil_clickFocus() }\n")
sub(C + "tumbler.dil", "                    onClicked: { control.currentIndex = index }\n",
    "                    onClicked: { control.currentIndex = index; control.dil_clickFocus() }\n")
sub(C + "tumbler.dil", "    // Whether it moved.\n    function dil_step(by: int) -> bool {",
    "    // A click on a row gives the tumbler the keyboard, where there is a mouse:\n"
    "    // Up and Down then step what was clicked (controls review 2026-12-25e).\n"
    "    function dil_clickFocus() {\n"
    "        if !Dil.platform.isMobile { control.forceActiveFocus() }\n"
    "    }\n\n"
    "    // Whether it moved.\n    function dil_step(by: int) -> bool {")
sub(C + "segmented_button.dil", "                    onClicked: { control.dil_choose(index) }\n",
    "                    // (the keyboard comes with a mouse's click: Left and Right\n"
    "                    // then go on from the segment clicked)\n"
    "                    onClicked: {\n"
    "                        if !Dil.platform.isMobile { control.forceActiveFocus() }\n"
    "                        control.dil_choose(index)\n"
    "                    }\n")
sub(C + "page_indicator.dil", "            if i >= 0 {\n                control.currentIndex = i\n",
    "            if i >= 0 {\n"
    "                if !Dil.platform.isMobile { control.forceActiveFocus() }\n"
    "                control.currentIndex = i\n")
for box, what in (("hourBox", 'control.mode = "hour"'), ("minuteBox", 'control.mode = "minute"'),
                  ("amBox", "control.setPm(false)"), ("pmBox", "control.setPm(true)")):
    sub(C + "time_picker.dil", "                        onClicked: { %s }\n" % what,
        "                        onClicked: { %s; if !Dil.platform.isMobile { %s.forceActiveFocus() } }\n" % (what, box))
sub(C + "split_view.dil", "                        control.draggedHandle = i\n",
    "                        control.draggedHandle = i\n"
    "                        // (the arrows then move the handle just pressed)\n"
    "                        if !Dil.platform.isMobile { parent.forceActiveFocus() }\n")

report()
