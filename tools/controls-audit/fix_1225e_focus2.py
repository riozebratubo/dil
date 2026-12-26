"""Controls review 2026-12-25e: the focus a press gives a slider, a dial and the
colour strips is asked by the platform (a desktop), not by the device (a
mouse): a mouse and a finger do the same thing on the same machine, as every
control here means them to (the parity probe compares the two), and on a phone
nothing takes the focus from the field being typed in. Run once.
"""
from edit_lib import sub, report

C = "dil/controls/common/"
FN = """    // The keyboard comes with a press, where there is a keyboard to speak of
    // (a desktop): the arrows then adjust what was just pressed, not whatever
    // had the focus before (controls review 2026-12-25e). No ring comes with
    // it: see visualFocus. A mouse's press gives it at once, a finger's as it
    // lets go -- its press may be a page's scroll setting off. Not on a phone,
    // where it would take the focus, and the keyboard, from a field.
    function dil_clickFocus() {
        if !Dil.platform.isMobile { control.forceActiveFocus() }
    }
"""
OLD_WHY = """            // The keyboard comes with a mouse's press: the arrows then adjust what
            // was just clicked, not whatever had the focus before (controls
            // review 2026-12-25e). No ring comes with it: see visualFocus.
"""
for name in ("slider.dil", "picker_slider.dil", "saturation_lightness_picker.dil"):
    sub(C + name, OLD_WHY + "            if area.pressedByMouse {\n                control.forceActiveFocus()\n",
        "            if area.pressedByMouse {\n                control.dil_clickFocus()\n")
for name in ("range_slider.dil", "dial.dil"):
    sub(C + name, OLD_WHY + "            if area.pressedByMouse { control.forceActiveFocus() }\n",
        "            if area.pressedByMouse { control.dil_clickFocus() }\n")
for name in ("slider.dil", "picker_slider.dil", "saturation_lightness_picker.dil", "range_slider.dil", "dial.dil"):
    sub(C + name, "        onReleased: {\n            area.preventStealing = false\n",
        "        onReleased: {\n            control.dil_clickFocus()\n            area.preventStealing = false\n")
    sub(C + name, "    property bool dil_taken: false\n", "    property bool dil_taken: false\n" + FN)
report()
