#!/usr/bin/env python3
"""v8 stage 3: a local that hid reads(), and a loop variable used twice."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patch import edit

S = "dil/compiler/dil_sema.cpp"
text = open(S, encoding="utf-8", newline="").read()
a = text.index("    void states_pass(Component& c, Info& info)")
b = text.index("    // ---- AnchorChanges ----", a)
part = text[a:b]
part = part.replace("std::vector<Slot> reads;", "std::vector<Slot> ov_reads;")
part = part.replace("own_change(c, info, (int)mi, st, ch, reads);", "own_change(c, info, (int)mi, st, ch, ov_reads);")
part = part.replace("std::move(reads[i].", "std::move(ov_reads[i].")
text = text[:a] + part + text[b:]
open(S, "w", encoding="utf-8", newline="").write(text)
print("patched", S)

edit(S, '''            for (int k = 0; k < 7; ++k)
            {
                const Element* const t = set[k].target;''', '''            for (int edge = 0; edge < 7; ++edge)
            {
                const Element* const t = set[edge].target;''')
