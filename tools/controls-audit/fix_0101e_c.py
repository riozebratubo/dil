# Eighth controls audit (2027-01-01), after fix_0101e_a.py and _b.py: the
# helpers those added (a CheckBox's and a RadioButton's lineMeasure, the
# SightProbe of the controls that move by themselves) go last among their
# control's children. Written first or in the middle they moved the others
# down by one, and tests that walk a control's children by number
# (tests/controls-core/basic_dtest.cpp) read the helper for the holder.
#
#     python tools/controls-audit/fix_0101e_c.py
import os
import re

C = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'dil', 'controls')

MEASURE = re.compile(r'\r?\n    // One line of the label, for the room above and below:.*?\r?\n    Text \{\r?\n        id: lineMeasure\r?\n.*?\r?\n    \}\r?\n',
                     re.S)
PROBE = re.compile(r'(?:\r?\n)?(?:    // (?:\(only where it can be seen: SightProbe\)|Turning only where it can be seen \(SightProbe\)\.)\r?\n)'
                   r'    SightProbe \{ id: sight \}\r?\n')


def to_end(path, pattern, text):
    s = open(path, encoding='utf-8', newline='').read()
    eol = '\r\n' if '\r\n' in s else '\n'
    m = pattern.search(s)
    assert m, path
    s = s[:m.start()] + (eol if m.group(0).startswith(('\n', '\r')) and pattern is MEASURE else '') + s[m.end():]
    end = s.rstrip().rfind('}')
    assert end > 0, path
    s = s[:end].rstrip('\r\n') + eol + text.replace('\n', eol) + '}' + eol
    open(path, 'w', encoding='utf-8', newline='').write(s)


LINE = '''
    // One line of the label, for the room above and below (dil_tall): where
    // the line is taller than the indicator (Material's 18.75 on an 18 dp
    // box) the control came out a fraction over its touch target, 48.8, and
    // a RadioButton beside it 48 (controls audit 2027-01-01g). Last, so that
    // the holders keep their places among the children.
    Text {
        id: lineMeasure
        visible: false
        text: "Ag"
        font.pixelSize: control.font_pixelSize
        font.family: control.font_family
    }
'''
SIGHT = '''
    // Moving only where it can be seen (sight.seen; sight_probe.dil). Last,
    // so that what is drawn keeps its place among the children.
    SightProbe { id: sight }
'''
for f in ('check_box.dil', 'radio_button.dil'):
    to_end(os.path.join(C, 'common', f), MEASURE, LINE)
for f in (('common', 'busy_indicator.dil'), ('common', 'loading_indicator.dil'), ('common', 'skeleton.dil'),
          ('common', 'progress_track.dil'), ('materialyou', 'progress_track.dil'), ('neu', 'progress_track.dil')):
    to_end(os.path.join(C, *f), PROBE, SIGHT)
print('ok')
