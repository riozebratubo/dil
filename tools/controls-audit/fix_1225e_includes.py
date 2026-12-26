"""Controls review 2026-12-25e: the native #include a control kept for a native
function it no longer has (the touch slop, the wheel's gathering, the insets'
question moved to shared places). An empty `native { }` block goes with it.
Run once, then build: a header still wanted says so there.
"""
import re
from edit_lib import _path

C = "dil/controls/common/"
GONE = {
    "range_base.dil": ["dil_input.h"],
    "saturation_lightness_picker.dil": ["dil_input.h"],
    "time_picker.dil": ["dil_input.h"],
    "picker_slider.dil": ["dil_input.h"],
    "tumbler.dil": ["dil_input.h"],
    "tool_bar.dil": ["dil_screen.h"],
    "navigation_bar.dil": ["dil_screen.h"],
}
for name, headers in GONE.items():
    p = _path(C + name)
    raw = open(p, "rb").read()
    crlf = b"\r\n" in raw
    t = raw.decode("utf-8").replace("\r\n", "\n")
    for h in headers:
        line = '#include "dil/runtime/%s"\n' % h
        if t.count(line) != 1:
            print("MISS", name, h)
            continue
        t = t.replace(line, "")
    t2 = re.sub(r"\nnative \{\n\}\n", "\n", t)
    if t2 != t:
        print(name, ": empty native block removed")
    t = re.sub(r"\n\n\n+", "\n\n", t2)
    if crlf:
        t = t.replace("\n", "\r\n")
    open(p, "wb").write(t.encode("utf-8"))
print("done")
