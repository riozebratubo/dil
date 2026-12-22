"""Writes tests/text-strings/case_expected.txt: every code point whose upper or
lower case differs from itself, as Python (Unicode 16.0, full mappings) has it.
strings_test.cpp compares dil::uni::upper/lower with it, one character at a
time (so the final sigma is not in play: a lone capital sigma is sigma).
"""
import os
import unicodedata

here = os.path.dirname(os.path.abspath(__file__))
assert unicodedata.unidata_version.startswith("16."), unicodedata.unidata_version
with open(os.path.join(here, "case_expected.txt"), "w", encoding="ascii", newline="\n") as f:
    n = 0
    for cp in range(0x110000):
        if 0xD800 <= cp <= 0xDFFF:
            continue
        ch = chr(cp)
        up, lo = ch.upper(), ch.lower()
        if up == ch and lo == ch:
            continue
        f.write("%X;%s;%s\n" % (cp, " ".join("%X" % ord(c) for c in up),
                               " ".join("%X" % ord(c) for c in lo)))
        n += 1
print("wrote", n, "code points")
