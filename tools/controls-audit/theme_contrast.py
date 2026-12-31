#!/usr/bin/env python3
"""Contrast of each style's ink on what it is drawn on, light and dark.

Reads dil/controls/<style>/theme.dil, works out the colour tokens it can (hex
literals, references, `dark ? a : b`, Dil.alpha, Dil.tint; `custom*` false) and
prints the WCAG contrast of the pairs below, flagging text under 4.5:1 and
marks (indicators, handles) under 3:1. A see-through colour is laid over the
style's surface first. Tokens it cannot work out (a scheme worked out natively)
are skipped and counted.

    python tools/controls-audit/theme_contrast.py [controls-dir] [--all]
"""
import os
import re
import sys

args = [a for a in sys.argv[1:] if not a.startswith("--")]
ROOT = args[0] if args else os.path.join(os.path.dirname(__file__), "..", "..", "dil", "controls")
ALL = "--all" in sys.argv

# (ink, ground, least ratio)
PAIRS = [
    ("onSurface", "surface", 4.5), ("onSurfaceVariant", "surface", 4.5),
    ("labelColor", "pageColor", 4.5), ("titleColor", "pageColor", 4.5),
    ("placeholderText", "surface", 4.5), ("error", "surface", 4.5),
    ("accentInk", "surface", 3.0), ("onAccent", "accent", 4.5),
    ("buttonTextColor", "buttonColor", 4.5),
    ("highlightedButtonTextColor", "highlightedButtonColor", 4.5),
    ("checkedButtonTextColor", "checkedButtonColor", 4.5),
    ("flatButtonTextColor", "surface", 4.5),
    ("flatCheckedButtonTextColor", "flatCheckedButtonColor", 4.5),
    ("flatHighlightedButtonTextColor", "flatHighlightedButtonColor", 4.5),
    ("dialogButtonColor", "popupColor", 4.5),
    ("onSurface", "popupColor", 4.5), ("onSurface", "menuColor", 4.5),
    ("onSurfaceVariant", "menuColor", 4.5),
    ("delegateHighlightText", "delegateHighlight", 4.5),
    ("comboRowHighlightText", "comboRowHighlight", 4.5),
    ("toolTipTextColor", "toolTipColor", 4.5), ("toastTextColor", "toastColor", 4.5),
    ("toolBarTextColor", "toolBarColor", 4.5),
    ("tabTextColor", "tabBarColor", 4.5), ("tabSelectedTextColor", "tabBarColor", 4.5),
    ("navLabelColor", "navBarColor", 4.5), ("navLabelSelectedColor", "navBarColor", 4.5),
    ("navIconSelectedColor", "navIndicatorColor", 3.0),
    ("navBadgeTextColor", "navBadgeColor", 4.5),
    ("appBarTitleColor", "appBarColor", 4.5),
    ("indicatorColor", "surface", 3.0), ("checkedIndicatorColor", "surface", 3.0),
    ("indicatorTickColor", "checkedIndicatorColor", 3.0),
    ("switchThumbColor", "switchTrackColor", 3.0), ("switchThumbOnColor", "switchTrackOnColor", 3.0),
    ("switchTrackOnColor", "surface", 3.0),
    ("handleColor", "surface", 3.0), ("trackActiveColor", "surface", 3.0),
    ("timePickerOnHandColor", "timePickerHandColor", 4.5),
    ("timePickerNumberColor", "timePickerDialColor", 4.5),
    ("timePickerInnerNumberColor", "timePickerDialColor", 4.5),
    ("timePickerOnBoxColor", "timePickerBoxColor", 4.5),
    ("timePickerOnSelectedBoxColor", "timePickerSelectedBoxColor", 4.5),
    ("timePickerOnPeriodColor", "timePickerPeriodColor", 4.5),
    ("datePickerOnSelectedColor", "datePickerSelectedColor", 4.5),
    ("datePickerDayColor", "popupColor", 4.5), ("datePickerOtherMonthColor", "popupColor", 4.5),
    ("datePickerWeekdayColor", "popupColor", 4.5), ("datePickerOnRangeColor", "datePickerRangeColor", 4.5),
    ("datePickerErrorColor", "popupColor", 4.5), ("datePickerTodayColor", "popupColor", 3.0),
    ("onSecondary", "secondary", 4.5), ("onPrimary", "primary", 4.5), ("onError", "error", 4.5),
    ("onSecondaryContainer", "secondaryContainer", 4.5), ("onPrimaryContainer", "primaryContainer", 4.5),
    ("pageIndicatorCurrentColor", "surface", 3.0), ("sheetHandleColor", "sheetColor", 3.0),
    ("frameOutline", "surface", 1.5), ("splitHandleColor", "surface", 1.5),
    ("splitGripColor", "surface", 3.0),
]

# A pair that is not asked of a style whose own token says the ink is not what
# is seen: (ink, the token, the value it has then). A split handle that draws
# a grip is taken hold of by the grip, its line being a divider; a handle with
# no grip has no grip colour to measure.
UNLESS = [
    ("splitHandleColor", "splitGripLength", lambda v: v > 0),
    ("splitGripColor", "splitGripLength", lambda v: v == 0),
    ("frameOutline", "frameOutlineWidth", lambda v: v == 0),
]


class Unknown(Exception):
    pass


def tokens(text):
    return re.findall(r'"[^"]*"|[A-Za-z_][\w.]*|\d+\.\d+|\d+|[?:(),!<>=*+\-/&|]+', text)


class Eval:
    def __init__(self, exprs, dark):
        self.exprs, self.dark, self.memo, self.busy = exprs, dark, {}, set()

    def get(self, name):
        if name in self.memo:
            return self.memo[name]
        if name in self.busy or name not in self.exprs:
            raise Unknown(name)
        self.busy.add(name)
        try:
            self.t, self.i = tokens(self.exprs[name]), 0
            saved = None
            v = self.ternary()
        finally:
            self.busy.discard(name)
        self.memo[name] = v
        return v

    def sub(self, name):
        t, i = self.t, self.i
        try:
            return self.get(name)
        finally:
            self.t, self.i = t, i

    def peek(self):
        return self.t[self.i] if self.i < len(self.t) else None

    def take(self):
        tok = self.peek()
        self.i += 1
        return tok

    def ternary(self):
        c = self.term()
        if self.peek() == "?":
            self.take()
            a = self.branch(bool(c))
            if self.take() != ":":
                raise Unknown("ternary")
            b = self.branch(not bool(c))
            return a if c else b
        return c

    def branch(self, live):
        if live:
            return self.ternary()
        # skip a dead branch without working it out
        depth = 0
        start = self.i
        while self.i < len(self.t):
            tok = self.t[self.i]
            if tok == "(":
                depth += 1
            elif tok == ")":
                if depth == 0:
                    break
                depth -= 1
            elif tok in (":", ",") and depth == 0:
                # a nested ternary's own colon belongs to it
                seg = self.t[start:self.i]
                if seg.count("?") <= seg.count(":") or tok == ",":
                    break
            self.i += 1
        return None

    def term(self):
        tok = self.take()
        if tok is None:
            raise Unknown("end")
        if tok == "!":
            return not self.term()
        if tok == "(":
            v = self.ternary()
            self.take()
            return v
        if tok.startswith('"'):
            return parse_hex(tok.strip('"'))
        if re.match(r"^\d", tok):
            v = float(tok)
            return self.arith(v)
        if tok == "dark":
            return self.dark
        if tok in ("true", "false"):
            return tok == "true"
        if tok.startswith("custom") or tok in ("useSystemColors", "systemColors"):
            return False
        if tok in ("Dil.alpha", "Dil.tint", "Dil.rgba"):
            self.take()
            a = [self.ternary()]
            while self.peek() == ",":
                self.take()
                a.append(self.ternary())
            self.take()
            if tok == "Dil.alpha":
                r, g, b, _ = a[0]
                return (r, g, b, float(a[1]))
            if tok == "Dil.rgba":
                return tuple(float(x) for x in a)
            return over(a[1], a[0])
        if re.match(r"^[A-Za-z_]\w*$", tok):
            v = self.sub(tok)
            return self.arith(v) if isinstance(v, float) else v
        if tok.endswith(".a") and re.match(r"^[A-Za-z_]\w*\.a$", tok):
            return self.sub(tok[:-2])[3]
        raise Unknown(tok)

    def arith(self, v):
        while self.peek() in ("*", "/", "+", "-"):
            op = self.take()
            w = self.term()
            if not isinstance(w, float):
                raise Unknown("arith")
            v = v * w if op == "*" else v / w if op == "/" else v + w if op == "+" else v - w
        return v


def parse_hex(s):
    if s == "transparent":
        return (0.0, 0.0, 0.0, 0.0)
    if not re.match(r"^#[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$", s):
        raise Unknown(s)
    h = s[1:]
    a = 1.0
    if len(h) == 8:      # CSS's #RRGGBBAA, as a shipped control's literals are read
        a = int(h[6:8], 16) / 255.0
        h = h[0:6]
    return (int(h[0:2], 16) / 255.0, int(h[2:4], 16) / 255.0, int(h[4:6], 16) / 255.0, a)


def over(top, under):
    a = top[3]
    return tuple(top[i] * a + under[i] * (1 - a) for i in range(3)) + (1.0,)


def lum(c):
    def f(v):
        return v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * f(c[0]) + 0.7152 * f(c[1]) + 0.0722 * f(c[2])


def ratio(a, b):
    la, lb = lum(a), lum(b)
    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)


def hexs(c):
    return "#%02x%02x%02x" % tuple(int(round(v * 255)) for v in c[:3])


def exprs_of(path):
    out = {}
    with open(path, encoding="utf-8") as f:
        lines = [l if l.find("//") < 0 else l[:l.find("//")] for l in f.read().splitlines()]
    cur = None
    for l in lines:
        m = re.match(r"^\s*(?:readonly\s+)?property\s+(\w+)\s+(\w+)\s*:\s*(.*)$", l)
        if m:
            cur = m.group(2)
            out[cur] = m.group(3)
        elif cur and l.strip() and not re.match(r"^\s*(property|function|readonly|\}|on[A-Z])", l):
            out[cur] += " " + l.strip()
        else:
            cur = None
    return out


def main():
    styles = sorted(d for d in os.listdir(ROOT) if os.path.exists(os.path.join(ROOT, d, "theme.dil")))
    for s in styles:
        ex = exprs_of(os.path.join(ROOT, s, "theme.dil"))
        for dark in (False, True):
            ev = Eval(ex, dark)
            skipped = 0
            rows = []
            try:
                surface = ev.get("surface")
            except Unknown:
                surface = (0.07, 0.07, 0.07, 1.0) if dark else (1.0, 1.0, 1.0, 1.0)
            for ink, ground, least in PAIRS:
                unasked = False
                for u_ink, u_token, u_when in UNLESS:
                    if u_ink == ink:
                        try:
                            v = ev.get(u_token)
                            unasked = isinstance(v, float) and u_when(v)
                        except (Unknown, TypeError, ValueError, IndexError):
                            pass
                if unasked:
                    continue
                try:
                    g = ev.get(ground)
                    i = ev.get(ink)
                except (Unknown, TypeError, ValueError, IndexError):
                    skipped += 1
                    continue
                if not isinstance(g, tuple) or not isinstance(i, tuple):
                    skipped += 1
                    continue
                g = over(g, surface)
                i = over(i, g)
                r = ratio(i, g)
                if ALL or r < least:
                    rows.append("    %-5s %5.2f (< %.1f)  %-30s %s  on  %-26s %s"
                                % ("LOW" if r < least else "", r, least, ink, hexs(i), ground, hexs(g)))
            print("== %s %s  (%d pairs not worked out)" % (s, "dark" if dark else "light", skipped))
            for r in rows:
                print(r)


if __name__ == "__main__":
    main()
