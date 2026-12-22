#!/usr/bin/env python3
"""Generates dil/runtime/dil_unicode_tables.h from the Unicode 16.0 data in ucd/.

    python tests/text-strings/gen_unicode.py

Three things come out, each a sorted table dil_unicode.cpp binary-searches:

- case runs: the one-to-one upper, lower and fold mappings, folded into runs of
  (start, length, stride 1 or 2, delta) -- "every other code point maps to the
  next one" is one entry, not hundreds;
- the few full mappings that are not one to one (U+00DF -> "SS", ligatures,
  Armenian, Greek with ypogegrammeni...), from SpecialCasing.txt's
  unconditional lines;
- grapheme ranges: each code point's Grapheme_Cluster_Break, whether it is
  Extended_Pictographic, and its Indic_Conjunct_Break, packed in one byte.

Hangul syllables (U+AC00..U+D7A3) are not in the grapheme table: LV and LVT are
worked out arithmetically in the runtime.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
UCD = os.path.join(HERE, "ucd")
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(ROOT, "dil", "runtime", "dil_unicode_tables.h")


def lines(name):
    with open(os.path.join(UCD, name), encoding="utf-8") as f:
        for line in f:
            line = line.split("#", 1)[0].strip()
            if line:
                yield [x.strip() for x in line.split(";")]


def cp_range(s):
    if ".." in s:
        a, b = s.split("..")
        return int(a, 16), int(b, 16)
    return int(s, 16), int(s, 16)


# ---------------------------------------------------------------------------
# Case
# ---------------------------------------------------------------------------

simple_upper, simple_lower = {}, {}
first_of_range = None
for f in lines("UnicodeData.txt"):
    cp = int(f[0], 16)
    if f[12]:
        simple_upper[cp] = int(f[12], 16)
    if f[13]:
        simple_lower[cp] = int(f[13], 16)

full_upper, full_lower = {}, {}
for f in lines("SpecialCasing.txt"):
    # code; lower; title; upper; (condition;)
    if len(f) > 4 and f[4]:
        continue   # conditional (final sigma is done in code; locale ones are not done)
    cp = int(f[0], 16)
    lo = [int(x, 16) for x in f[1].split()]
    up = [int(x, 16) for x in f[3].split()]
    if lo != [cp]:
        full_lower[cp] = lo
    if up != [cp]:
        full_upper[cp] = up

fold = {}
for f in lines("CaseFolding.txt"):
    if f[1] in ("C", "S"):
        fold[int(f[0], 16)] = int(f[2], 16)


def one_to_one(simple, full):
    """The 1:1 part: simple mappings whose full mapping is not a sequence."""
    out = {}
    for cp, to in simple.items():
        f = full.get(cp)
        if f is not None and len(f) != 1:
            continue
        out[cp] = f[0] if f is not None else to
    for cp, f in full.items():
        if len(f) == 1:
            out[cp] = f[0]
    return out


def many(full):
    return {cp: seq for cp, seq in full.items() if len(seq) > 1}


def runs(mapping):
    items = sorted(mapping.items())
    out = []   # (start, length, stride, delta)
    i = 0
    while i < len(items):
        start, to = items[i]
        delta = to - start
        best = (1, 1)
        for stride in (1, 2):
            n = 1
            while (i + n < len(items) and items[i + n][0] == start + n * stride and
                   items[i + n][1] - items[i + n][0] == delta and n < 1023):
                n += 1
            if n > best[0]:
                best = (n, stride)
        n, stride = best
        out.append((start, n, stride, delta))
        i += n
    return out


def emit_runs(o, name, rs):
    o.append("static const CaseRun %s[%d] = {" % (name, len(rs)))
    row = []
    for start, n, stride, delta in rs:
        word = start | (n << 21) | ((1 if stride == 2 else 0) << 31)
        row.append("{0x%08Xu,%d}" % (word, delta))
        if len(row) == 6:
            o.append("    " + ", ".join(row) + ",")
            row = []
    if row:
        o.append("    " + ", ".join(row) + ",")
    o.append("};")


def emit_many(o, name, m):
    items = sorted(m.items())
    o.append("static const CaseMany %s[%d] = {" % (name, len(items)))
    for cp, seq in items:
        seq = seq + [0] * (3 - len(seq))
        o.append("    {0x%05X, {0x%05X, 0x%05X, 0x%05X}}," % (cp, seq[0], seq[1], seq[2]))
    o.append("};")


# ---------------------------------------------------------------------------
# Graphemes
# ---------------------------------------------------------------------------

GBP = {"CR": 1, "LF": 2, "Control": 3, "Extend": 4, "ZWJ": 5, "Regional_Indicator": 6,
       "Prepend": 7, "SpacingMark": 8, "L": 9, "V": 10, "T": 11, "LV": 12, "LVT": 13}
PICT = 16
INCB = {"Linker": 32, "Consonant": 64, "Extend": 96}

prop = {}


def set_bits(lo, hi, bits, mask):
    for c in range(lo, hi + 1):
        prop[c] = (prop.get(c, 0) & ~mask) | bits


for f in lines("GraphemeBreakProperty.txt"):
    lo, hi = cp_range(f[0])
    if f[1] in ("LV", "LVT"):
        continue   # Hangul syllables are arithmetic in the runtime
    set_bits(lo, hi, GBP[f[1]], 15)
for f in lines("emoji-data.txt"):
    if f[1] == "Extended_Pictographic":
        lo, hi = cp_range(f[0])
        set_bits(lo, hi, PICT, PICT)
for f in lines("DerivedCoreProperties.txt"):
    if len(f) >= 3 and f[1] == "InCB":
        lo, hi = cp_range(f[0])
        set_bits(lo, hi, INCB[f[2]], 96)

granges = []
for c in sorted(prop):
    v = prop[c]
    if v == 0:
        continue
    if granges and granges[-1][1] == c - 1 and granges[-1][2] == v:
        granges[-1][1] = c
    else:
        granges.append([c, c, v])


# ---------------------------------------------------------------------------
# Output
# ---------------------------------------------------------------------------

o = []
o.append("// Generated by tests/text-strings/gen_unicode.py from the Unicode 16.0 data in")
o.append("// tests/text-strings/ucd/. Do not edit: run the script again.")
o.append("//")
o.append("// Included by dil_unicode.cpp only.")
o.append("#pragma once")
o.append("")
o.append("namespace dil {")
o.append("namespace uni {")
o.append("namespace {")
o.append("")
o.append("// start (21 bits) | length (10 bits) << 21 | stride-is-2 << 31, and the delta")
o.append("struct CaseRun  { uint32_t word; int32_t delta; };")
o.append("struct CaseMany { uint32_t cp; uint32_t to[3]; };")
o.append("// lo, and hi (21 bits) | value << 21: Grapheme_Cluster_Break (low 4 bits),")
o.append("// Extended_Pictographic (16), Indic_Conjunct_Break (32 Linker, 64 Consonant, 96 Extend)")
o.append("struct GraphemeRange { uint32_t lo; uint32_t hi_value; };")
o.append("")
emit_runs(o, "kUpperRuns", runs(one_to_one(simple_upper, full_upper)))
o.append("")
emit_runs(o, "kLowerRuns", runs(one_to_one(simple_lower, full_lower)))
o.append("")
emit_runs(o, "kFoldRuns", runs(fold))
o.append("")
emit_many(o, "kUpperMany", many(full_upper))
o.append("")
emit_many(o, "kLowerMany", many(full_lower))
o.append("")
o.append("static const GraphemeRange kGrapheme[%d] = {" % len(granges))
row = []
for lo, hi, v in granges:
    row.append("{0x%05X,0x%08Xu}" % (lo, hi | (v << 21)))
    if len(row) == 6:
        o.append("    " + ", ".join(row) + ",")
        row = []
if row:
    o.append("    " + ", ".join(row) + ",")
o.append("};")
o.append("")
o.append("} // namespace")
o.append("} // namespace uni")
o.append("} // namespace dil")
o.append("")

with open(OUT, "w", encoding="utf-8", newline="\n") as f:
    f.write("\n".join(o))

up, lo_, fo = runs(one_to_one(simple_upper, full_upper)), runs(one_to_one(simple_lower, full_lower)), runs(fold)
size = (len(up) + len(lo_) + len(fo)) * 8 + (len(many(full_upper)) + len(many(full_lower))) * 16 + len(granges) * 8
print("upper runs %d, lower runs %d, fold runs %d, upper many %d, lower many %d, grapheme ranges %d; ~%d bytes"
      % (len(up), len(lo_), len(fo), len(many(full_upper)), len(many(full_lower)), len(granges), size))
print("wrote", OUT)
