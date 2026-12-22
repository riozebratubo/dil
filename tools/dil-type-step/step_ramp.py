"""Scale a DIL style's type ramp by 8/7 (body 14 -> 16), as done to Fluent on 2026-11-29.

Usage: python step_ramp.py <theme.dil> [<theme.dil> ...]

Rewrites `textSize(Nsp)` (and bare-number) values of the named font-size
properties: N*8/7 when that is whole (14 -> 16, 28 -> 32), else `N * 8 / 7`.
Prints each change; refuses a file where a property's value has another shape.
"""
import re
import sys

PROPS = ("fontSize", "smallFontSize", "largeFontSize", "labelFontSize", "titleFontSize",
         "headlineFontSize", "dialogTitleFontSize", "buttonFontSize")


def scaled(n: str, sp: bool) -> str:
    v = float(n) * 8 / 7
    unit = "sp" if sp else ""
    if abs(v - round(v)) < 1e-9:
        return f"{int(round(v))}{unit}"
    return f"{n}{unit} * 8 / 7"


def step(path: str) -> None:
    text = open(path, encoding="utf-8", newline="").read()
    pat = re.compile(r"(property real\s+(" + "|".join(PROPS) + r"):\s*)(textSize\((\d+)sp\)|(\d+))(?=\s*(//|\r?\n))")
    out, n = [], 0
    pos = 0
    for m in pat.finditer(text):
        if m.group(4):
            new = f"textSize({scaled(m.group(4), True)})"
        else:
            new = scaled(m.group(5), False)
        print(f"{path}: {m.group(2)}: {m.group(3)} -> {new}")
        out.append(text[pos:m.start(3)])
        out.append(new)
        pos = m.end(3)
        n += 1
    out.append(text[pos:])
    if n == 0:
        sys.exit(f"{path}: nothing to change")
    open(path, "w", encoding="utf-8", newline="").write("".join(out))


if __name__ == "__main__":
    for p in sys.argv[1:]:
        step(p)
