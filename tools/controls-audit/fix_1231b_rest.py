"""The last by-hand part of the second controls audit of 2026-12-31 (see
fix_1231b_controls.py and fix_1231b_styles.py, which go first)."""
from edit_lib import sub, report, _path

K = "dil/controls/"
for f in ("material2", "materialp"):
    sub(K + f + "/switch_indicator.dil", "animate color { duration: Theme.reduceMotion ? 0ms : 150ms }",
        "Behavior on color { ColorAnimation { duration: Theme.reduceMotion ? 0 : 150 } }", 0)
sub(K + "materialp/theme.dil", 'onSurfaceVariant:   dark ? "#959296" : "#767476"',
    'onSurfaceVariant:   dark ? "#a3a0a4" : "#767476"')
sub(K + "materialp/theme.dil", "timePickerInnerNumberColor:   onSurfaceVariant",
    'timePickerInnerNumberColor:   dark ? onSurfaceVariant : "#635f66"')
sub(K + "simple/theme.dil", "timePickerInnerNumberColor:   onSurfaceVariant",
    'timePickerInnerNumberColor:   dark ? "#9696a2" : onSurfaceVariant')
sub("tools/controls-audit/theme_contrast.py", '("accent", "surface", 3.0)', '("accentInk", "surface", 3.0)')

sub("dil/runtime/dil_a11y.cpp", "        n.description = a->description;\n",
    "        n.description = a->description;\n"
    "        // Said once: a box with no label is called by its value, which is its\n"
    "        // description too (ComboBox).\n"
    "        if (n.description == n.name)\n"
    "            n.description.clear();\n")
# ---- segments: the chosen one, disabled, is a disabled checked button's colour
# on the page, not over the row's; material's row is one that shows.
for s in ("simple", "material", "material2", "materialp", "materialyou", "fluent", "cupertino", "neu"):
    t = K + s + "/theme.dil"
    line = [l for l in open(_path(t), encoding="utf-8").read().splitlines() if "color segmentChosenColor:" in l][0] + "\n"
    off = "Dil.alpha(accent, 0.12)" if s == "materialp" else "checkedDisabledButtonColor"
    new = line
    if s == "material":
        new = line.replace("checkedButtonColor", "dark ? checkedButtonColor : Dil.tint(surface, Dil.alpha(primary, 0.26))")
        sub(t, "    property color segmentColor:                buttonColor\n",
            "    // (a button's fill is nearly the page's, and a row casts no shadow)\n"
            "    property color segmentColor:                surfaceContainerHigh\n")
    sub(t, line, new + "    // Solid: it lies on the row.\n"
        "    property color segmentChosenDisabledColor:  Dil.tint(surface, %s)\n" % off)
sub(K + "common/segmented_button.dil", "Theme.segmentChosenColor : Theme.checkedDisabledButtonColor",
    "Theme.segmentChosenColor : Theme.segmentChosenDisabledColor")

report()
