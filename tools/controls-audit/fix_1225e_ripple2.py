"""Controls review 2026-12-25e: a StateLayer still says how far its ripple has got
(`grow`, `fade`), now that the ripple is a Ripple inside it -- a probe reads
them (tests/regress/controls-1122b). In DIL and in rdil. Run once.
"""
import os
from edit_lib import sub, report

HERE = os.path.dirname(os.path.abspath(__file__))
DIL = os.path.normpath(os.path.join(HERE, "..", "..", "dil", "controls"))
RDIL = os.path.normpath(os.path.join(HERE, "..", "..", "..", "rdil", "controls"))

for root in (DIL, RDIL):
    for style in ("material", "material2", "materialyou"):
        p = os.path.join(root, style, "state_layer.dil")
        sub(p, "    Ripple {\n        anchors.fill: parent\n", "    Ripple {\n        id: ripple\n        anchors.fill: parent\n")
        raw = open(p, "rb").read().decode("utf-8").replace("\r\n", "\n")
        assert raw.rstrip().endswith("    }\n}"), p
        tail = ("    }\n"
                "    // How far the ripple of a rounded control has opened, and how strong it\n"
                "    // is now: the Ripple's own, read here as they were when the ripple was\n"
                "    // this layer's.\n"
                "    readonly property real grow: ripple.grow\n"
                "    readonly property real fade: ripple.fade\n"
                "}\n")
        head = raw.rstrip()[:-len("    }\n}")]
        crlf = b"\r\n" in open(p, "rb").read()
        text = head + tail
        if crlf:
            text = text.replace("\n", "\r\n")
        open(p, "wb").write(text.encode("utf-8"))
report()
