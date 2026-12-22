#!/usr/bin/env python3
"""DIL's collation tables, from Unicode CLDR.

    python tests/text-layout/gen_collate.py            # the root, and every locale in LOCALES below
    python tests/text-layout/gen_collate.py sv de      # the root and just those

Writes
  dil/runtime/dil_collate_root.cpp      the root collation (CLDR's allkeys_CLDR.txt), trimmed
                                         to the scripts below; every other character sorts after
                                         them by code point (UCA's implicit weights)
  dil/runtime/locale/dil_coll_<tag>.cpp a locale's tailoring: CLDR's "standard" rules turned
                                         into weights against the root. Only for a locale whose
                                         rules change anything; registers itself before main(),
                                         as the locale tables do.

The inputs are cached in tests/text-layout/collation/ (allkeys_CLDR.txt and <lang>.xml from the
CLDR repository). CLDR data is under the Unicode License (dil/runtime/locale/LICENSE-CLDR.txt).

Weights at run time are the root's scaled up -- primary * 256, secondary * 16, tertiary * 8 --
so a tailoring can put a letter between two root weights ("&n < n-tilde") without renumbering
the root. See dil/runtime/dil_collate.h.
"""
import os
import re
import sys
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
CACHE = os.path.join(HERE, 'collation')
ROOT_OUT = os.path.normpath(os.path.join(HERE, '..', '..', 'dil', 'runtime', 'dil_collate_root.cpp'))
LOC_OUT = os.path.normpath(os.path.join(HERE, '..', '..', 'dil', 'runtime', 'locale'))
CLDR = 'https://raw.githubusercontent.com/unicode-org/cldr/main/common/'

# The locales DIL ships number/date tables for (gen_locale.py's list), by language.
LOCALES = [
    'ar', 'bg', 'bn', 'ca', 'cs', 'da', 'de', 'el', 'en', 'es', 'et', 'fa', 'fi', 'fil', 'fr', 'he', 'hi',
    'hr', 'hu', 'id', 'it', 'ja', 'ko', 'lt', 'lv', 'mr', 'ms', 'nb', 'ne', 'nl', 'pl', 'pt', 'ro', 'ru',
    'sk', 'sl', 'sr', 'sv', 'sw', 'ta', 'te', 'th', 'tr', 'uk', 'ur', 'vi', 'zh',
]

# The scripts the root table carries with their full weights (the user's pick: "trimmed to the
# scripts in use"). Anything else -- CJK, kana, Hangul, Thai, the other Indic scripts -- is ordered
# by code point after them, through UCA's implicit weights.
RANGES = [
    (0x0000, 0x024F),   # ASCII, Latin-1, Latin Extended-A/B
    (0x0250, 0x02FF),   # IPA, spacing modifiers
    (0x0300, 0x036F),   # combining diacritics
    (0x0370, 0x03FF),   # Greek
    (0x0400, 0x052F),   # Cyrillic and its supplement
    (0x0590, 0x05FF),   # Hebrew
    (0x0600, 0x06FF),   # Arabic
    (0x0750, 0x077F),   # Arabic Supplement
    (0x08A0, 0x08FF),   # Arabic Extended-A
    (0x0900, 0x097F),   # Devanagari
    (0x1AB0, 0x1AFF),   # combining diacritics extended
    (0x1C80, 0x1C8F),   # Cyrillic Extended-C
    (0x1D00, 0x1DFF),   # phonetic extensions, combining supplement
    (0x1E00, 0x1FFF),   # Latin Extended Additional, Greek Extended
    (0x2000, 0x206F),   # general punctuation
    (0x2070, 0x209F),   # super- and subscripts
    (0x20A0, 0x20CF),   # currency
    (0x20D0, 0x20FF),   # combining marks for symbols
    (0x2100, 0x218F),   # letterlike, number forms
    (0x2190, 0x21FF),   # arrows
    (0x2200, 0x22FF),   # mathematical operators
    (0x2C60, 0x2C7F),   # Latin Extended-C
    (0x2DE0, 0x2DFF),   # Cyrillic Extended-A
    (0xA640, 0xA69F),   # Cyrillic Extended-B
    (0xA720, 0xA7FF),   # Latin Extended-D
    (0xA8E0, 0xA8FF),   # Devanagari Extended
    (0xAB30, 0xAB6F),   # Latin Extended-E
    (0xFB00, 0xFB4F),   # ligatures, Hebrew presentation forms
    (0xFB50, 0xFDFF),   # Arabic presentation forms A
    (0xFE70, 0xFEFF),   # Arabic presentation forms B
    (0xFF00, 0xFFEF),   # half- and full-width forms
]


def in_ranges(cp):
    for a, b in RANGES:
        if a <= cp <= b:
            return True
    return False


def fetch(rel, name):
    path = os.path.join(CACHE, name)
    if not os.path.exists(path):
        os.makedirs(CACHE, exist_ok=True)
        try:
            with urllib.request.urlopen(CLDR + rel, timeout=60) as r:
                data = r.read()
        except Exception:
            return None
        with open(path, 'wb') as f:
            f.write(data)
    with open(path, encoding='utf-8') as f:
        return f.read()


# ---------------------------------------------------------------------------
# The root
# ---------------------------------------------------------------------------

def load_root():
    text = fetch('uca/allkeys_CLDR.txt', 'allkeys_CLDR.txt')
    table = {}
    for line in text.splitlines():
        if not line or line[0] in '#@':
            continue
        a, b = line.split(';', 1)
        cps = tuple(int(x, 16) for x in a.split())
        ces = [(int(p, 16), int(s, 16), int(t, 16))
               for _, p, s, t in re.findall(r'\[([.*])([0-9A-F]+)\.([0-9A-F]+)\.([0-9A-F]+)\]', b)]
        table[cps] = ces
    return table


def implicit(cp):
    """UCA's implicit weights for a character the table does not list."""
    if 0x4E00 <= cp <= 0x9FFF or 0xF900 <= cp <= 0xFAFF:
        base = 0xFB40
    elif 0x3400 <= cp <= 0x4DBF or 0x20000 <= cp <= 0x2FFFF or 0x30000 <= cp <= 0x3FFFF:
        base = 0xFB80
    else:
        base = 0xFBC0
    return [(base + (cp >> 15), 0x20, 0x02), ((cp & 0x7FFF) | 0x8000, 0, 0)]


def scale(ce):
    p, s, t = ce
    return (p << 8, s << 4, t << 3)


class Weigher:
    """CEs of a string by the longest match, over the root and what a tailoring added."""

    def __init__(self, root):
        self.root = root
        self.extra = {}          # tuple(cps) -> list of scaled CEs
        self.maxlen = max(len(k) for k in root)

    def ces(self, cps):
        out = []
        i = 0
        while i < len(cps):
            hit = None
            for n in range(min(self.maxlen, len(cps) - i), 0, -1):
                key = tuple(cps[i:i + n])
                if key in self.extra:
                    hit = (n, list(self.extra[key]))
                    break
                if key in self.root:
                    hit = (n, [scale(c) for c in self.root[key]])
                    break
            if not hit:
                hit = (1, [scale(c) for c in implicit(cps[i])])
            out += hit[1]
            i += hit[0]
        return out


def emit_root(root):
    singles = sorted(k[0] for k in root if len(k) == 1 and in_ranges(k[0]))
    contr = sorted((k for k in root if len(k) > 1 and all(in_ranges(c) for c in k)),
                   key=lambda k: (k[0], -len(k), k))
    starts = {k[0] for k in contr}
    ces = []
    info = []

    def pack(c):
        p, s, t = c
        return (p << 14) | (s << 5) | t

    for cp in singles:
        cl = root[(cp,)]
        flag = (1 << 30) if cp in starts else 0
        if len(cl) == 1:
            info.append((1 << 31) | flag | pack(cl[0]))     # the one CE, inline
        else:
            info.append(flag | (len(ces) << 8) | len(cl))
            ces += cl
    # A contraction whose first character has no single entry still needs one, flagged.
    missing = sorted(starts - set(singles))
    if missing:
        raise SystemExit('contraction starts without a single entry: %s' % missing[:5])
    cinfo = []
    cseq = []
    for k in contr:
        cl = root[k]
        if len(k) > 4:
            raise SystemExit('contraction longer than 4: %s' % (k,))
        cinfo.append((k, len(ces), len(cl)))
        ces += cl
    for p, s, t in ces:
        assert p < 0x10000 and s < 0x200 and t < 0x20

    def u32(vals, per=8):
        rows = []
        for i in range(0, len(vals), per):
            rows.append('    ' + ', '.join('0x%x' % v for v in vals[i:i + per]) + ',')
        return '\n'.join(rows)

    packed = [pack(c) for c in ces]
    contr_rows = []
    for k, start, n in cinfo:
        kk = list(k) + [0] * (4 - len(k))
        contr_rows.append('    { { 0x%x, 0x%x, 0x%x, 0x%x }, %d, %d, %d },' % (kk[0], kk[1], kk[2], kk[3], len(k), start, n))
    src = f'''// Generated by tests/text-layout/gen_collate.py from Unicode CLDR's allkeys_CLDR.txt
// (the CLDR root collation). Do not edit. Unicode License: see
// dil/runtime/locale/LICENSE-CLDR.txt.
//
// {len(singles)} characters, {len(cinfo)} contractions, {len(ces)} collation elements, for
// the scripts gen_collate.py's RANGES lists; every other character takes UCA's
// implicit weights, by code point, after them.
#include "dil/runtime/dil_collate.h"

namespace dil {{
namespace collate {{
namespace root {{

extern const uint16_t kCps[] = {{
{u32(singles)}
}};
// bit 31: one CE, inline in bits 0..29 (as kCes packs it); else ce index << 8 | count.
// bit 30: the character starts a contraction.
extern const uint32_t kInfo[] = {{
{u32(info)}
}};
// primary << 14 | secondary << 5 | tertiary
extern const uint32_t kCes[] = {{
{u32(packed)}
}};
extern const Contraction kContractions[] = {{
{chr(10).join(contr_rows)}
}};
extern const int kCpCount          = {len(singles)};
extern const int kContractionCount = {len(cinfo)};
extern const int kCeCount          = {len(ces)};

}} // namespace root
}} // namespace collate
}} // namespace dil
'''
    with open(ROOT_OUT, 'w', encoding='utf-8', newline='\n') as f:
        f.write(src)
    est = len(singles) * 6 + len(ces) * 4 + len(cinfo) * 28
    print(f'root: {len(singles)} chars, {len(cinfo)} contractions, {len(ces)} CEs, ~{est // 1024} KB of data')


# ---------------------------------------------------------------------------
# Tailorings
# ---------------------------------------------------------------------------

def rules_of(lang, typ='standard', seen=None):
    seen = seen or set()
    if (lang, typ) in seen:
        return '', {}
    seen.add((lang, typ))
    # Norwegian Bokmal and Nynorsk inherit their collation from "no" in CLDR.
    src = {'nb': 'no', 'nn': 'no'}.get(lang, lang)
    xml = fetch('collation/%s.xml' % src, src + '.xml')
    if not xml:
        return '', {}
    m = None
    for c in re.finditer(r'<collation type="([\w-]+)"([^>]*)>(.*?)</collation\s*>', xml, re.S):
        if c.group(1) == typ and 'alt=' not in c.group(2) and m is None:
            m = c
    if not m:
        return '', {}
    cr = re.findall(r'<cr><!\[CDATA\[(.*?)\]\]></cr>', m.group(3), re.S)
    text = cr[0] if cr else ''
    flags = {}
    out = []
    for line in text.splitlines():
        line = re.sub(r'(?<![\\\'])#.*$', '', line).strip()
        if not line:
            continue
        imp = re.match(r'\[import ([\w-]+)\]', line)
        if imp:
            tag = imp.group(1)
            mm = re.match(r'([a-z]+)(?:-[A-Za-z]+)?(?:-u-co-([\w]+))?', tag)
            r2, f2 = rules_of(mm.group(1), mm.group(2) or 'standard', seen)
            out.append(r2)
            flags.update(f2)
            continue
        if line.startswith('[') and not line.startswith('[before'):
            # An option: [caseFirst upper], [reorder Latn Cyrl], [optimize [...]] -- brackets nest.
            depth, j = 0, 0
            for j, ch in enumerate(line):
                depth += (ch == '[') - (ch == ']')
                if depth == 0:
                    break
            body = line[1:j]
            name, _, val = body.partition(' ')
            flags[name] = val.strip()
            rest = line[j + 1:].strip()
            if rest:
                out.append(rest)
            continue
        out.append(line)
    return '\n'.join(out), flags


def tokenize(rules):
    """The rule text as (relation, string, expansion, before) tuples. Relations: & < << <<< =,
    and the starred list forms <* <<* <<<* =*, which each character of the string takes in turn."""
    toks = []
    # Direction marks written to keep right-to-left rules readable are not part of them.
    rules = rules.replace('‎', '').replace('‏', '')
    i = 0
    n = len(rules)

    def read_string(i):
        s = ''
        while i < n:
            c = rules[i]
            if c.isspace():
                if s:
                    break
                i += 1
                continue
            if c in '&<=/|':
                break
            if c == "'":
                j = rules.index("'", i + 1)
                s += rules[i + 1:j] if j > i + 1 else "'"
                i = j + 1
                continue
            if c == '\\' and i + 1 < n and rules[i + 1] == 'u':
                s += chr(int(rules[i + 2:i + 6], 16))
                i += 6
                continue
            if c == '\\':
                s += rules[i + 1]
                i += 2
                continue
            s += c
            i += 1
        return s, i

    while i < n:
        c = rules[i]
        if c.isspace():
            i += 1
            continue
        if c == '&':
            i += 1
            before = 0
            while i < n and rules[i].isspace():
                i += 1
            m = re.match(r'\[before ([123])\]', rules[i:])
            if m:
                before = int(m.group(1))
                i += m.end()
            if rules[i:i + 1] == '[':
                j = rules.index(']', i)
                toks.append(('&', rules[i:j + 1], '', before))
                i = j + 1
                continue
            s, i = read_string(i)
            toks.append(('&', s, '', before))
            continue
        if c in '<=':
            m = re.match(r'(<<<|<<|<|=)(\*?)', rules[i:])
            rel, star = m.group(1), m.group(2)
            i += m.end()
            s, i = read_string(i)
            exp = ''
            while i < n and rules[i].isspace():
                i += 1
            if i < n and rules[i] == '/':
                exp, i = read_string(i + 1)
            if i < n and rules[i] == '|':
                # A prefix rule ("x|y"): the prefix context is not kept; y is tailored alone.
                s, i = read_string(i + 1)
            if star:
                for ch in s:
                    toks.append((rel, ch, '', 0))
            else:
                toks.append((rel, s, exp, 0))
            continue
        raise SystemExit('cannot read the rules at %r' % rules[i:i + 30])
    return toks


def tailor(root, rules, flags):
    w = Weigher(root)
    used = set()                    # scaled (p, s, t) of the last CE of every tailored item
    out = {}                        # tuple(cps) -> scaled CEs
    cur = None                      # the current anchor's CEs
    skipped = []
    for rel, s, exp, before in tokenize(rules):
        if rel == '&':
            if s.startswith('['):
                cur = None
                skipped.append(s)
                continue
            cur = w.ces([ord(c) for c in s])
            if before and cur:
                p, sec, ter = cur[-1]
                if before == 1:
                    cur = cur[:-1] + [(p - 128, sec, ter)]
                elif before == 2:
                    cur = cur[:-1] + [(p, sec - 8, ter)]
                else:
                    cur = cur[:-1] + [(p, sec, ter - 4)]
            continue
        if cur is None:
            skipped.append(rel + s)
            continue
        p, sec, ter = cur[-1]
        if rel == '=':
            new = list(cur)
        else:
            if rel == '<':
                cand = (p + 1, 0x20 << 4, 0x02 << 3)
                key = lambda c: (c[0],)
            elif rel == '<<':
                cand = (p, sec + 1, 0x02 << 3)
                key = lambda c: (c[0], c[1])
            else:
                cand = (p, sec, ter + 1)
                key = lambda c: c
            # The item's case decides its tertiary block (lower 0x02, upper 0x08), as ICU's
            # case bits do: caseFirst upper (Danish) has to see an upper-case item as one.
            upper = any(ch.isupper() for ch in s) and not any(ch.islower() for ch in s)
            if upper:
                cand = (cand[0], cand[1], max(cand[2], 0x08 << 3))
            elif rel != '<<<':
                cand = (cand[0], cand[1], 0x02 << 3)
            taken = {key(u) for u in used}
            while key(cand) in taken:
                cand = (cand[0] + (1 if rel == '<' else 0), cand[1] + (1 if rel == '<<' else 0),
                        cand[2] + (1 if rel == '<<<' else 0))
            new = cur[:-1] + [cand]
            used.add(cand)
        if exp:
            new = new + w.ces([ord(c) for c in exp])
        key_cps = tuple(ord(c) for c in s)
        w.extra[key_cps] = new
        cur = new
        # Kept only for the scripts the root carries: zh's pinyin order alone is tens of
        # thousands of Han characters, which sort by code point here (the user's pick).
        if all(in_ranges(c) for c in key_cps):
            out[key_cps] = new
        else:
            skipped.append('(outside the scripts carried)')
    return out, skipped


def closure(w, out):
    """Canonical closure: ICU compares decomposed text, so tailoring a letter or a mark moves
    every precomposed character built on it -- Estonian's z takes z-dot along, Vietnamese's
    tone marks reorder a-grave and a-acute, Turkish's I takes I-breve. Each such character
    (of the scripts carried) gets the weights of its decomposition, through the tailoring; a
    tailored contraction ("dz") gets the same for a precomposed last letter ("d" + z-caron)."""
    import unicodedata
    tailored = set(out)
    singles = {k[0] for k in tailored if len(k) == 1}
    added = {}
    for a, b in RANGES:
        for cp in range(a, b + 1):
            ch = chr(cp)
            nfd = unicodedata.normalize('NFD', ch)
            if nfd == ch or (cp,) in tailored:
                continue
            d = [ord(c) for c in nfd]
            if any(c in singles for c in d):
                added[(cp,)] = w.ces(d)
    for k in tailored:
        if len(k) < 2:
            continue
        last = k[-1]
        for a, b in RANGES:
            for cp in range(a, b + 1):
                d = unicodedata.normalize('NFD', chr(cp))
                if len(d) > 1 and ord(d[0]) == last:
                    key = k[:-1] + (cp,)
                    if key not in tailored:
                        added[key] = w.ces(list(k[:-1]) + [ord(c) for c in d])
    out.update(added)


# Script blocks for [reorder]: the code points of each script DIL's root carries.
SCRIPTS = {
    'Latn': [(0x41, 0x5A), (0x61, 0x7A), (0xAA, 0xAA), (0xBA, 0xBA), (0xC0, 0x24F), (0x1E00, 0x1EFF),
             (0x2C60, 0x2C7F), (0xA720, 0xA7FF), (0xAB30, 0xAB6F), (0xFF21, 0xFF3A), (0xFF41, 0xFF5A)],
    'Grek': [(0x370, 0x3FF), (0x1F00, 0x1FFF)],
    'Cyrl': [(0x400, 0x52F), (0x1C80, 0x1C8F), (0x2DE0, 0x2DFF), (0xA640, 0xA69F)],
    'Hebr': [(0x591, 0x5F4), (0xFB1D, 0xFB4F)],
    'Arab': [(0x600, 0x6FF), (0x750, 0x77F), (0x8A0, 0x8FF), (0xFB50, 0xFDFF), (0xFE70, 0xFEFF)],
    'Deva': [(0x900, 0x97F), (0xA8E0, 0xA8FF)],
}


def script_blocks(root):
    """Each script's span of root primaries (letters only: digits and marks sort elsewhere)."""
    first_letter = root[(0x61,)][0][0]          # 'a': where the letters start
    spans = {}
    for sc, ranges in SCRIPTS.items():
        lo, hi = None, None
        for a, b in ranges:
            for cp in range(a, b + 1):
                ces = root.get((cp,))
                if not ces or ces[0][0] < first_letter or ces[0][0] >= 0xFB00:
                    continue
                pr = ces[0][0]
                lo = pr if lo is None else min(lo, pr)
                hi = pr if hi is None else max(hi, pr)
        if lo is not None:
            spans[sc] = (lo, hi)
    return spans


def reorder_table(root, codes):
    """[reorder A B]: those scripts' blocks first, the rest after in root order, as
    (lo, hi, delta) ranges of scaled primaries."""
    if not codes or codes == ['others']:
        return []
    spans = script_blocks(root)
    order = sorted(spans, key=lambda sc: spans[sc][0])
    want = [c for c in codes if c in spans] + [sc for sc in order if sc not in codes]
    start = spans[order[0]][0]
    out = []
    at = start
    for sc in want:
        lo, hi = spans[sc]
        if at != lo:
            out.append(((lo << 8), (hi << 8) | 0xFF, (at - lo) << 8))
        at += hi - lo + 1
    return out


def emit_tailoring(tag, entries, flags, reorder):
    import unicodedata
    ident = re.sub(r'[^A-Za-z0-9]', '_', tag)
    # Keyed by the decomposed form: a tailoring compares decomposed text (dil_collate.h),
    # which also gives every precomposed letter built on a tailored one its place.
    forms = {}
    for cps, ces in entries.items():
        s = ''.join(chr(c) for c in cps)
        k = tuple(ord(c) for c in unicodedata.normalize('NFD', s))
        forms.setdefault(k, ces)
    rows = []
    ce_rows = []
    n_ce = 0
    for cps in sorted(forms, key=lambda k: (k[0], -len(k), k)):
        ces = forms[cps]
        if len(cps) > 4:
            print('  %s: skips a tailored string longer than 4: %r' % (tag, cps))
            continue
        kk = list(cps) + [0] * (4 - len(cps))
        rows.append('    { { 0x%x, 0x%x, 0x%x, 0x%x }, %d, %d, %d },' % (kk[0], kk[1], kk[2], kk[3], len(cps), n_ce, len(ces)))
        upper = any(chr(c).isupper() for c in cps) and not any(chr(c).islower() for c in cps)
        for p, s, t in ces:
            # The case bit: the item's own case for its last (tailored) CE, the weight's
            # block for the rest.
            if (p, s, t) == ces[-1]:
                u = 1 if upper else 0
            else:
                u = 1 if (0x08 << 3) <= (t & 0xF8) <= (0x0C << 3) else 0
            ce_rows.append('    { 0x%x, 0x%x, 0x%x, %d },' % (p, s, t, u))
        n_ce += len(ces)
    if not rows:
        rows = ['    { { 0, 0, 0, 0 }, 0, 0, 0 },']
        ce_rows = ['    { 0, 0, 0, 0 },']
        count = 0
    else:
        count = len(rows)
    re_rows = ['    { 0x%x, 0x%x, %d },' % r for r in reorder] or ['    { 0, 0, 0 },']
    upper = 'true' if flags.get('caseFirst') == 'upper' else 'false'
    src = f'''// Generated by tests/text-layout/gen_collate.py from Unicode CLDR's collation/{tag}.xml
// ("standard"). Do not edit. Unicode License: see LICENSE-CLDR.txt beside it.
#include "dil/runtime/dil_collate.h"
#include "dil/runtime/dil_normalize.h"

namespace {{

const dil::collate::Ce kCes[] = {{
{chr(10).join(ce_rows)}
}};
const dil::collate::TailoredEntry kEntries[] = {{
{chr(10).join(rows)}
}};
// [reorder]: primaries in [lo, hi] move by delta.
const dil::collate::Reorder kReorder[] = {{
{chr(10).join(re_rows)}
}};
const dil::collate::Tailoring kTailoring = {{ "{tag}", kEntries, {count}, kCes, {upper}, kReorder, {len(reorder)} }};

struct Register
{{
    Register() {{ dil::collate::register_tailoring(&kTailoring, &dil::uni::nfd); }}
}} g_register;

}} // namespace

// So that a static library's linker keeps this file: dil_text_sources() lists it.
extern "C" const void* dil_coll_{ident}_anchor = &kTailoring;
'''
    path = os.path.join(LOC_OUT, 'dil_coll_%s.cpp' % ident)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(src)
    return count, n_ce


def main(argv):
    root = load_root()
    emit_root(root)
    langs = argv or LOCALES
    made = []
    for lang in langs:
        rules, flags = rules_of(lang)
        reorder = reorder_table(root, flags.get('reorder', '').split())
        entries, skipped = tailor(root, rules, flags) if rules.strip() else ({}, [])
        if not entries and not reorder and flags.get('caseFirst') != 'upper':
            print('%-4s root order (no tailoring)%s' % (lang, ' (skipped %s)' % skipped[:2] if skipped else ''))
            path = os.path.join(LOC_OUT, 'dil_coll_%s.cpp' % re.sub(r'[^A-Za-z0-9]', '_', lang))
            if os.path.exists(path):
                os.remove(path)
            continue
        n, nce = emit_tailoring(lang, entries, flags, reorder)
        made.append(lang)
        extra = ', caseFirst upper' if flags.get('caseFirst') == 'upper' else ''
        if reorder:
            extra += ', reorder ' + flags['reorder']
        ign = ', ignored ' + ' '.join(sorted(set(skipped)))[:60] if skipped else ''
        print('%-4s %4d tailored entries, %5d CEs%s%s' % (lang, n, nce, extra, ign))
    if not argv:
        with open(os.path.join(LOC_OUT, 'collations.txt'), 'w', encoding='utf-8', newline='\n') as f:
            f.write('# The languages with a collation tailoring (gen_collate.py); the rest use the root.\n')
            f.write('\n'.join(made) + '\n')


if __name__ == '__main__':
    main(sys.argv[1:])
