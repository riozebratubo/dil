"""Rename parameters and locals that hide a class member (MSVC C4458).

Each entry is (file, line, {old: new}). The rename covers the declaration on
that line and what follows it in its scope: the function body when the line is
a signature, else the rest of the enclosing block. Member accesses (a.x, a->x,
A::x) and text in strings and comments are left. A new name already in use in
that scope stops the run. Run once, from the repository root.
"""
import pathlib
import re
import sys

TOKEN = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|[A-Za-z_]\w*|.', re.S)

SITES = [
    ("dil/runtime/dil_canvas.cpp", 1559, {"frame": "in_frame"}),
    ("dil/runtime/dil_canvas.cpp", 1957, {"layer": "layer_id"}),
    ("dil/runtime/dil_canvas.cpp", 1982, {"clip": "clip_id"}),
    ("dil/runtime/dil_canvas.cpp", 2119, {"x": "left", "y": "top"}),
    ("dil/runtime/dil_canvas.cpp", 2210, {"x": "sx", "y": "sy"}),
    ("dil/runtime/dil_document_page.cpp", 164, {"scale": "px_scale"}),
    ("dil/runtime/dil_document_page.cpp", 229, {"x": "at_x", "y": "at_y"}),
    ("dil/runtime/dil_document_page.cpp", 240, {"x": "at_x", "y": "at_y"}),
    ("dil/runtime/dil_document_page.cpp", 271, {"scale": "px_scale"}),
    ("dil/runtime/dil_document_page.cpp", 300, {"scale": "px_scale"}),
    ("dil/runtime/dil_fontelems.cpp", 92, {"scale": "px_scale"}),
    ("dil/runtime/dil_image.cpp", 1878, {"x": "dx"}),
    ("dil/runtime/dil_image.cpp", 1886, {"y": "dy"}),
    ("dil/runtime/dil_item.cpp", 194, {"x": "it"}),
    ("dil/runtime/dil_item.cpp", 843, {"scale": "px_scale"}),
    ("dil/runtime/dil_shape.cpp", 142, {"scale": "px_scale"}),
    ("dil/runtime/dil_shape.cpp", 197, {"scale": "px_scale"}),
    ("dil/runtime/dil_shape.cpp", 219, {"scale": "px_scale"}),
    ("dil/runtime/dil_table.cpp", 1411, {"x": "rc"}),
    ("dil/runtime/dil_table.cpp", 1435, {"x": "rc"}),
    ("dil/runtime/dil_textinput.cpp", 1207, {"x": "text_x"}),
    ("dil/runtime/dil_textinput.cpp", 2509, {"y": "text_y"}),
    ("dil/runtime/dil_textinput.cpp", 2764, {"y": "line_y"}),
    ("dil/runtime/dil_textinput.cpp", 2769, {"y": "line_y"}),
]


def is_word(t):
    return t[0].isalpha() or t[0] == "_"


def scope(tokens, first):
    """Indices [first, end) the declaration starting at token `first` covers."""
    parens = braces = 0
    signature = False
    i = first
    # A signature, a lambda or a for: the line opens a body after its ')'.
    while i < len(tokens):
        t = tokens[i]
        if t == "(":
            parens += 1
        elif t == ")":
            parens -= 1
            if parens <= 0:
                signature = True
        elif t == "{" and parens <= 0:
            break
        elif t == ";" and parens == 0:
            signature = False
            break
        i += 1
    if signature and tokens[i] == "{":
        while i < len(tokens):
            braces += {"{": 1, "}": -1}.get(tokens[i], 0)
            i += 1
            if braces == 0:
                return i
    depth = 0
    for i in range(first, len(tokens)):
        depth += {"{": 1, "}": -1}.get(tokens[i], 0)
        if depth < 0:
            return i
    return len(tokens)


def main():
    by_file = {}
    for path, line, names in SITES:
        by_file.setdefault(path, []).append((line, names))
    for path, sites in by_file.items():
        p = pathlib.Path(path)
        text = p.read_bytes().decode("utf-8")
        tokens = TOKEN.findall(text)
        line_at, line = [], 1
        for t in tokens:
            line_at.append(line)
            line += t.count("\n")
        for number, names in sorted(sites):
            first = next(i for i in range(len(tokens))
                         if line_at[i] == number and not tokens[i].isspace())
            end = scope(tokens, first)

            def member(i):
                j = i - 1
                while j >= 0 and tokens[j].isspace():
                    j -= 1
                return tokens[j] == "." or (tokens[j] == ">" and tokens[j - 1] == "-") \
                    or (tokens[j] == ":" and tokens[j - 1] == ":")

            for old, new in names.items():
                if any(tokens[i] == new and not member(i) for i in range(first, end)):
                    sys.exit(f"{path}:{number}: '{new}' is already used in the scope")
                count = 0
                for i in range(first, end):
                    if tokens[i] == old and not member(i):
                        tokens[i] = new
                        count += 1
                print(f"{path}:{number}: {old} -> {new} x{count} (to line {line_at[end - 1]})")
        p.write_bytes("".join(tokens).encode("utf-8"))


main()
