#!/usr/bin/env python3
"""Generates dil/runtime/dil_regex_props_tables.h: the Unicode 16.0 property sets a
regular expression's \\p{...} names, from the data in ucd/.

    python tests/text-strings/gen_regex_props.py

What JavaScript's \\p{...} takes, and nothing more (ECMA-262, "Property names and
values"):

- General_Category (gc): every value under every alias, the groups (L, LC, M, N,
  P, S, Z, C) as unions of the two-letter ones;
- Script (sc) and Script_Extensions (scx): every value under every alias;
- the binary properties ECMA-262 lists, under their long and short names.

Each set is its code point ranges as a byte stream -- per range, the gap from the
end of the one before and the length less one, each a little-endian base-128
varint -- in one array, so the whole table is a few tens of KB and is only
linked by dilc and by an app that says REGEX_UNICODE.
"""
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
UCD = os.path.join(HERE, "ucd")
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(ROOT, "dil", "runtime", "dil_regex_props_tables.h")
MAXCP = 0x10FFFF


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
    v = int(s, 16)
    return v, v


def normalize(ranges):
    ranges = sorted(ranges)
    out = []
    for lo, hi in ranges:
        if out and lo <= out[-1][1] + 1:
            if hi > out[-1][1]:
                out[-1] = (out[-1][0], hi)
        else:
            out.append((lo, hi))
    return out


def complement(ranges):
    out, nxt = [], 0
    for lo, hi in normalize(ranges):
        if lo > nxt:
            out.append((nxt, lo - 1))
        nxt = hi + 1
    if nxt <= MAXCP:
        out.append((nxt, MAXCP))
    return out


def subtract(a, b):
    return normalize(intersect(a, complement(b)))


def intersect(a, b):
    a, b = normalize(a), normalize(b)
    out, i, j = [], 0, 0
    while i < len(a) and j < len(b):
        lo, hi = max(a[i][0], b[j][0]), min(a[i][1], b[j][1])
        if lo <= hi:
            out.append((lo, hi))
        if a[i][1] < b[j][1]:
            i += 1
        else:
            j += 1
    return out


# ---- the data ---------------------------------------------------------------

def general_category():
    """Two-letter category -> ranges, Cn being whatever UnicodeData leaves out."""
    cats = {}
    for f in lines("DerivedGeneralCategory.txt"):
        cats.setdefault(f[1], []).append(cp_range(f[0]))
    return {k: normalize(v) for k, v in cats.items()}


def binary_file(name, into):
    for f in lines(name):
        into.setdefault(f[1], []).append(cp_range(f[0]))


def scripts():
    sc = {}
    for f in lines("Scripts.txt"):
        sc.setdefault(f[1], []).append(cp_range(f[0]))
    return {k: normalize(v) for k, v in sc.items()}


def aliases():
    """('gc'|'sc', long name) -> every alias; and binary long name -> aliases."""
    vals = {}
    for f in lines("PropertyValueAliases.txt"):
        if f[0] in ("gc", "sc"):
            names = [n for n in f[1:] if n]
            vals[(f[0], names[1])] = names
    props = {}
    for f in lines("PropertyAliases.txt"):
        names = [n for n in f if n]
        props[names[1]] = names
    return vals, props


BINARY = [
    "ASCII", "ASCII_Hex_Digit", "Alphabetic", "Any", "Assigned", "Bidi_Control",
    "Bidi_Mirrored", "Case_Ignorable", "Cased", "Changes_When_Casefolded",
    "Changes_When_Casemapped", "Changes_When_Lowercased", "Changes_When_NFKC_Casefolded",
    "Changes_When_Titlecased", "Changes_When_Uppercased", "Dash",
    "Default_Ignorable_Code_Point", "Deprecated", "Diacritic", "Emoji", "Emoji_Component",
    "Emoji_Modifier", "Emoji_Modifier_Base", "Emoji_Presentation", "Extended_Pictographic",
    "Extender", "Grapheme_Base", "Grapheme_Extend", "Hex_Digit", "IDS_Binary_Operator",
    "IDS_Trinary_Operator", "ID_Continue", "ID_Start", "Ideographic", "Join_Control",
    "Logical_Order_Exception", "Lowercase", "Math", "Noncharacter_Code_Point",
    "Pattern_Syntax", "Pattern_White_Space", "Quotation_Mark", "Radical",
    "Regional_Indicator", "Sentence_Terminal", "Soft_Dotted", "Terminal_Punctuation",
    "Unified_Ideograph", "Uppercase", "Variation_Selector", "White_Space", "XID_Continue",
    "XID_Start",
]

GROUPS = {
    "L": ["Lu", "Ll", "Lt", "Lm", "Lo"], "LC": ["Lu", "Ll", "Lt"],
    "M": ["Mn", "Mc", "Me"], "N": ["Nd", "Nl", "No"],
    "P": ["Pc", "Pd", "Ps", "Pe", "Pi", "Pf", "Po"], "S": ["Sm", "Sc", "Sk", "So"],
    "Z": ["Zs", "Zl", "Zp"], "C": ["Cc", "Cf", "Cs", "Co", "Cn"],
}


def main():
    gc = general_category()
    base = sorted(gc.keys())
    assert len(base) == 30, base

    sc = scripts()
    val_alias, prop_alias = aliases()

    # Script_Extensions: a code point ScriptExtensions.txt does not list has its
    # Script as its only one.
    listed = []
    scx_extra = {}
    short_to_long = {}
    for (kind, long), names in val_alias.items():
        if kind == "sc":
            short_to_long[names[0]] = long
    for f in lines("ScriptExtensions.txt"):
        r = cp_range(f[0])
        listed.append(r)
        for s in f[1].split():
            scx_extra.setdefault(short_to_long[s], []).append(r)
    scx = {}
    for name, ranges in sc.items():
        scx[name] = normalize(subtract(ranges, listed) + scx_extra.get(name, []))
    for name, ranges in scx_extra.items():
        if name not in scx:
            scx[name] = normalize(ranges)

    binary = {}
    for name in ("PropList.txt", "DerivedCoreProperties.txt", "DerivedBinaryProperties.txt",
                 "DerivedNormalizationProps.txt", "emoji-data.txt"):
        binary_file(name, binary)
    binary["ASCII"] = [(0, 0x7F)]
    binary["Any"] = [(0, MAXCP)]
    binary["Assigned"] = complement(gc["Cn"])
    for name in BINARY:
        assert name in binary, name
        binary[name] = normalize(binary[name])

    # ---- the sets, written once each -------------------------------------
    sets = []          # list of range lists
    def add(ranges):
        sets.append(ranges)
        return len(sets) - 1

    gc_set = {k: add(gc[k]) for k in base}
    sc_set = {k: add(v) for k, v in sorted(sc.items())}
    scx_set = {k: add(v) for k, v in sorted(scx.items())}
    bin_set = {k: add(binary[k]) for k in BINARY}

    data = bytearray()
    offsets = []
    def varint(v):
        while True:
            b = v & 0x7F
            v >>= 7
            if v:
                data.append(b | 0x80)
            else:
                data.append(b)
                return
    for ranges in sets:
        offsets.append((len(data), len(ranges)))
        prev = -1
        for lo, hi in ranges:
            varint(lo - prev - 1)
            varint(hi - lo)
            prev = hi

    # ---- the names -------------------------------------------------------
    # gc: every alias of a value, with the mask of two-letter categories it is.
    gc_names = {}
    for (kind, long), names in val_alias.items():
        if kind != "gc":
            continue
        short = names[0]
        members = GROUPS.get(short, [short])
        mask = 0
        for m in members:
            mask |= 1 << base.index(m)
        for n in names:
            gc_names[n] = mask
    sc_names = {}
    for (kind, long), names in val_alias.items():
        if kind != "sc" or long not in sc_set and long not in scx_set:
            continue
        for n in names:
            sc_names[n] = long
    bin_names = {}
    for name in BINARY:
        for n in prop_alias.get(name, [name]):
            bin_names[n] = name
        bin_names[name] = name

    o = []
    o.append("// Generated by tests/text-strings/gen_regex_props.py from Unicode 16.0's UCD.")
    o.append("// Do not edit. The property sets a regular expression's \\p{...} names;")
    o.append("// see dil_regex_props.cpp.")
    o.append("#pragma once")
    o.append("")
    o.append("#include <stdint.h>")
    o.append("")
    o.append("namespace dil {")
    o.append("namespace re {")
    o.append("namespace props {")
    o.append("")
    o.append(f"// {len(sets)} sets, {len(data)} bytes: per range the gap from the one before")
    o.append("// and its length less one, as little-endian base-128 varints.")
    o.append("static const uint8_t kData[] = {")
    for i in range(0, len(data), 24):
        o.append("    " + ", ".join(str(b) for b in data[i:i + 24]) + ",")
    o.append("};")
    o.append("")
    o.append("struct Set { uint32_t offset; uint32_t count; };")
    o.append("static const Set kSets[] = {")
    for off, cnt in offsets:
        o.append(f"    {{ {off}u, {cnt}u }},")
    o.append("};")
    o.append("")
    o.append("// The two-letter General_Category sets, in this order: bit i of a gc name's")
    o.append("// mask is kGcSet[i].")
    o.append("static const uint16_t kGcSet[] = { " + ", ".join(str(gc_set[k]) for k in base) + " };")
    o.append("")
    o.append("struct GcName { const char* name; uint32_t mask; };")
    o.append("static const GcName kGcNames[] = {")
    for n in sorted(gc_names):
        o.append(f'    {{ "{n}", 0x{gc_names[n]:08X}u }},')
    o.append("};")
    o.append("")
    o.append("// A Script value under any alias: its Script set and its Script_Extensions set")
    o.append("// (0xFFFF where it has none).")
    o.append("struct ScName { const char* name; uint16_t sc; uint16_t scx; };")
    o.append("static const ScName kScNames[] = {")
    for n in sorted(sc_names):
        long = sc_names[n]
        o.append(f'    {{ "{n}", {sc_set.get(long, 0xFFFF)}, {scx_set.get(long, 0xFFFF)} }},')
    o.append("};")
    o.append("")
    o.append("struct BinName { const char* name; uint16_t set; };")
    o.append("static const BinName kBinNames[] = {")
    for n in sorted(bin_names):
        o.append(f'    {{ "{n}", {bin_set[bin_names[n]]} }},')
    o.append("};")
    o.append("")
    o.append("} // namespace props")
    o.append("} // namespace re")
    o.append("} // namespace dil")
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(o) + "\n")
    print(f"{OUT}: {len(sets)} sets, {len(data)} bytes of ranges, "
          f"{len(gc_names)} gc names, {len(sc_names)} script names, {len(bin_names)} binary names")


if __name__ == "__main__":
    main()
