"""Controls review 2026-12-25e, the styles' part: neu's press feedback, the step
marks three styles never drew, the low-contrast tokens, and what was dead.
Run once.
"""
from edit_lib import sub, report

S = "dil/controls/"

# ---- neu: a press shows on the indicator, the knob and the switch --------------------
sub(S + "neu/check_indicator.dil", """        cornerRadius: art.corner
        hovered: art.hovered
""", """        cornerRadius: art.corner
        // (a press shows: the box gave no sign until the tick came; controls
        // review 2026-12-25e)
        pressed: art.pressed
        hovered: art.hovered
""")
sub(S + "neu/radio_indicator.dil", """        cornerRadius: art.box * 0.5
        hovered: art.hovered
""", """        cornerRadius: art.box * 0.5
        pressed: art.pressed
        hovered: art.hovered
""")
sub(S + "neu/switch_indicator.dil", """        cornerRadius: art.trackH * 0.5
        focused: art.focused
""", """        cornerRadius: art.trackH * 0.5
        // (the pointer and a press show on the track: there was neither;
        // controls review 2026-12-25e)
        pressed: art.pressed
        hovered: art.hovered
        focused: art.focused
""")
sub(S + "neu/slider_groove.dil", """            cornerRadius: art.half
            hovered: art.hovered
""", """            cornerRadius: art.half
            pressed: art.pressed
            hovered: art.hovered
""")
sub(S + "neu/range_groove.dil", """            cornerRadius: art.half
            hovered: art.firstHovered
""", """            cornerRadius: art.half
            pressed: art.firstPressed
            hovered: art.firstHovered
""")
sub(S + "neu/range_groove.dil", """            cornerRadius: art.half
            hovered: art.secondHovered
""", """            cornerRadius: art.half
            pressed: art.secondPressed
            hovered: art.secondHovered
""")

# ---- SegmentBackground: `active` is gone (the control dims itself whole) --------------
sub(S + "neu/segment_background.dil", "    property bool  active: true\n", "")
sub(S + "neu/segment_background.dil", "    opacity: art.active ? 1 : 0.5\n", "")
sub(S + "common/segment_background.dil", "    property bool  active: true\n", "")
sub(S + "common/segmented_button.dil", """        cornerRadius: control.cornerRadius
        active: control.enabled
""", """        cornerRadius: control.cornerRadius
""")
sub(S + "common/segmented_button.dil", """                    fill: Theme.checkedButtonColor
                    active: control.enabled
""", """                    fill: Theme.checkedButtonColor
""")

# ---- step marks, in the three styles that drew none ----------------------------------
DOT_NOTE = """    // A discrete slider's step marks (`ticks`: one a step, both ends counted):
    // a dot a step along the track, in the surface's colour over the part
    // that is filled and the fill's over the rest. This style drew none
    // (controls review 2026-12-25e).
"""
SLIDER_DOTS = DOT_NOTE + """    for i in 0..art.ticks {
        Rectangle {
            readonly property real at: art.ticks > 1 ? i / (art.ticks - 1) : 0
            x: art.vertical ? (art.width - 2) * 0.5 : art.handleSize * 0.5 - 1 + art.room * at
            y: art.vertical ? art.handleSize * 0.5 - 1 + art.room * (1 - at) : (art.height - 2) * 0.5
            width: 2
            height: 2
            radius: 1
            color: art.position > at ? Theme.surface : art.fill
        }
    }
"""
RANGE_DOTS = DOT_NOTE + """    for i in 0..art.ticks {
        Rectangle {
            readonly property real at: art.ticks > 1 ? i / (art.ticks - 1) : 0
            x: art.vertical ? (art.thick - 2) * 0.5 : art.half - 1 + art.room * at
            y: art.vertical ? art.len - (art.half + art.room * at) - 1 : (art.thick - 2) * 0.5
            width: 2
            height: 2
            radius: 1
            color: at > art.first && at < art.second ? Theme.surface : art.fill
        }
    }
"""
LINE_NOTE = """    // A discrete slider's step marks (`ticks`: one a step, both ends counted):
    // a short line a step beside the groove. This style drew none (controls
    // review 2026-12-25e).
"""
SLIDER_LINES = LINE_NOTE + """    for i in 0..art.ticks {
        Rectangle {
            readonly property real at: art.ticks > 1 ? i / (art.ticks - 1) : 0
            x: art.vertical ? (art.width + art.handleSize) * 0.5 + 2 : art.half + art.room * at - 0.5
            y: art.vertical ? art.half + art.room * (1 - at) - 0.5 : (art.height + art.handleSize) * 0.5 + 2
            width: art.vertical ? 4 : 1
            height: art.vertical ? 1 : 4
            color: Theme.onSurfaceVariant
        }
    }
"""
RANGE_LINES = LINE_NOTE + """    for i in 0..art.ticks {
        Rectangle {
            readonly property real at: art.ticks > 1 ? i / (art.ticks - 1) : 0
            x: art.vertical ? (art.thick + art.handleSize) * 0.5 + 2 : art.half + art.room * at - 0.5
            y: art.vertical ? art.len - (art.half + art.room * at) - 0.5 : (art.thick + art.handleSize) * 0.5 + 2
            width: art.vertical ? 4 : 1
            height: art.vertical ? 1 : 4
            color: Theme.onSurfaceVariant
        }
    }
"""
A = """    StateLayer {
        x: art.vertical ? (art.width - Theme.touchTarget) * 0.5
"""
sub(S + "material/slider_groove.dil", A, SLIDER_DOTS + A)
A = """    Rectangle {
        x: art.vertical ? (art.width - art.handleSize) * 0.5 : art.along
"""
sub(S + "simple/slider_groove.dil", A, SLIDER_DOTS + A)
A = """    StateLayer {
        x: art.vertical ? (art.thick - art.halo) * 0.5 : art.c1 - art.halo * 0.5
"""
sub(S + "material/range_groove.dil", A, RANGE_DOTS + A)
A = """    Rectangle {
        x: art.vertical ? (art.thick - art.handleSize) * 0.5 : art.c1 - art.half
"""
sub(S + "simple/range_groove.dil", A, RANGE_DOTS + A)
A = """    Item {
        x: art.vertical ? (art.width - art.handleSize) * 0.5 : art.along
"""
sub(S + "neu/slider_groove.dil", A, SLIDER_LINES + A)
A = """    Item {
        x: art.vertical ? (art.thick - art.handleSize) * 0.5 : art.c1 - art.half
"""
sub(S + "neu/range_groove.dil", A, RANGE_LINES + A)

# ---- simple: a popup's card stands off the page by a rim that can be seen -------------
sub(S + "simple/popup_background.dil", """// Style art: it only draws. Simple is a filled box with the same rim its
// frames have, so what is above the page is told apart by its outline rather
// than by its colour.
""", """// Style art: it only draws. Simple is a filled box with a rim, so what is
// above the page is told apart by its outline rather than by its colour or a
// shadow -- the style's `outline`, not the frames' faint one: at 1.3:1 a menu
// over a page of the same colour had no edge to speak of (controls review
// 2026-12-25e).
""")
sub(S + "simple/popup_background.dil", "    property color outline: Theme.frameOutline\n",
    "    property color outline: Theme.outline\n")

# ---- contrast ------------------------------------------------------------------------


def token(style, name, old, new, why):
    """One token's value, whatever the spacing after its colon."""
    import re
    from edit_lib import _path
    p = _path(S + style + "/theme.dil")
    raw = open(p, "rb").read()
    crlf = b"\r\n" in raw
    t = raw.decode("utf-8").replace("\r\n", "\n")
    pat = re.compile(r"(\n    property color +%s:\s+)%s(?=\s*(//.*)?\n)" % (re.escape(name), re.escape(old)))
    if len(pat.findall(t)) != 1:
        print("MISS token", style, name, "(wanted `%s`)" % old)
        return
    t = pat.sub(lambda m: "\n    // " + why + m.group(1) + new, t, 1)
    if crlf:
        t = t.replace("\n", "\r\n")
    open(p, "wb").write(t.encode("utf-8"))


WHY_PH = "(a text field's hint at 3:1 and more; the tertiary label was 1.7:1 -- controls review 2026-12-25e)"
token("cupertino", "placeholderText", "labelTertiary", "labelSecondary", WHY_PH)
WHY_SH = "(3:1 and more against the sheet, as a thing to take hold of -- controls review 2026-12-25e)"
token("cupertino", "sheetHandleColor", 'dark ? "#5a5a5f" : "#c7c7cc"', "gray", WHY_SH)
token("fluent", "sheetHandleColor", "outlineVariant", "outline", WHY_SH)
token("material2", "sheetHandleColor", "outline", "onSurfaceVariant", WHY_SH)
token("materialp", "sheetHandleColor", "outline", "onSurfaceVariant", WHY_SH)
token("materialp", "splitHandleColor", "surfaceContainerHigh", "dark ? surfaceContainerHigh : outlineVariant",
      "(light, it was white on the near-white surface: no line at all -- controls review 2026-12-25e)")

# The sheet's handle at its colour's full strength: at 60 % no style's reached 3:1.
sub(S + "common/bottom_sheet.dil", "                opacity: keyed ? 1.0 : 0.6\n", "")

# ---- fluent: which fills are the style's own is the Theme's to say --------------------
sub(S + "fluent/button_background.dil", """    readonly property bool own: !art.subtle && !art.solid
                                && !(art.fill == Theme.buttonColor || art.fill == Theme.flatCheckedButtonColor
                                     || art.fill == Theme.toolButtonHighlightedColor || art.fill == Theme.spinBoxColor
                                     || art.fill == Theme.flatHighlightedButtonColor)
""", """    // (Which fills are the style's is the Theme's to say, beside the tokens
    // themselves: the list was kept here, where a new token was not added.)
    readonly property bool own: !art.subtle && !art.solid && !Theme.isControlFill(art.fill)
""")
sub(S + "fluent/theme.dil",
    """    function platformMenuShowDelay() -> int reads() native { return dil::menu_show_delay_ms(); }
""", """    function platformMenuShowDelay() -> int reads() native { return dil::menu_show_delay_ms(); }

    // Whether `c` is one of the style's own see-through fills for a button's
    // box, which ButtonBackground swaps for the hover and pressed tokens;
    // any other see-through fill is a screen's own, and is dimmed instead.
    // A fill added to the tokens a Button, a ToolButton or a SpinBox may be
    // given goes in here too.
    function isControlFill(c: color) -> bool {
        return c == buttonColor || c == flatCheckedButtonColor || c == toolButtonHighlightedColor
               || c == spinBoxColor || c == flatHighlightedButtonColor
    }
""")

# ---- dead: a duration that was 0 either way -------------------------------------------
for style in ("neu", "simple"):
    for name in ("popupEnterDuration", "popupExitDuration"):
        import re
        from edit_lib import _path
        p = _path(S + style + "/theme.dil")
        raw = open(p, "rb").read()
        t = raw.decode("utf-8")
        n = len(re.findall(r"(property real +%s: +)reduceMotion \? 0 : 0" % name, t))
        if n != 1:
            print("MISS", style, name)
            continue
        t = re.sub(r"(property real +%s: +)reduceMotion \? 0 : 0" % name, r"\g<1>0", t)
        open(p, "wb").write(t.encode("utf-8"))

report()
