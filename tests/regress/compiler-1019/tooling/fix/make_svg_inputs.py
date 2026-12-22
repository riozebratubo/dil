"""Writes the SVG inputs of the fix round's tool_svg_* cases (dilc review
2026-10-19, tooling) into tests/regress/compiler-1019/cases/lib/tool_svg/
(an Image's source has to be under the .dil's own directory), with copies of
the review's probe SVGs those cases use.

    python tests/regress/compiler-1019/tooling/fix/make_svg_inputs.py
"""
import os

import shutil

FIX = os.path.dirname(os.path.abspath(__file__))
HERE = os.path.join(os.path.dirname(os.path.dirname(FIX)), 'cases', 'lib', 'tool_svg')
os.makedirs(HERE, exist_ok=True)
for probe in ('huge', 'inf', 'nan', 'bigwidth', 'markers', 'illustrator_entities', 'root_transform',
              'foreign_root'):
    shutil.copyfile(os.path.join(os.path.dirname(FIX), 'svg', probe + '.svg'), os.path.join(HERE, probe + '.svg'))


def w(name, text):
    with open(os.path.join(HERE, name), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)


# CSS's named colours: one past the 20 dilc used to know.
w('css_colours.svg', '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">\n'
  '  <rect width="8" height="8" fill="darkgray"/>\n'
  '  <rect x="8" width="8" height="8" fill="RebeccaPurple"/>\n'
  '  <rect x="16" width="8" height="8" fill="lightgoldenrodyellow" stroke="darkslategrey"/>\n'
  '</svg>\n')

# A prefix bound to some other namespace: refused with a message naming it.
w('unbound_prefix.svg', '<x:svg xmlns:x="http://example.com/not-svg" viewBox="0 0 24 24">'
  '<x:rect width="1" height="1"/></x:svg>\n')

# paint-order: stroke (the stroke under the fill) refused.
w('paint_order.svg', '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">\n'
  '  <rect width="8" height="8" fill="#000" stroke="#f00" paint-order="stroke"/>\n'
  '</svg>\n')

# 65 536 shapes: one more than an icon's n_paths holds.
with open(os.path.join(HERE, 'many_shapes.svg'), 'w', encoding='utf-8', newline='\n') as f:
    f.write('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256">\n')
    for i in range(65536):
        f.write('<rect x="%d" y="%d" width="1" height="1"/>\n' % (i % 256, i // 256))
    f.write('</svg>\n')

# A manifest naming two different files "same.svg" (T-10), and one naming the
# same file twice (fine).
w('dup_a.svg', '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><rect width="1" height="1"/></svg>\n')
w('dup_b.svg', '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><rect width="2" height="2"/></svg>\n')
# A self-closing element of an editor's own namespace is skipped, as an open
# one is (the namespace-aware fix first missed `<inkscape:foo/>`).
w('inkscape_selfclose.svg', '<svg xmlns="http://www.w3.org/2000/svg" '
  'xmlns:inkscape="http://www.inkscape.org/namespaces/inkscape" viewBox="0 0 10 10">\n'
  '  <inkscape:foo bar="1"/>\n  <rect width="4" height="4"/>\n</svg>\n')
print('wrote', HERE)
