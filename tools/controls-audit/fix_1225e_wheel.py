"""Controls review 2026-12-25e: the wheel's notch gathering, which seven controls
each carried (a property and a native function), is common/wheel_steps.dil.
Run once.
"""
import re
from edit_lib import _path

C = "dil/controls/common/"


def load(name):
    raw = open(_path(C + name), "rb").read()
    return raw.decode("utf-8").replace("\r\n", "\n"), b"\r\n" in raw


def save(name, t, crlf):
    import time
    if crlf:
        t = t.replace("\n", "\r\n")
    for attempt in range(8):         # (a scanner may hold the file a moment)
        try:
            open(_path(C + name), "wb").write(t.encode("utf-8"))
            return
        except OSError:
            time.sleep(0.5)
    raise SystemExit("could not write " + name)


def converted(name):
    """Done by an earlier run that stopped part way."""
    t, _ = load(name)
    return "dil_wheelSteps" not in t and "dil_wheelAcc" not in t and "onWheel: { control.dil_wheel(deltaY" not in t \
        and "control.dil_wheel(deltaY != 0" not in t


def once(t, pattern, repl, what, flags=0):
    n = len(re.findall(pattern, t, flags))
    assert n == 1, "%s: %d match(es)" % (what, n)
    return re.sub(pattern, repl, t, count=1, flags=flags)


BLOCK = re.compile(r"""    if control\.wheelEnabled \{
        Item \{
            anchors\.fill: parent
            WheelHandler \{
(?:                //[^\n]*\n)*                onWheel: \{ (?P<guard>if !area\.pressed \{ )?control\.dil_wheel\(deltaY != 0 \? deltaY : deltaX\) \}(?: \})?
            \}
        \}
    \}
""")
ACC = re.compile(r"(?P<note>(?:    //[^\n]*\n)*)    property real dil_wheelAcc: 0\n"
                 r"    function dil_wheelSteps\(notches: real\) -> int native \{\n(?:[^\n]*\n){4}    \}\n")


def block(t, name):
    m = BLOCK.search(t)
    assert m and len(BLOCK.findall(t)) == 1, name + ": wheel block"
    call = "control.dil_wheel(notches, whole)"
    if m.group("guard"):
        call = ("// (not under a finger: the release would only put the value back)\n"
                "            onTurned: { if !area.pressed { " + call + " } }")
    else:
        call = "onTurned: { " + call + " }"
    new = ("    if control.wheelEnabled {\n        WheelSteps {\n            anchors.fill: parent\n            "
           + call + "\n        }\n    }\n")
    return t[:m.start()] + new + t[m.end():]


def drop_acc(t, name):
    m = ACC.search(t)
    assert m and len(ACC.findall(t)) == 1, name + ": accumulator"
    print("  %s: accumulator gone, with its note: %s" % (name, (m.group("note").strip().splitlines() or ["(none)"])[0][:60]))
    return t[:m.start()] + t[m.end():]


# ---- the base of the sliders and the dial ---------------------------------------------
if not converted("range_base.dil"):
    t, crlf = load("range_base.dil")
    t = drop_acc(t, "range_base.dil")
    save("range_base.dil", t, crlf)

if not converted("value_base.dil"):
    t, crlf = load("value_base.dil")
    t = once(t, r"    function dil_wheel\(notches: real\) \{", "    function dil_wheel(notches: real, whole: int) {", "value_base sig")
    t = once(t, r"            let whole: int = control\.dil_wheelSteps\(notches\)\n", "", "value_base steps")
    save("value_base.dil", t, crlf)

for name in ("slider.dil", "dial.dil"):
    if converted(name):
        continue
    t, crlf = load(name)
    save(name, block(t, name), crlf)

t, crlf = load("range_slider.dil")
if converted("range_slider.dil"):
    t = None
if t is not None:
  if True:
    t = block(t, "range_slider.dil")
    t = once(t, r"    function dil_wheel\(notches: real\) \{", "    function dil_wheel(notches: real, whole: int) {", "range_slider sig")
    t = once(t, r"            let whole: int = control\.dil_wheelSteps\(notches\)\n", "", "range_slider steps")
    save("range_slider.dil", t, crlf)

# ---- the four that step by whole notches alone ----------------------------------------
for name in ("spin_box.dil", "combo_box.dil", "tab_bar.dil", "tumbler.dil"):
    if converted(name):
        continue
    t, crlf = load(name)
    t = block(t, name)
    t = once(t, r"    function dil_wheel\(notches: real\) \{", "    function dil_wheel(notches: real, whole: int) {", name + " sig")
    t = once(t, r"        let n: int = control\.dil_wheelSteps\(notches\)\n", "        let n: int = whole\n", name + " steps")
    t = drop_acc(t, name)
    save(name, t, crlf)

# ---- the two with wheel handlers of their own -----------------------------------------
KEEP = """    // The wheel's parts of a notch, gathered into whole ones (wheel_steps.dil):
    // the handlers %s are this control's own.
    WheelSteps {
        id: wheelAcc
        listens: false
        visible: false
        width: 0
        height: 0
    }

"""
t, crlf = load("swipe_view.dil")
t = once(t, r"    property real dil_wheelAcc: 0\n", "", "swipe_view acc")
t = once(t, r"control\.dil_wheelSteps\(notches\)", "wheelAcc.steps(notches)", "swipe_view call")
t = once(t, r"\n    function dil_wheelSteps\(notches: real\) -> int native \{\n(?:[^\n]*\n){4}    \}\n", "\n", "swipe_view fn")
t = once(t, r"    Flickable \{\n        id: flick\n", (KEEP % "in the view below").replace("\\", "\\\\") + "    Flickable {\n        id: flick\n", "swipe_view keep")
save("swipe_view.dil", t, crlf)

t, crlf = load("date_picker.dil")
t = once(t, r"    property real dil_wheelAcc: 0\n", "", "date_picker acc")
t = once(t, r"control\.dil_wheelSteps\(notches\)", "wheelAcc.steps(notches)", "date_picker call")
t = once(t, r"    function dil_wheelSteps\(notches: real\) -> int native \{\n(?:[^\n]*\n){4}    \}\n", "", "date_picker fn")
t = once(t, r"    Column \{\n        id: body\n", (KEEP % "over the days").replace("\\", "\\\\") + "    Column {\n        id: body\n", "date_picker keep")
save("date_picker.dil", t, crlf)
print("done")
