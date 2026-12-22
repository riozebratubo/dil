# DIL v4 stage 4: a Timer is in the element tree but is not part of the picture.
#
# Every place a layout asks "does this child count?" becomes laid_out(), which is
# visible and not no_layout. The tick loops keep asking `visible` alone: ticking
# is the only reason a Timer is in the tree at all.
#
# One-off patch script, kept per the project's artifacts policy. The lines are
# identified by number and each one's current text is asserted before it is
# rewritten, so a moved line fails loudly rather than corrupting the file.
import io
import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PATH = os.path.join(ROOT, 'dil', 'runtime', 'dil.cpp')

# line number -> (expected text, replacement), 1-based. The tick loops at 339,
# 592 and 720 are deliberately absent.
SITES = {
    228: ('        if (!it->visible)', '        if (!it->laid_out())'),
    269: ('        if (!it->visible)', '        if (!it->laid_out())'),
    287: ('        if (!it->visible)', '        if (!it->laid_out())'),
    329: ('        if (it->visible)', '        if (it->laid_out())'),
    402: ('        if (!it->visible)', '        if (!it->laid_out())'),
    582: ('        if (it->visible)', '        if (it->laid_out())'),
    614: ('    if (children.empty() || !children[0]->visible)',
          '    if (children.empty() || !children[0]->laid_out())'),
    643: ('    if (children.empty() || !children[0]->visible)',
          '    if (children.empty() || !children[0]->laid_out())'),
}


def main():
    raw = io.open(PATH, encoding='utf-8', newline='').read()
    crlf = chr(13) + chr(10) in raw
    lines = raw.replace(chr(13) + chr(10), chr(10)).split(chr(10))

    for n, (want, _) in SITES.items():
        got = lines[n - 1]
        assert got == want, 'line %d is %r, expected %r' % (n, got, want)

    for n, (_, new) in SITES.items():
        lines[n - 1] = new

    s = chr(10).join(lines)
    if crlf:
        s = s.replace(chr(10), chr(13) + chr(10))
    io.open(PATH, 'w', encoding='utf-8', newline='').write(s)
    print('patched', os.path.relpath(PATH, ROOT), '-', len(SITES), 'sites')


main()
