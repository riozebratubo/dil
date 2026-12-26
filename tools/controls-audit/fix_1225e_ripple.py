"""Controls review 2026-12-25e: the press ripple of the Material styles, which
material, material2, materialp and materialyou each carried whole in their
state_layer.dil (some 130 lines, the same but for a colour and three times),
moved to common/ripple.dil. Run once, after the styles' own fixes.
"""
import os
import re
from edit_lib import _path

S = "dil/controls/"
MARK = "    // ---- the ripple ---"


def read(p):
    raw = open(_path(p), "rb").read()
    return raw.decode("utf-8").replace("\r\n", "\n"), b"\r\n" in raw


def write(p, text, crlf):
    if crlf:
        text = text.replace("\n", "\r\n")
    open(_path(p), "wb").write(text.encode("utf-8"))


# ---- common/ripple.dil, from material's (the plainest of the four) -------------------
src, crlf = read(S + "material/state_layer.dil")
at = src.index(MARK)
body = src[at:]
assert body.rstrip().endswith("}"), "material/state_layer.dil does not end as expected"
body = body.rstrip()[:-1].rstrip() + "\n"        # less the component's closing brace

for old, new in (
    ("layer.pressed && layer.active && (!layer.rounded || layer.circle)", "layer.down && (!layer.rounded || layer.circle)"),
    ("layer.pressed && layer.active && layer.rounded && !layer.circle", "layer.down && layer.rounded && !layer.circle"),
    ("to: layer.waveOn ? Theme.pressedOpacity : 0", "to: layer.waveOn ? layer.strength : 0"),
    ("to: layer.shapeOn ? Theme.pressedOpacity : 0", "to: layer.shapeOn ? layer.strength : 0"),
    ("duration: Theme.reduceMotion ? 0 : layer.waveOn ? 220 : 333;", "duration: layer.waveOn ? layer.arriveMs : layer.leaveMs;"),
    ("duration: Theme.reduceMotion ? 0 : layer.shapeOn ? 220 : 333;", "duration: layer.shapeOn ? layer.arriveMs : layer.leaveMs;"),
):
    assert body.count(old) == 1, old
    body = body.replace(old, new)
assert body.count("duration: Theme.reduceMotion ? 0 : 280;") == 2
body = body.replace("duration: Theme.reduceMotion ? 0 : 280;", "duration: layer.growMs;")
body = body.replace("        // (The same geometry as materialyou's and material2's.)\n", "")
body = body.replace(MARK + "-----------------------------------------------------\n    //\n", "", 1)

HEAD = """// Ripple -- Material's press ripple: a circle of the content colour growing
// from where the finger went down and fading as it goes.
//
//     Ripple {
//         anchors.fill: parent
//         ink: layer.ink; cornerRadius: layer.cornerRadius
//         down: layer.pressed && layer.active
//         pressX: layer.pressX; pressY: layer.pressY
//     }
//
// What the StateLayer of each Material style (material, material2 with
// materialp, materialyou) draws a press with: until 2026-12-25 each carried
// the whole of this, the same but for the colour, its strength and three
// times, and a fix to the geometry was made four times over. `ink` is the
// colour and `strength` its opacity when it has arrived; `growMs`, `arriveMs`
// and `leaveMs` are how long it takes to open, to come and to dissolve.
//
// The ripple stays inside the control's rounded shape, not just its box: it is
// drawn as the part of its circle inside the control (see below), since a
// clip is only ever a rectangle.

Ripple : Item {
    id: layer

    property color ink: Theme.onSurface
    property real  cornerRadius: 0
    // A press that shows: the control pressed, and enabled.
    property bool  down: false
    property real  pressX: 0
    property real  pressY: 0
    property real  strength: Theme.pressedOpacity
    // At once for a person who asked for less motion (Theme.reduceMotion).
    property real  growMs: Theme.reduceMotion ? 0 : 280
    property real  arriveMs: Theme.reduceMotion ? 0 : 220
    property real  leaveMs: Theme.reduceMotion ? 0 : 333

    clip: true

    // `grow` runs from 0 to 1 from the press, on past the lift;
    // `fade` is the opacity, which is quick to arrive and slow to leave, so
    // what is seen is a circle opening and dissolving.
"""
assert body.lstrip().startswith("// `grow` runs from 0 to 1"), body[:120]
body = body.lstrip()
body = body[body.index("\n\n") + 2:]          # the two-line note is in HEAD now
write(S + "common/ripple.dil", HEAD + "\n" + body + "}\n", crlf)

# ---- each style's StateLayer: the veil and the ring stay, the ripple is a Ripple ------
USE = {
    "material": """    // The press: Material's ripple (common/ripple.dil).
    Ripple {
        anchors.fill: parent
        ink: layer.ink
        cornerRadius: layer.cornerRadius
        down: layer.pressed && layer.active
        pressX: layer.pressX
        pressY: layer.pressY
    }
""",
    "material2": """    // The press: Material's ripple (common/ripple.dil), in the style's ripple
    // colour, twice as strong on what is highlighted.
    Ripple {
        anchors.fill: parent
        ink: layer.tint
        cornerRadius: layer.cornerRadius
        down: layer.pressed && layer.active
        pressX: layer.pressX
        pressY: layer.pressY
        strength: Theme.pressedOpacity * layer.boost
    }
""",
    "materialyou": """    // The press: Material's ripple (common/ripple.dil), on the style's own
    // effects time.
    Ripple {
        anchors.fill: parent
        ink: layer.ink
        cornerRadius: layer.cornerRadius
        down: layer.pressed && layer.active
        pressX: layer.pressX
        pressY: layer.pressY
        arriveMs: Theme.motionDefaultEffects
        leaveMs: Theme.motionDefaultEffects
    }
""",
}
USE["materialp"] = USE["material2"]

for style, use in USE.items():
    p = S + style + "/state_layer.dil"
    text, crlf = read(p)
    at = text.index(MARK)
    tail = text[at:]
    # What the tail must be: the ripple alone (nothing a style added after it).
    for must in ("waveGrow", "fadeAnim", "arcBR"):
        assert must in tail, (style, must)
    head = text[:at].rstrip() + "\n\n"
    # The root's own clip was the ripple's: the Ripple clips itself now.
    n = len(re.findall(r"\n    clip: true\n", head))
    assert n == 1, (style, "clip lines", n)
    head = re.sub(r"\n    clip: true\n", "\n", head, 1)
    head = re.sub(r"\n\n\n+", "\n\n", head)
    write(p, head + use + "}\n", crlf)
    print("rewrote", p)
