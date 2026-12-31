"""The by-hand part of the second controls audit of 2026-12-31: the styles' art
and themes, and the ComboBox's label and error state (see fix_1231b_controls.py).
"""
import re
from edit_lib import sub, report, _path

K = "dil/controls/"
C = K + "common/"
STYLES = ["simple", "material", "material2", "materialp", "materialyou", "fluent", "cupertino", "neu"]


def after(path, prop, text):
    """Adds `text` after the line that declares `prop`."""
    raw = open(_path(path), "rb").read().decode("utf-8").replace("\r\n", "\n")
    m = re.search(r"^    property \w+\s+%s:.*\n" % prop, raw, re.M)
    if not m:
        print("MISS", path, prop)
        return
    sub(path, m.group(0), m.group(0) + text)


def reset(path, prop, value, why=""):
    """Gives `prop` another value, with `why` as the comment above it."""
    raw = open(_path(path), "rb").read().decode("utf-8").replace("\r\n", "\n")
    m = re.search(r"^(    property \w+\s+%s:\s*)(.*)\n" % prop, raw, re.M)
    if not m:
        print("MISS", path, prop)
        return
    sub(path, m.group(0), why + m.group(1) + value + "\n")


# ---- tokens every style has ---------------------------------------------------
SEG = {
    "material2": ('dark ? buttonColor : "#eeeeee"', "checkedButtonColor"),
    "materialp": ("buttonColor", "Dil.tint(surface, Dil.alpha(accent, dark ? 0.3 : 0.2))"),
}
BAR = {"materialp": 'dark ? menuColor : "#f3edf7"'}
for s in STYLES:
    t = K + s + "/theme.dil"
    if s not in ("material2", "materialp", "neu"):
        after(t, "accent", """    // The accent where it is ink on the surface: an outline, a ring, a label
    // (a style whose accent does not read there gives a deeper one).
    property color accentInk:       accent
""")
    row, chosen = SEG.get(s, ("buttonColor", "checkedButtonColor"))
    after(t, "checkedButtonTextColor", """    // A SegmentedButton's row and its chosen segment.
    property color segmentColor:                %s
    property color segmentChosenColor:          %s
""" % (row, chosen))
    after(t, "menuColor", """    // A MenuBar's strip.
    property color menuBarColor:         %s
""" % BAR.get(s, "menuColor"))

# ---- contrast -----------------------------------------------------------------
W = "    // (controls audit 2026-12-31: %s)\n"
reset(K + "material2/theme.dil", "switchTrackColor", "Dil.alpha(onSurface, dark ? 0.38 : 0.52)",
      W % "the thumb was 2.2:1 on it in the light")
reset(K + "material2/theme.dil", "datePickerErrorColor", 'dark ? "#e58b99" : error', W % "3.8:1 on the dark dialog")
reset(K + "material2/theme.dil", "timePickerInnerNumberColor", 'dark ? "#a8a8a8" : onSurfaceVariant',
      W % "a shade under 4.5:1 on the dark dial")
reset(K + "material2/theme.dil", "splitHandlePressedColor", "accentInk")
reset(K + "material/theme.dil", "switchThumbColor", 'dark ? "#9a96a0" : outline', W % "2.95:1 on the dark track")
reset(K + "simple/theme.dil", "flatCheckedButtonTextColor", "dark ? accent : Dil.darker(accent, 1.2)",
      W % "3.9:1 on its tint in the light")

# ---- disabled and checked -----------------------------------------------------
reset(K + "materialp/theme.dil", "checkedDisabledButtonColor", "disabledButtonColor",
      "    // As the checked one is: the fill an unchecked one has and the label in the\n"
      "    // accent. (An accent fill, faded, was more than it showed while enabled;\n"
      "    // controls audit 2026-12-31.)\n")
reset(K + "materialp/theme.dil", "checkedDisabledButtonTextColor", "Dil.alpha(accentInk, 0.6)")
reset(K + "material2/theme.dil", "checkedDisabledButtonColor", "Dil.alpha(accent, dark ? 0.16 : 0.1)",
      "    // Fainter than the checked fill, an accent at 0.12 or 0.24 of the surface.\n")
sub(K + "neu/button_background.dil", "readonly property bool sunk: art.active && (art.pressed || art.checked)",
    "// (a checked one stays down while it is disabled, or it read as off; controls\n"
    "    // audit 2026-12-31)\n"
    "    readonly property bool sunk: art.checked || (art.active && art.pressed)")
sub(K + "material2/button_background.dil",
    "color: art.checked && art.active ? Theme.delayBarColor : Theme.delayTrackColor",
    "color: !art.active ? Theme.disabledContainer\n"
    "                     : art.checked ? Theme.delayBarColor : Theme.delayTrackColor")
sub(K + "material2/button_background.dil", "                    color: Theme.delayBarColor\n",
    "                    color: art.active ? Theme.delayBarColor : Theme.disabledIndicatorColor\n")

# ---- materialp's clock --------------------------------------------------------
for p in ("timePickerDialColor", "timePickerBoxColor"):
    reset(K + "materialp/theme.dil", p, 'dark ? "#2b2930" : "#ece6f0"',
          W % "white, it did not show on the dialog" if p == "timePickerDialColor" else "")
sub(K + "materialp/theme.dil", "a 256 dp white dial", "a 256 dp dial")

# ---- sliders: an opaque handle while disabled; the end marks inside the groove
SOLID = ("Dil.tint(Theme.surface, Theme.disabledIndicatorColor)")
for s in ("simple", "material", "material2"):
    sub(K + s + "/slider_groove.dil",
        "        color: art.active ? (art.tinted ? art.tint : Theme.handleColor) : Theme.disabledIndicatorColor\n",
        "        // Solid while disabled: the grey is a veil, and the groove showed\n"
        "        // through the handle (controls audit 2026-12-31).\n"
        "        color: art.active ? (art.tinted ? art.tint : Theme.handleColor) : %s\n" % SOLID)
    sub(K + s + "/range_groove.dil",
        "    readonly property color disc: art.active ? Theme.handleColor : Theme.disabledIndicatorColor\n",
        "    // Solid while disabled: the grey is a veil, and the groove showed through.\n"
        "    readonly property color disc: art.active ? Theme.handleColor : %s\n" % SOLID)

EXT = ("    // With step marks the groove runs 2 dp past the handle's travel at either\n"
       "    // end, so the first and the last dot stand inside it.\n"
       "    readonly property real ext: art.ticks > 0 ? 2 : 0\n")
for s in ("simple", "material"):
    p = K + s + "/slider_groove.dil"
    sub(p, "    readonly property real along: art.room * art.position\n",
        "    readonly property real along: art.room * art.position\n" + EXT)
    sub(p, """        x: art.vertical ? (art.width - art.groove) * 0.5 : art.handleSize * 0.5
        y: art.vertical ? art.handleSize * 0.5 : (art.height - art.groove) * 0.5
        width: art.vertical ? art.groove : art.width - art.handleSize
        height: art.vertical ? art.height - art.handleSize : art.groove
""", """        x: art.vertical ? (art.width - art.groove) * 0.5 : art.handleSize * 0.5 - art.ext
        y: art.vertical ? art.handleSize * 0.5 - art.ext : (art.height - art.groove) * 0.5
        width: art.vertical ? art.groove : art.room + art.ext * 2
        height: art.vertical ? art.room + art.ext * 2 : art.groove
""")
    sub(p, """        x: art.vertical ? (art.width - art.groove) * 0.5 : art.handleSize * 0.5
        y: art.vertical ? art.handleSize * 0.5 + (art.room - art.along) : (art.height - art.groove) * 0.5
        width: art.vertical ? art.groove : art.along
        height: art.vertical ? art.along : art.groove
""", """        x: art.vertical ? (art.width - art.groove) * 0.5 : art.handleSize * 0.5 - art.ext
        y: art.vertical ? art.handleSize * 0.5 + (art.room - art.along) : (art.height - art.groove) * 0.5
        width: art.vertical ? art.groove : art.along + art.ext
        height: art.vertical ? art.along + art.ext : art.groove
""")
    p = K + s + "/range_groove.dil"
    sub(p, "    readonly property real across: (art.thick - art.groove) * 0.5\n",
        "    readonly property real across: (art.thick - art.groove) * 0.5\n" + EXT)
    sub(p, """        x: art.vertical ? art.across : art.half
        y: art.vertical ? art.half : art.across
        width: art.vertical ? art.groove : art.room
        height: art.vertical ? art.room : art.groove
""", """        x: art.vertical ? art.across : art.half - art.ext
        y: art.vertical ? art.half - art.ext : art.across
        width: art.vertical ? art.groove : art.room + art.ext * 2
        height: art.vertical ? art.room + art.ext * 2 : art.groove
""")

for f, press in (("slider_groove.dil", ["pressed"]), ("range_groove.dil", ["firstPressed", "secondPressed"])):
    p = K + "cupertino/" + f
    sub(p, "        opacity: art.active ? 1 : 0.5\n", "", 0)
    for w in press:
        sub(p, "color: Dil.rgba(0, 0, 0, art.%s ? 0.28 : 0.2)" % w,
            "color: Dil.rgba(0, 0, 0, !art.active ? 0.1 : art.%s ? 0.28 : 0.2)" % w)
    sub(p, "            color: Theme.handleColor\n",
        "            // Half-way to the page while disabled, and solid: at half opacity\n"
        "            // the groove showed through it (controls audit 2026-12-31).\n"
        "            color: art.active ? Theme.handleColor : Dil.tint(Theme.surface, Dil.alpha(Theme.handleColor, 0.5))\n", 0)

# ---- neu's segments -----------------------------------------------------------
sub(K + "neu/segment_background.dil", """    property bool  chosen: false
    property bool  leftEnd: true""", """    property bool  chosen: false
    // The veil of a segment under the pointer or held: where its key would be.
    property bool  veil: false
    property bool  active: true
    property bool  leftEnd: true""")
sub(K + "neu/segment_background.dil", "        visible: !art.chosen\n",
    "        visible: !art.chosen && !art.veil\n        opacity: art.active ? 1 : 0.5\n")
sub(K + "neu/segment_background.dil", "        visible: art.chosen\n",
    "        visible: art.chosen\n        opacity: art.active ? 1 : 0.5\n")
sub(K + "neu/segment_background.dil", """    NeuRaised {
        visible: art.chosen""", """    Rectangle {
        visible: art.veil
        anchors.fill: parent
        anchors.margins: 3
        radius: Math.max(0, art.cornerRadius - 3)
        color: art.fill
    }

    NeuRaised {
        visible: art.chosen""")

# ---- material's popup shadow --------------------------------------------------
p = K + "material/popup_background.dil"
sub(p, "    readonly property real reach: art.elevation * 2.5\n", "    readonly property real reach: art.elevation * 4\n")
sub(p, "Theme.dark ? 0.07 : 0.035)", "Theme.dark ? 0.04 : 0.016)")
sub(p, "        model: art.elevation > 0 ? 6 : 0\n", "        model: art.elevation > 0 ? 12 : 0\n")
sub(p, "            readonly property real out: art.reach * (index + 1) / 6\n",
    "            // Closer together near the card: the shadow falls off as a blurred\n"
    "            // one does. (Six even steps, twice as strong and half as far, read\n"
    "            // as a dark outline; controls audit 2026-12-31.)\n"
    "            readonly property real out: art.reach * (index + 1) * (index + 1) / 144\n")

# ---- reduced motion -----------------------------------------------------------
def still(path):
    raw = open(_path(path), "rb").read().decode("utf-8")
    new = re.sub(r"(Behavior on \w+ \{ \w+Animation \{ duration: )((?:art\.\w+ \? \d+ : )?\d+)",
                 lambda m: m.group(1) + "Theme.reduceMotion ? 0 : " + m.group(2), raw)
    new = new.replace("{ duration: 150ms }", "{ duration: Theme.reduceMotion ? 0ms : 150ms }")
    if new == raw:
        print("MISS motion", path)
    open(_path(path), "wb").write(new.encode("utf-8"))


for f in ("material2/radio_indicator", "material2/switch_indicator", "materialp/switch_indicator",
          "fluent/radio_indicator", "fluent/range_groove", "fluent/slider_groove", "fluent/switch_indicator",
          "cupertino/radio_indicator", "cupertino/switch_indicator", "neu/check_indicator",
          "neu/delegate_background", "neu/neu_raised", "neu/radio_indicator", "neu/switch_indicator"):
    still(K + f + ".dil")

# ---- fluent: a wrong ComboBox -------------------------------------------------
sub(K + "fluent/text_field_box.dil", "    readonly property bool lit: art.focused && !art.key\n",
    "    // (a box pressed like a button too, when what is in it is wrong: its ring\n"
    "    // is the focus's and has no error colour)\n"
    "    readonly property bool lit: art.focused && (!art.key || Dil.colorEqual(art.accent, Theme.error))\n")
sub(K + "fluent/text_field_box.dil", "shown: art.key && art.focused && art.active",
    "shown: art.key && art.focused && art.active && !art.lit")

# ---- ComboBox: a label, and a wrong pick --------------------------------------
B = C + "combo_box.dil"
sub(B, """    readonly property bool dil_placeholderShown: control.displayText == "" && control.placeholderText != ""
""", """    readonly property bool dil_placeholderShown: control.displayText == "" && control.placeholderText != ""
                                                 && !control.floatingLabel

    // The placeholder floats as the box's label once it shows something, is
    // typed in or is open, as a TextField's does and where that does (the
    // style says; a screen may too). A box in a form of floating labels lost
    // its name with the first pick (controls audit 2026-12-31).
    property bool floatingLabel: Theme.textFieldFloatingLabel
    readonly property bool floated: control.floatingLabel && control.placeholderText != ""
                                    && (control.displayText != "" || control.opened
                                        || (control.editable && (control.editText != "" || editor.activeFocus)))
    property real dil_labelScale: control.floated ? 0.8 : 1
    Behavior on dil_labelScale { NumberAnimation { duration: Theme.reduceMotion ? 0 : 300; easing.type: Easing.OutSine } }
    readonly property real dil_labelFloat: (1 - control.dil_labelScale) / 0.2
    readonly property real dil_labelRoom: Math.max(1, control.width - control.leftPadding
                                                      - (Theme.comboTriangle ? 40 : control.rightPadding + Theme.spacing + 14))
    readonly property real dil_labelW: Math.min(label.implicitWidth, control.dil_labelRoom)
    // Where the style floats a label above its box, the room it does it in
    // (TextField's topInset).
    readonly property real dil_aboveRoom: Theme.textFieldLabelAbove && control.floatingLabel
                                          && control.placeholderText != ""
                                          ? Math.round(label.implicitHeight * 0.8) + 2 : 0
    property real topInset: control.dil_aboveRoom

    // What is picked is wrong (a form's required box left alone): the box and
    // its label in the style's error colour, as a TextField's `invalid`. The
    // screen says when.
    property bool invalid: false
""")
sub(B, "text: Theme.comboBoxFillsWidth ? \"\" : TextLines.widest(control.model)\n",
    "text: Theme.comboBoxFillsWidth ? \"\"\n"
    "            : TextLines.widest(control.model) + (control.floatingLabel ? \"\\n\" + control.placeholderText : \"\")\n")
sub(B, """                    + control.topPadding + control.bottomPadding
    minHeight: Theme.textFieldMinHeight
""", """                    + control.topPadding + control.bottomPadding + control.topInset
    minHeight: Theme.textFieldMinHeight + control.topInset
""")
sub(B, """    // What it is set to; unset, what it asks for.
    Accessible.name: control.currentText != "" ? control.currentText : control.placeholderText
""", """    // What it asks for, and what it is set to, as a TextField says them; with
    // no placeholder what it is set to is all there is to call it by. (The
    // name was the pick alone, and nothing said what it was a pick of;
    // controls audit 2026-12-31.) Where the two are the same it is said once
    // (dil::a11y), so a name the screen gives keeps the value beside it.
    Accessible.name: control.placeholderText != "" ? control.placeholderText : control.currentText
    Accessible.description: (control.invalid ? dTr("Invalid entry") + ". " : "") + control.currentText
""")
sub(B, """        id: boxHolder
        anchors.fill: parent
        clip: false
        TextFieldBox {
            focused: control.visualFocus || control.opened
""", """        id: boxHolder
        anchors.fill: parent
        anchors.topMargin: control.topInset
        clip: false
        TextFieldBox {
            focused: control.visualFocus || control.opened || control.invalid
            accent: control.invalid ? Theme.error : Theme.accentInk
            gapStart: control.mirrored ? control.width - control.leftPadding - control.dil_labelW * 0.8 : control.leftPadding
            gapWidth: control.floated && !Theme.textFieldLabelAbove ? control.dil_labelW * 0.8 : 0
""")
sub(B, """    HorizontalLayout {
        anchors.fill: parent
        anchors.leftMargin: control.leftPadding
""", """    // The floating label, as TextField's: at the text's place while there is
    // none, and up at 0.8 once there is.
    Text {
        id: label
        visible: control.floatingLabel && control.placeholderText != ""
        text: control.placeholderText
        maxWidth: control.dil_labelRoom
        elide: Text.ElideRight
        color: !control.enabled ? Theme.disabledText
             : control.invalid ? Theme.error
             : control.floated && (control.visualFocus || control.opened) ? Theme.accentInk : Theme.placeholderText
        font.pixelSize: control.font_pixelSize
        font.family: control.font_family
        x: control.mirrored ? control.width - control.leftPadding - control.dil_labelW : control.leftPadding
        y: control.topInset + (control.height - control.topInset - label.implicitHeight) / 2 * (1 - control.dil_labelFloat)
           - (label.implicitHeight + control.dil_aboveRoom) / 2 * control.dil_labelFloat
        transform: Scale {
            xScale: control.dil_labelScale
            yScale: control.dil_labelScale
            origin.x: control.mirrored ? label.width : 0
            origin.y: label.height * 0.5
        }
    }

    HorizontalLayout {
        anchors.fill: parent
        anchors.topMargin: control.topInset
        anchors.leftMargin: control.leftPadding
""")
sub(B, "                placeholderTextColor: control.enabled ? Theme.placeholderText : Theme.disabledText\n",
    "                placeholderTextColor: control.floatingLabel ? \"#00000000\"\n"
    "                                    : control.enabled ? Theme.placeholderText : Theme.disabledText\n")

report()
