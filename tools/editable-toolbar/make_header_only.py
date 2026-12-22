"""Turns dil/runtime/dil_toolbar.cpp into dil/runtime/dil_toolbar_impl.h:
Every definition inline, the file's private
helpers in namespace dil::toolbar_detail, so dil_toolbar.h can include it and
no runtime source list (CMake, the 77 test scripts) needs a new file.
Run once from the repo root; it deletes nothing (the .cpp is left for git rm).
"""
import re

SRC = "dil/runtime/dil_toolbar.cpp"
DST = "dil/runtime/dil_toolbar_impl.h"

s = open(SRC, encoding="utf-8").read()
s = s.replace('// EditableToolBar\'s runtime -- see dil_toolbar.h.\n\n#include "dil/runtime/dil_toolbar.h"\n',
              "#pragma once\n\n// EditableToolBar's runtime, inline: included by dil_toolbar.h only.\n")
s = s.replace("namespace dil {\n\nnamespace {\n", "namespace dil {\n\nnamespace toolbar_detail {\n", 1)
s = s.replace("} // namespace\n\n// ---- EditableToolBar.*",
              "} // namespace toolbar_detail\n\nusing namespace toolbar_detail;\n\n// ---- EditableToolBar.*", 1)

out = []
for line in s.split("\n"):
    # A definition starts at column 0 with a type or a qualified name.
    if (re.match(r"^[A-Za-z_][\w:<>,*& ~]*\(.*\)\s*(const\s*)?(\{.*\})?\s*$", line)
            and not line.startswith(("namespace", "using", "return", "DIL_PIECE_"))):
        line = "inline " + line
    if re.match(r"^\S.*[,(]\s*$", line) and not line.startswith(("namespace", "#", "//", "}", "inline ")):
        # A definition whose parameters run on (merge, deleted, ...).
        line = "inline " + line
    line = line.replace("    void toolbar_piece_##name(", "    inline void toolbar_piece_##name(")
    out.append(line)
open(DST, "w", encoding="utf-8", newline="\n").write("\n".join(out))
print("wrote", DST)
