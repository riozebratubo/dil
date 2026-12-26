"""Controls review 2026-12-25e: the guides say what is new for a screen's and a
style's author -- `Dil.platform.dragThreshold`,
`Dil.application.keyboardNavigation`, a style's base.txt. In DIL's docs and in
rdil's copies. Run once.
"""
import os
from edit_lib import sub, report

HERE = os.path.dirname(os.path.abspath(__file__))
DIL = os.path.normpath(os.path.join(HERE, "..", ".."))
RDIL = os.path.normpath(os.path.join(DIL, "..", "rdil"))

NAV = """
**`Dil.application.keyboardNavigation`** says whether the keyboard is what is
in use: true from a key going down, and from anything taking the focus that no
pointer gave it (a handler's `forceActiveFocus()`), false from a click or a
tap. The controls' `visualFocus` is their focus and this, so a control that
was clicked holds the focus without its ring, and the ring comes back with the
next key. A control of your own that draws a focus mark asks the same:
`visible: control.activeFocus && Dil.application.keyboardNavigation`.
"""

for root, ctl in ((DIL, "dil/controls"), (RDIL, "controls")):
    t = os.path.join(root, "docs", "TARGETS.md")
    sub(t, "| `isMobile` / `isDesktop` | mobile | desktop | desktop | desktop | mobile |\n",
        "| `isMobile` / `isDesktop` | mobile | desktop | desktop | desktop | mobile |\n"
        "| `dragThreshold` | 8 | 8 | 8 | 8 | 8 |\n")
    sub(t, "None of it changes while the app runs,",
        "`dragThreshold` is how far, in dp, a point may travel before it is a drag\n"
        "and no longer a tap: what the runtime's own flicking and the controls measure\n"
        "by, for an item of yours that takes a drag itself.\n\n"
        "None of it changes while the app runs,")
    sub(t, "## 5. The lifecycle and Back\n", NAV.lstrip("\n") + "\n## 5. The lifecycle and Back\n")
    c = os.path.join(root, "docs", "CUSTOM_CONTROLS_AND_STYLES.md")
    sub(c, "Copy `%s/simple/` and change it piece by piece. Each part keeps its\n"
           "property list (the contract), and only the drawing inside changes.\n" % ctl,
        "Copy `%s/simple/` and change it piece by piece. Each part keeps its\n"
        "property list (the contract), and only the drawing inside changes.\n\n"
        "A style that is another one with a few parts changed need not copy it: a\n"
        "`base.txt` in its folder naming the other style (one word, `material2`) has\n"
        "every file the folder lacks taken from that style, before `common/`. The\n"
        "folder then holds its `theme.dil` and only the parts it draws differently --\n"
        "**materialp** is material2 with a Theme and a switch of its own.\n" % ctl)
report()
