#!/usr/bin/env python3
"""v8 stage 1, demo: the page's pulse is `beat` and its badge `beatBadge`; the
screen already has a `pulse` and a `badge`."""
import re
D = "ui/main_screen.dil"
s = open(D, encoding="utf-8", newline="").read()
start = s.index("        // v8: animation elements. None of them is an item")
end = s.index('    Text {\n        text: "{root.summary()}')
page = s[start:end]
page = re.sub(r"\bpulse\b(?!s)", "beat", page)
page = page.replace("id: badge", "id: beatBadge").replace("target: badge", "target: beatBadge")
s = s[:start] + page + s[end:]
open(D, "w", encoding="utf-8", newline="").write(s)
print("patched", D)
