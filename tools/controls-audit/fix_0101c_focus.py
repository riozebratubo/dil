# Sixth audit (2027-01-01), items 2 and 3: the keyboard's ring on a filled
# button whose fill is as light (or as dark) as the ring, and Cupertino's ring
# at half strength.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
C = os.path.join(ROOT, 'dil', 'controls')

GROUND = '''    property bool  focusRing: true
    // The fill this layer lies over, when its control has one (a button's):
    // where the ring's colour would not show on it -- a highlighted button's
    // light fill in the dark, its dark fill in the light -- the ring is drawn
    // in the other end of the scheme, a ring's width in from the edge, so the
    // fill shows either side of it (controls audit 2027-01-01f: 1.3:1 to
    // 2.5:1 against the fill).
    property color ground: "#00000000"
    readonly property real groundLum: Dil.luminance(layer.ground)
    readonly property real ringLum: Dil.luminance(Theme.onSurface)
    readonly property bool ringOnFill: layer.ground.a > 0.5
        && (Math.max(layer.groundLum, layer.ringLum) + 0.05) / (Math.min(layer.groundLum, layer.ringLum) + 0.05) < 3
    readonly property real ringInset: layer.ringOnFill ? 2 : 0
'''

RING_OLD = '''        visible: layer.focused && layer.active && layer.focusRing
        anchors.fill: parent
        radius: layer.cornerRadius
        color: "#00000000"
        border.width: 2
        border.color: Theme.onSurface
'''
RING_NEW = '''        visible: layer.focused && layer.active && layer.focusRing
        x: layer.ringInset
        y: layer.ringInset
        width: layer.width - 2 * layer.ringInset
        height: layer.height - 2 * layer.ringInset
        radius: Math.max(0, layer.cornerRadius - layer.ringInset)
        color: "#00000000"
        border.width: 2
        border.color: layer.ringOnFill ? Theme.surface : Theme.onSurface
'''

for style in ('simple', 'material', 'material2'):
    edit(os.path.join(C, style, 'state_layer.dil'), [
        ('    property bool  focusRing: true\n', GROUND),
        (RING_OLD, RING_NEW),
    ])

# Simple's button drew the ring itself, as its border: the state layer's now,
# which knows the fill.
edit(os.path.join(C, 'simple', 'button_background.dil'), [
    ('''    border.width: art.focused ? 2 : art.outlineWidth
    border.color: art.focused ? Theme.onSurface : art.outline
''',
     '''    border.width: art.outlineWidth
    border.color: art.outline
'''),
    ('''        focused: art.focused
        focusRing: false
''',
     '''        focused: art.focused
        ground: art.fill
'''),
])
edit(os.path.join(C, 'material', 'button_background.dil'), [
    ('''        hovered: art.hovered
        focused: art.focused
        active: art.active
''',
     '''        hovered: art.hovered
        focused: art.focused
        ground: art.fill
        active: art.active
'''),
])
edit(os.path.join(C, 'material2', 'button_background.dil'), [
    ('''            hovered: art.hovered
            focused: art.focused
            active: art.active
''',
     '''            hovered: art.hovered
            focused: art.focused
            ground: art.fill
            active: art.active
'''),
])

# Cupertino: the ring in the tint itself. At half strength it was 1.9:1 on the
# window in the light and 2.1:1 in the dark.
edit(os.path.join(C, 'cupertino', 'theme.dil'), [
    ('    property color focusStroke:     Dil.alpha(tint, 0.5)\n',
     '    property color focusStroke:     tint\n'),
])
edit(os.path.join(C, 'cupertino', 'focus_ring.dil'), [
    ('''// desktop's Tab) UIKit draws a soft rounded outline. This is that: one 2 dp
// rim in the tint at half strength, just outside the control and following its
// corners.''',
     '''// desktop's Tab) UIKit draws a soft rounded outline. This is that: one 2 dp
// rim in the tint (at half strength it was under 2:1 on the window: controls
// audit 2027-01-01f), just outside the control and following its
// corners.'''),
])
print('focus rings edited')
