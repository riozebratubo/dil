# Theme tokens no control ever draws with, even through another token.
#
#     python tools/controls-audit/theme_unreached.py
#
# theme_tokens.py --dead counts a token as read when anything names it, another
# token of the same theme.dil included: `toolTextColor: toolBarTextColor` keeps
# toolBarTextColor "alive" though no control reads either. This follows the
# chain: a token is reached when a control (any .dil that is not a theme.dil)
# reads Theme.<it>, or when a reached token's own value names it. What is left
# is set by a style and shown by nothing -- or is an input an app writes
# (dark, seedColor...), which the list at the top leaves out.
#
# Reading the list: most of it is meant to be there. The read-only Material
# palette (dil/README.md: foreground, hintTextColor, dialogColor, dividerColor,
# textSelectionColor, toolTextColor...) is what a screen's `Material.x` reads
# compile to, the M3 roles are for screens too, pull* and scrollBar* are read
# by the runtime, and toolBarLabelColor / toolBarButtonColor / toolBarLabelInset
# by dilc (bar_ink, bar_labels). What is left after those is worth a look.
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
CTL = os.path.join(ROOT, 'dil', 'controls')
STYLES = ['simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu']
# What an app sets, or reads itself: not a control's to read.
INPUTS = {'dark', 'followSystemDark', 'reduceMotion', 'desktopScale', 'seedColor', 'useSystemColors',
          'variant', 'contrastLevel', 'specVersion', 'primaryColor', 'accentColor', 'customPrimary',
          'customAccent', 'compact', 'rowSeparators', 'desktopTextScale', 'lightAngle', 'increaseContrast'}

DECL = re.compile(r'^\s*(?:readonly\s+)?property\s+[\w<>]+\s+(\w+)\s*:(.*)$')


def theme_tokens(style):
    """name -> the text of its value (to the next declaration)."""
    out, name, buf = {}, None, []
    with open(os.path.join(CTL, style, 'theme.dil'), encoding='utf-8') as f:
        for line in f:
            code = line.split('//')[0]
            m = DECL.match(code)
            if m:
                if name:
                    out[name] = ' '.join(buf)
                name, buf = m.group(1), [m.group(2)]
            elif name:
                buf.append(code)
    if name:
        out[name] = ' '.join(buf)
    return out


def control_reads():
    reads = set()
    for d, _, files in os.walk(CTL):
        for fn in files:
            if fn.endswith('.dil') and fn != 'theme.dil':
                with open(os.path.join(d, fn), encoding='utf-8') as f:
                    reads.update(re.findall(r'\bTheme\.(\w+)', f.read()))
    # ...and what the samples, docs and tests' own screens read counts as use too.
    return reads


def main():
    reads = control_reads()
    unreached = {}
    for style in STYLES:
        toks = theme_tokens(style)
        live = set(t for t in toks if t in reads)
        grew = True
        while grew:
            grew = False
            for t in list(live):
                for w in re.findall(r'\b[A-Za-z_]\w*\b', toks.get(t, '')):
                    if w in toks and w not in live:
                        live.add(w)
                        grew = True
        for t in toks:
            if t not in live and t not in INPUTS:
                unreached.setdefault(t, []).append(style)
    for t in sorted(unreached):
        print(f'  {t:34} {" ".join(unreached[t])}')
    print(f'{len(unreached)} tokens reach no control')


main()
