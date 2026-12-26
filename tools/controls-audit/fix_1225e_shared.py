"""Controls review 2026-12-25e: two more things several controls each carried a
copy of -- the bars' "are the insets kept clear already" question
(common/inset_probe.dil) and the widest-text measure of a ComboBox and a Tumbler
(common/widest_line.dil). Run once.
"""
import re
from edit_lib import sub, report, _path

C = "dil/controls/common/"


def rx(name, pattern, repl, what):
    p = _path(C + name)
    raw = open(p, "rb").read()
    crlf = b"\r\n" in raw
    t = raw.decode("utf-8").replace("\r\n", "\n")
    n = len(re.findall(pattern, t))
    if n != 1:
        print("MISS (%d) %s: %s" % (n, name, what))
        return
    t = re.sub(pattern, repl, t, count=1)
    if crlf:
        t = t.replace("\n", "\r\n")
    open(p, "wb").write(t.encode("utf-8"))


ASK = (r"(?P<note>(?:    //[^\n]*\n)*)    property bool dil_insetClear: false\n"
       r"    function dil_askInset\(\) native \{\n[^\n]*\n    \}\n")
PROBE = ("    // Not inside a box that keeps the insets clear already (inset_probe.dil).\n"
         "    InsetProbe { id: insetProbe }\n"
         "    readonly property bool dil_insetClear: insetProbe.clear\n")

for name in ("tool_bar.dil", "tab_bar.dil", "editable_tool_bar.dil", "large_top_app_bar.dil", "toast_manager.dil"):
    rx(name, ASK, PROBE.replace("\\", "\\\\"), "the question")

sub(C + "tool_bar.dil", "    Component.onCompleted: { control.dil_askInset() }\n    onWidthChanged: { control.dil_askInset() }\n", "")
sub(C + "tab_bar.dil", "    onWidthChanged: { control.dil_askInset() }\n", "")
sub(C + "tab_bar.dil", "        control.dil_askInset()\n", "")
sub(C + "editable_tool_bar.dil", "        control.dil_askInset()\n", "")
sub(C + "editable_tool_bar.dil", "    onWidthChanged: { control.dil_askInset(); control.dil_markSoon() }\n",
    "    onWidthChanged: { control.dil_markSoon() }\n")
sub(C + "large_top_app_bar.dil", "    onWidthChanged: { control.dil_askInset() }\n", "")
sub(C + "large_top_app_bar.dil", "    Component.onCompleted: { control.dil_askInset(); control.dil_hold() }\n",
    "    Component.onCompleted: { control.dil_hold() }\n")
sub(C + "toast_manager.dil", "    Component.onCompleted: { manager.dil_askInset() }\n    onWidthChanged: { manager.dil_askInset() }\n", "")

# NavigationBar is built on NavigationBarBase, whose children are the bar's items:
# the probe is the base's (a rail and a suite have it too, and never ask it).
rx("navigation_bar.dil", ASK + r"    Component\.onCompleted: \{ control\.dil_askInset\(\) \}\n"
                               r"    onWidthChanged: \{ control\.dil_askInset\(\) \}\n",
   "    // Not inside a box that keeps the insets clear already: the base's probe\n"
   "    // (inset_probe.dil).\n"
   "    readonly property bool dil_insetClear: control.dil_insetsKept\n", "the question")
sub(C + "navigation_bar_base.dil", """    slot background: backgroundHolder
""", """    // Whether what holds the bar keeps the system's insets clear already
    // (inset_probe.dil): what a NavigationBar asks before it pads itself.
    InsetProbe { id: insetProbe }
    readonly property bool dil_insetsKept: insetProbe.clear

    slot background: backgroundHolder
""")

# ---- the widest text ---------------------------------------------------------------
LONGEST = (r"(?P<note>(?:    //[^\n]*\n)*)    readonly property string dil_longest: [^\n]*\n"
           r"    function dil_longestText\(\) -> string \{\n(?:(?:        [^\n]*|)\n)*?    \}\n")
rx("combo_box.dil", LONGEST, "", "dil_longestText")
rx("tumbler.dil", LONGEST, "", "dil_longestText")
sub(C + "combo_box.dil", """    Text {
        id: widest
        visible: false
        text: control.dil_longest
""", """    // As wide as its widest row asks, not only the current one: the box
    // changed width with every pick, and what was beside it moved (controls
    // review 2026-12-24). Nothing is measured for a box that fills its row.
    WidestLine {
        id: widest
        candidates: control.model
        measuring: !Theme.comboBoxFillsWidth
""")
sub(C + "tumbler.dil", """    Text {
        id: widest
        visible: false
        text: control.dil_longest
""", """    WidestLine {
        id: widest
        candidates: control.model
""")

report()
