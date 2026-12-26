"""Controls review 2026-12-25e, what was left (2026-12-26): a Frame's and a
GroupBox's rim in simple, material2 and fluent was 1.2 to 1.4:1 from the
surface -- the style's faintest divider, where the rim is all that says where
the box is. Each is now a little past 1.5:1 (tools/controls-audit/
theme_contrast.py asks that of a rim). Only the frame's own token changes; the
dividers elsewhere are the style's as they were. Run once.
"""
import os
from edit_lib import sub, report

CTL = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "dil", "controls"))
WHY = "    // (1.5:1 from the surface, as a rim that is all that marks the box -- controls review 2026-12-25e)\n"

sub(os.path.join(CTL, "simple", "theme.dil"),
    "    property color frameOutline:         outlineVariant\n",
    WHY + "    property color frameOutline:         dark ? \"#3a3a46\" : \"#c4c4ce\"\n")
sub(os.path.join(CTL, "material2", "theme.dil"),
    "    property color frameOutline:         outlineVariant\n",
    WHY + "    property color frameOutline:         dark ? \"#383838\" : \"#d0d0d0\"\n")
sub(os.path.join(CTL, "fluent", "theme.dil"),
    "    property color frameOutline:         dark ? \"#ffffff12\" : \"#00000014\"\n",
    WHY + "    property color frameOutline:         dark ? \"#ffffff24\" : \"#00000030\"\n")
report()
