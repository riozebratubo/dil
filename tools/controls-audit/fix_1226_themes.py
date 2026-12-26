"""Controls review 2026-12-25e, what was left (2026-12-26), the styles' part:

  - a SplitView's handle at rest is a divider 1.1 to 1.4:1 from the surface --
    right for a line, too faint for something to take hold of. Every style now
    draws the grip across its middle (SplitView had it, only materialp used
    it) in an ink 3:1 or better; the line itself stays the style's divider;
  - cupertino's placeholder text, 3.3:1 on the grouped background, is the
    accessible system grey in light (4.7:1); dark was already past 4.5;
  - cupertino's Frame and GroupBox had no rim at all, so on a cell or a popup
    (the same white) the box could not be seen: a hairline in the opaque
    separator.

Run once.
"""
import os
import re
from edit_lib import sub, report

HERE = os.path.dirname(os.path.abspath(__file__))
CTL = os.path.normpath(os.path.join(HERE, "..", "..", "dil", "controls"))

NO_GRIP = re.compile(
    r'    property color splitGripColor:            "#00000000"\n'
    r'    property real  splitGripLength:           0\n'
    r'    property real  splitGripThickness:        0\n'
    r'    property real  splitGripPressedLength:    0\n'
    r'    property real  splitGripPressedThickness: 0\n')

# style: (ink, length, thickness, pressed length, pressed thickness)
GRIPS = {
    "material":    ("outline", 48, 4, 24, 4),
    "materialyou": ("outline", 48, 4, 24, 4),
    "material2":   ("onSurfaceVariant", 32, 2, 16, 2),
    "simple":      ("outline", 24, 2, 12, 2),
    "neu":         ("onSurfaceVariant", 24, 2, 12, 2),
    "fluent":      ("controlStrongStroke", 24, 2, 12, 2),
    "cupertino":   ("labelSecondaryOpaque", 24, 2, 12, 2),
}

for style, (ink, length, thick, plength, pthick) in GRIPS.items():
    p = os.path.join(CTL, style, "theme.dil")
    raw = open(p, "rb").read()
    crlf = b"\r\n" in raw
    text = raw.decode("utf-8").replace("\r\n", "\n")
    m = NO_GRIP.search(text)
    if not m:
        sub(p, "this style's five splitGrip lines, as none", "")   # counted as a miss
        continue
    new = ("    // The grip across the middle of the handle: what says it can be taken\n"
           "    // hold of. The line itself is a divider, 1.1 to 1.4:1 from the surface;\n"
           "    // the grip is 3:1 or better (controls review 2026-12-25e).\n"
           "    property color splitGripColor:            %s\n"
           "    property real  splitGripLength:           %d\n"
           "    property real  splitGripThickness:        %d\n"
           "    property real  splitGripPressedLength:    %d\n"
           "    property real  splitGripPressedThickness: %d\n" % (ink, length, thick, plength, pthick))
    text = text[:m.start()] + new + text[m.end():]
    if crlf:
        text = text.replace("\n", "\r\n")
    open(p, "wb").write(text.encode("utf-8"))

C = os.path.join(CTL, "cupertino", "theme.dil")
sub(C, "    property color placeholderText: labelSecondary\n",
    "    // (light: the secondary label is 3.3:1 on the grouped background; this is\n"
    "    // the system grey's accessible shade, 4.7:1 -- controls review 2026-12-25e)\n"
    "    property color placeholderText: dark ? labelSecondary : \"#6c6c70\"\n")
sub(C, "    property color frameOutline:         \"#00000000\"\n"
       "    property real  frameOutlineWidth:    0\n",
    "    // (a Frame and a GroupBox: a hairline, or the box cannot be seen on a cell\n"
    "    // or a popup, which are the same fill -- controls review 2026-12-25e)\n"
    "    property color frameOutline:         opaqueSeparator\n"
    "    property real  frameOutlineWidth:    1\n")
report()
