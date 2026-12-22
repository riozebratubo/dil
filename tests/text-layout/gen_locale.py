#!/usr/bin/env python3
"""Generates dil/runtime/locale/dil_loc_<tag>.cpp from Unicode CLDR (cldr-json).

One small C++ file per locale: separators, grouping, native digits, month and
weekday names, am/pm, date and time patterns, first day of the week, the
relative-time phrases ("in 3 days", "yesterday") and the cardinal plural rule
that picks among them. An app links only the ones its CMake `LOCALES` lists
(see dil_locale.h).

    python tests/text-layout/gen_locale.py            # all of LOCALES below
    python tests/text-layout/gen_locale.py de fr-CA   # just those

Every run also rewrites dil/runtime/locale/dil_date_relative_builtin.inc: the
relative-time phrases and plural rules of dil_date.cpp's six built-in languages
(en, pt, es, fr, de, it), which dil_date_relative.cpp includes.

The downloaded JSON is kept in tests/text-layout/cldr/ (a cache; re-run is offline
once it is filled). CLDR data is under the Unicode License (see
dil/runtime/locale/LICENSE-CLDR.txt).
"""
import json, os, re, sys, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
CACHE = os.path.join(HERE, "cldr")
OUT = os.path.normpath(os.path.join(HERE, "..", "..", "dil", "runtime", "locale"))
BASE = "https://raw.githubusercontent.com/unicode-org/cldr-json/main/cldr-json/"

LOCALES = [
    "ar", "ar-EG", "ar-SA", "bg", "bn", "ca", "cs", "da", "de", "de-AT", "de-CH", "el", "en", "en-AU", "en-GB", "en-IN",
    "es", "es-MX", "et", "fa", "fi", "fil", "fr", "fr-CA", "fr-CH", "he", "hi", "hr", "hu", "id", "it", "mr", "ne",
    "ja", "ko", "lt", "lv", "ms", "nb", "nl", "pl", "pt", "pt-PT", "ro", "ru", "sk", "sl", "sr", "sv",
    "sw", "ta", "te", "th", "tr", "uk", "ur", "vi", "zh", "zh-Hant",
]


def fetch(rel, name):
    path = os.path.join(CACHE, name)
    if not os.path.exists(path):
        os.makedirs(CACHE, exist_ok=True)
        print("fetch", rel)
        with urllib.request.urlopen(BASE + rel, timeout=60) as r:
            data = r.read()
        with open(path, "wb") as f:
            f.write(data)
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def cstr(s):
    out = []
    for ch in s:
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ord(ch) < 0x20:
            out.append("\\x%02x" % ord(ch))
        else:
            out.append(ch)
    # A hex escape would swallow a following hex digit; none is emitted past 0x20.
    return '"' + "".join(out) + '"'


def arr(items):
    return "{ " + ", ".join(cstr(i) for i in items) + " }"


# LDML date pattern -> DIL/the reference pattern (dddd d MMMM yyyy, h:mm AP, 'quoted').
def ldml_to_pattern(p):
    out = []
    i = 0
    while i < len(p):
        c = p[i]
        if c == "'":
            j = i + 1
            lit = ""
            if j < len(p) and p[j] == "'":
                out.append("''")
                i += 2
                continue
            while j < len(p):
                if p[j] == "'":
                    if j + 1 < len(p) and p[j + 1] == "'":
                        lit += "''"
                        j += 2
                        continue
                    break
                lit += p[j]
                j += 1
            out.append("'" + lit + "'")
            i = j + 1
            continue
        if not c.isalpha():
            out.append(c)
            i += 1
            continue
        n = 1
        while i + n < len(p) and p[i + n] == c:
            n += 1
        i += n
        if c == "y":
            out.append("yy" if n == 2 else "yyyy")
        elif c in "ML":
            out.append("M" * min(n, 4) if n < 5 else "MMMM")
        elif c == "E":
            out.append("dddd" if n == 4 else "ddd")
        elif c in "ce":
            out.append("dddd" if n >= 4 else "ddd" if n == 3 else "d")
        elif c == "d":
            out.append("d" * min(n, 2))
        elif c in "hK":
            out.append("h" * min(n, 2))
        elif c in "Hk":
            out.append("H" * min(n, 2))
        elif c == "m":
            out.append("m" * min(n, 2))
        elif c == "s":
            out.append("s" * min(n, 2))
        elif c in "aBb":
            out.append("AP")
        elif c in "GzZvVOxXgGQqwWUrDFuSAjJC":
            out.append("\x00")      # no equivalent: dropped, with a neighbouring blank
        else:
            out.append("\x00")
    s = "".join(out)
    # Drop the unsupported tokens and the separators left dangling around them.
    s = re.sub(r"\s*\x00\s*", " ", s).strip()
    s = re.sub(r"\s{2,}", " ", s)
    return s


def grouping(pattern):
    # "#,##0.###" / "#,##,##0.###" / "#0.###" (no grouping)
    body = pattern.split(";")[0].split(".")[0]
    parts = body.split(",")
    if len(parts) < 2:
        return 0, 0
    primary = len(parts[-1])
    secondary = len(parts[-2]) if len(parts) > 2 else primary
    return primary, secondary


def first_day(tag, week, subtags):
    parts = tag.split("-")
    region = None
    for p in parts[1:]:
        if len(p) == 2 and p.isupper():
            region = p
    if region is None:
        lk = subtags["supplemental"]["likelySubtags"].get(parts[0])
        if lk:
            region = lk.split("-")[-1]
    fd = week["supplemental"]["weekData"]["firstDay"]
    names = {"sun": 0, "mon": 1, "tue": 2, "wed": 3, "thu": 4, "fri": 5, "sat": 6}
    return names[fd.get(region, fd["001"])]



# Relative time: CLDR's dateFields, the long forms, in dil_date_relative.cpp's unit order.
REL_UNITS = ["second", "minute", "hour", "day", "week", "month", "year"]
PLURAL_CATS = ["zero", "one", "two", "few", "many", "other"]


def relative_tables(tag):
    f = fetch("cldr-dates-full/main/%s/dateFields.json" % tag, "dateFields-%s.json" % tag)
    fields = list(f["main"].values())[0]["dates"]["fields"]
    pats, words = [], []
    for u in REL_UNITS:
        d = fields[u]
        for way in ("future", "past"):
            rt = d.get("relativeTime-type-" + way, {})
            pats.append([rt.get("relativeTimePattern-count-" + c) for c in PLURAL_CATS])
        words.append([d.get("relative-type-%d" % k) for k in (-2, -1, 0, 1, 2)])
    return pats, words


def plural_rules(tag, plurals):
    table = plurals["supplemental"]["plurals-type-cardinal"]
    parts = tag.split("-")
    while parts and "-".join(parts) not in table:
        parts.pop()
    return table["-".join(parts)] if parts else table["en"]


def plural_cxx(rule):
    """A CLDR plural condition over a non-negative integer n, as a C++ expression;
    None when it can never hold. Integers have no fraction digits, so v, w, f, t,
    c and e are all 0, and a relation on one of them is decided here."""
    rule = rule.split("@")[0].strip()
    if not rule:
        return "true"

    def relation(r):
        m = re.match(r"^\s*([niVvwftce])\s*(?:%\s*(\d+))?\s*(!=|=)\s*(.*)$", r)
        if not m:
            raise ValueError("relation " + r)
        var, mod, op, rng = m.groups()
        items = [i.strip() for i in rng.split(",")]
        if var not in "ni":
            hit = any((int(i.split("..")[0]) <= 0 <= int(i.split("..")[1])) if ".." in i else int(i) == 0
                      for i in items)
            return hit if op == "=" else not hit
        x = "(n %% %s)" % mod if mod else "n"
        alts = []
        for i in items:
            if ".." in i:
                a, b = i.split("..")
                alts.append("(%s >= %s && %s <= %s)" % (x, a, x, b))
            else:
                alts.append("%s == %s" % (x, i))
        e = alts[0] if len(alts) == 1 else "(" + " || ".join(alts) + ")"
        return "!(" + e + ")" if op == "!=" else e

    ors = []
    for a in rule.split(" or "):
        terms = []
        dead = False
        for r in a.split(" and "):
            v = relation(r)
            if v is False:
                dead = True
            elif v is not True:
                terms.append(v)
        if dead:
            continue
        if not terms:
            return "true"
        ors.append(terms[0] if len(terms) == 1 else "(" + " && ".join(terms) + ")")
    return " || ".join(ors) if ors else None


def plural_function(name, rules):
    lines = ["int %s(int n)" % name, "{", "    (void)n;"]
    for i, c in enumerate(PLURAL_CATS[:-1]):
        r = rules.get("pluralRule-count-" + c)
        e = plural_cxx(r) if r else None
        if e:
            lines.append("    if (%s) return %d;" % (e, i))
    lines.append("    return 5;")
    lines.append("}")
    return lines


def relative_cxx(ident, tag, plurals):
    pats, words = relative_tables(tag)
    out = ["const char* const kRelative_%s[%d] = {" % (ident, len(REL_UNITS) * 2 * 6)]
    for k, row in enumerate(pats):
        out.append("    %s // %s %s" % (", ".join(cstr(i) if i is not None else "nullptr" for i in row) + ",",
                                         REL_UNITS[k // 2], "future" if k % 2 == 0 else "past"))
    out.append("};")
    out.append("const char* const kRelativeWords_%s[%d] = {" % (ident, len(REL_UNITS) * 5))
    for k, row in enumerate(words):
        out.append("    %s // %s -2..2" % (", ".join(cstr(i) if i is not None else "nullptr" for i in row) + ",",
                                          REL_UNITS[k]))
    out.append("};")
    out += plural_function("plural_%s" % ident, plural_rules(tag, plurals))
    return out


def gen(tag, week, subtags, numsys, plurals):
    ident = re.sub(r"[^A-Za-z0-9]", "_", tag)
    n = fetch("cldr-numbers-full/main/%s/numbers.json" % tag, "numbers-%s.json" % tag)
    g = fetch("cldr-dates-full/main/%s/ca-gregorian.json" % tag, "gregorian-%s.json" % tag)
    nn = list(n["main"].values())[0]["numbers"]
    ns = nn["defaultNumberingSystem"]
    sym = nn["symbols-numberSystem-" + ns]
    pat = nn["decimalFormats-numberSystem-" + ns]["standard"]
    primary, secondary = grouping(pat)
    min_grp = int(nn.get("minimumGroupingDigits", "1"))
    digits = numsys["supplemental"]["numberingSystems"][ns].get("_digits")
    latin = ns == "latn"
    cal = list(g["main"].values())[0]["dates"]["calendars"]["gregorian"]

    def names(kind, ctx, width, count, keys):
        d = cal[kind][ctx][width]
        return [d[str(k)] for k in keys]

    mk = range(1, 13)
    dk = ["sun", "mon", "tue", "wed", "thu", "fri", "sat"]
    months_wide = names("months", "format", "wide", 12, mk)
    months_wide_sa = names("months", "stand-alone", "wide", 12, mk)
    months_abbr_f = names("months", "format", "abbreviated", 12, mk)
    months_abbr_sa = names("months", "stand-alone", "abbreviated", 12, mk)
    months_narrow = names("months", "stand-alone", "narrow", 12, mk)
    days_wide = names("days", "format", "wide", 7, dk)
    days_abbr = names("days", "format", "abbreviated", 7, dk)
    days_narrow = names("days", "stand-alone", "narrow", 7, dk)
    dp = cal["dayPeriods"]["format"]["abbreviated"]
    am, pm = dp["am"], dp["pm"]

    df = cal["dateFormats"]
    tf = cal["timeFormats"]
    avail = cal["dateTimeFormats"]["availableFormats"]
    t_short = tf["short"]
    h24_default = "H" in re.sub(r"'[^']*'", "", t_short)
    hm = avail.get("hm", "h:mm a")
    Hm = avail.get("Hm", "HH:mm")
    hms = avail.get("hms", "h:mm:ss a")
    Hms = avail.get("Hms", "HH:mm:ss")

    fd = first_day(tag, week, subtags)
    lines = []
    w = lines.append
    w("// Generated by tests/text-layout/gen_locale.py from Unicode CLDR (cldr-json). Do not edit.")
    w("// Locale: %s. See dil/runtime/dil_locale.h." % tag)
    w("")
    w('#include "dil/runtime/dil_locale.h"')
    w("")
    w("namespace {")
    w("")
    for l in relative_cxx(ident, tag, plurals):
        w(l)
    w("")
    w("const dil::locale::Data kData = {")
    w("    %s," % cstr(tag))
    w("    %s, %s, %s, %s," % (cstr(sym["decimal"]), cstr(sym["group"]), cstr(sym["minusSign"]),
                             cstr(sym["percentSign"])))
    if latin or not digits:
        w("    { nullptr },")
    else:
        w("    { %s }," % ", ".join(cstr(d) for d in digits))
    w("    %d, %d, %d," % (primary, secondary, min_grp))
    w("    %s," % arr(months_wide))
    w("    %s," % arr(months_wide_sa))
    w("    %s," % arr(months_abbr_f))
    w("    %s," % arr(months_abbr_sa))
    w("    %s," % arr(months_narrow))
    w("    %s," % arr(days_wide))
    w("    %s," % arr(days_abbr))
    w("    %s," % arr(days_narrow))
    w("    %s, %s," % (cstr(am), cstr(pm)))
    w("    %s," % cstr(ldml_to_pattern(df["full"])))
    w("    %s," % cstr(ldml_to_pattern(df["short"])))
    w("    %s, %s, %s, %s," % (cstr(ldml_to_pattern(Hm)), cstr(ldml_to_pattern(hm)), cstr(ldml_to_pattern(Hms)),
                              cstr(ldml_to_pattern(hms))))
    w("    %s," % ("true" if h24_default else "false"))
    w("    %d," % fd)
    w("    kRelative_%s, kRelativeWords_%s, &plural_%s," % (ident, ident, ident))
    w("};")
    w("")
    w("struct Register")
    w("{")
    w("    Register() { dil::locale::register_locale(&kData); }")
    w("};")
    w("Register g_register;")
    w("")
    w("} // namespace")
    w("")
    path = os.path.join(OUT, "dil_loc_%s.cpp" % ident)
    os.makedirs(OUT, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
    return ident


def builtin(plurals):
    """dil_date.cpp's six languages' relative time, for dil_date_relative.cpp."""
    lines = ["// Generated by tests/text-layout/gen_locale.py from Unicode CLDR (cldr-json). Do not edit.",
             "// The relative-time phrases and plural rules of dil_date.cpp's six built-in languages,",
             "// included by dil/runtime/dil_date_relative.cpp.", ""]
    rows = []
    for tag in ["en", "pt", "es", "fr", "de", "it"]:
        lines += relative_cxx(tag, tag, plurals)
        lines.append("")
        n = fetch("cldr-numbers-full/main/%s/numbers.json" % tag, "numbers-%s.json" % tag)
        nn = list(n["main"].values())[0]["numbers"]
        group = nn["symbols-numberSystem-" + nn["defaultNumberingSystem"]]["group"]
        min_grp = int(nn.get("minimumGroupingDigits", "1"))
        rows.append('    { "%s", kRelative_%s, kRelativeWords_%s, &plural_%s, %s, %d },' %
                    (tag, tag, tag, tag, cstr(group), min_grp))
    lines.append("const BuiltinRelative kBuiltinRelative[] = {")
    lines += rows
    lines.append("};")
    path = os.path.join(OUT, "dil_date_relative_builtin.inc")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def main():
    tags = sys.argv[1:] or LOCALES
    week = fetch("cldr-core/supplemental/weekData.json", "weekData.json")
    subtags = fetch("cldr-core/supplemental/likelySubtags.json", "likelySubtags.json")
    numsys = fetch("cldr-core/supplemental/numberingSystems.json", "numberingSystems.json")
    plurals = fetch("cldr-core/supplemental/plurals.json", "plurals.json")
    done = []
    for t in tags:
        done.append(gen(t, week, subtags, numsys, plurals))
        print("ok", t)
    builtin(plurals)
    # The index CMake reads: which locales exist.
    idx = os.path.join(OUT, "locales.txt")
    have = sorted(f[8:-4] for f in os.listdir(OUT) if f.startswith("dil_loc_") and f.endswith(".cpp"))
    with open(idx, "w", newline="\n") as f:
        f.write("\n".join(have) + "\n")


if __name__ == "__main__":
    main()
