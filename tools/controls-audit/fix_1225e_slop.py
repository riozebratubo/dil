"""Controls review 2026-12-25e: the touch slop is Dil.platform.dragThreshold (the
runtime's own number, in dp), not a native function of its own in each of seven
controls. Run once.
"""
import re
from edit_lib import sub, report, _path

C = "dil/controls/common/"

sub("dil/runtime/dil_screen.h", """// A phone or a tablet (Android, iOS, iPadOS), and anything else.
inline bool is_mobile()""", """// How far a press travels before it is a drag, in dp: what a list measures a
// scroll by (dil::drag_threshold(), which is this in pixels) and what a control
// that takes a drag of its own measures it by -- `Dil.platform.dragThreshold`.
inline float drag_threshold() { return 8.0f; }
// A phone or a tablet (Android, iOS, iPadOS), and anything else.
inline bool is_mobile()""")
sub("dil/runtime/dil_input.cpp", """float drag_threshold(const Ctx& c)
{
    return 8.0f * c.scale;
}""", """float drag_threshold(const Ctx& c)
{
    return platform::drag_threshold() * c.scale;
}""")
sub("dil/compiler/dil_sema.cpp",
    """    { "$platform", "isMobile",           TypeKind::Bool,   false, "dil::platform::is_mobile()",             "1u" },
""", """    { "$platform", "isMobile",           TypeKind::Bool,   false, "dil::platform::is_mobile()",             "1u" },
    // The touch slop, in dp: how far a press travels before it is a drag.
    { "$platform", "dragThreshold",      TypeKind::Real,   false, "(double)dil::platform::drag_threshold()", "1u" },
""")

FILES = ["button_base.dil", "dial.dil", "editable_tool_bar.dil", "picker_slider.dil", "range_base.dil",
         "range_slider.dil", "saturation_lightness_picker.dil", "slider.dil", "switch.dil", "time_picker.dil"]
DEF = re.compile(r"((?:    //[^\n]*\n)*)    function dil_slop\(\) -> real native \{\n[^\n]*\n    \}\n")
for name in FILES:
    p = _path(C + name)
    raw = open(p, "rb").read()
    crlf = b"\r\n" in raw
    t = raw.decode("utf-8").replace("\r\n", "\n")
    uses = t.count("control.dil_slop()")
    t = t.replace("control.dil_slop()", "Dil.platform.dragThreshold")
    m = DEF.search(t)
    gone = ""
    if m:
        # Only a comment that is about the slop goes with the function.
        note = m.group(1)
        keep = note if "slop" not in note.lower() and "threshold" not in note.lower() else ""
        gone = note[len(keep):].strip().splitlines()[0][:60] if note != keep else "(no comment)"
        t = t[:m.start()] + keep + t[m.end():]
    print("%-36s %d use(s), definition %s" % (name, uses, "removed: " + gone if m else "none"))
    if crlf:
        t = t.replace("\n", "\r\n")
    open(p, "wb").write(t.encode("utf-8"))

# SwipeDelegate kept the number in a property it asked for at each press.
sub(C + "swipe_delegate.dil", "    property real slop: 3\n", "    property real slop: Dil.platform.dragThreshold\n")
sub(C + "swipe_delegate.dil", "        dil_metrics()\n", "")
p = _path(C + "swipe_delegate.dil")
raw = open(p, "rb").read()
crlf = b"\r\n" in raw
t = raw.decode("utf-8").replace("\r\n", "\n")
m = re.search(r"((?:    //[^\n]*\n)*)    function dil_metrics\(\) native \{\n[^\n]*\n    \}\n\n?", t)
assert m, "dil_metrics not found"
print("swipe_delegate.dil: dil_metrics removed with:", m.group(1).strip().splitlines()[0][:70])
t = t[:m.start()] + t[m.end():]
if crlf:
    t = t.replace("\n", "\r\n")
open(p, "wb").write(t.encode("utf-8"))

report()
