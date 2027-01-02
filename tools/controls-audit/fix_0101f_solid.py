"""Ninth audit, fix 2: a Pane, Frame, GroupBox, ToolBar, Page, MenuBar and
TabBar are solid to a press, as a popup is: a click on an empty part of one
went to whatever listened under it. (A Label stays clear: it is text.)

    python tools/controls-audit/fix_0101f_solid.py [controls dir]
"""
import sys
from pathlib import Path

ROOT = (Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2] / 'dil' / 'controls') / 'common'
ADD = '''
    // Solid to a press, as a popup is: a click on an empty part of it is not
    // for what lies under it (controls audit 2027-01-01i). Under everything
    // of its own (z), and written last, so what is drawn keeps its place
    // among the children.
    MouseArea { anchors.fill: parent; z: -1 }
}
'''
for name in ('pane', 'frame', 'group_box', 'tool_bar', 'page', 'menu_bar', 'tab_bar'):
    p = ROOT / (name + '.dil')
    s = open(p, encoding='utf-8', newline='').read()
    crlf = '\r\n' in s
    t = s.replace('\r\n', '\n')
    if 'Solid to a press, as a popup is: a click on an empty part' in t:
        print('already done', name)
        continue
    assert t.endswith('}\n'), name
    t = t[:-2] + ADD.lstrip('\n') if t[-3] != '\n' else t[:-2] + ADD
    open(p, 'w', encoding='utf-8', newline='').write(t.replace('\n', '\r\n') if crlf else t)
    print('fixed', name)
