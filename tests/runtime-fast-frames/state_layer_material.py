# One-off edit (2026-10-20): material's and materialyou's StateLayer animate
# in fast frames, as material2's (state_layer_material2.py): on a square
# control the press ripple is a circle grown by scale and faded by opacity;
# materialyou's veil fades by an animation of its Rectangle's opacity.
# Run once from the repo root.
import sys


def edit(p, pairs):
    s = open(p, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for old, new in pairs:
        old = old.replace('\n', nl)
        new = new.replace('\n', nl)
        if s.count(old) != 1:
            sys.exit('%s: expected one of: %s' % (p, old[:80]))
        s = s.replace(old, new)
    open(p, 'w', encoding='utf-8', newline='').write(s)


def wave(fade_ms):
    return '''    readonly property bool rounded: layer.cornerRadius > 0.5

    // A square control -- a list row, a menu item, a tab: the circle, from
    // where the finger went down out past the farthest corner, grown by its
    // scale and faded by its opacity, so its frames are fast frames
    // ("Fast frames" in dil/runtime/dil.h). The clip cuts it exactly.
    readonly property bool waveOn: layer.pressed && layer.active && !layer.rounded
    onWaveOnChanged: {
        waveGrow.restart()
        waveFade.restart()
    }
    Rectangle {
        id: wave
        x: layer.pressX - layer.reach * 0.5
        y: layer.pressY - layer.reach * 0.5
        width: layer.reach
        height: layer.reach
        radius: layer.reach * 0.5
        color: layer.ink
        scale: 0
        opacity: 0
    }
    NumberAnimation {
        id: waveGrow
        target: wave; property: "scale"
        to: layer.waveOn ? 1 : 0
        duration: 280; easing.type: Easing.OutCubic
    }
    NumberAnimation {
        id: waveFade
        target: wave; property: "opacity"
        to: layer.waveOn ? Theme.pressedOpacity : 0
        duration: %s; easing.type: Easing.OutQuad
    }

    // A rounded control: the rounded box below, moved by these.
    property real grow: layer.pressed && layer.active && layer.rounded ? 1 : 0
    Behavior on grow { NumberAnimation { duration: 280; easing.type: Easing.OutCubic } }

    property real fade: layer.pressed && layer.active && layer.rounded ? Theme.pressedOpacity : 0
    Behavior on fade { NumberAnimation { duration: %s; easing.type: Easing.OutQuad } }
''' % (fade_ms, fade_ms)


edit('dil/controls/material/state_layer.dil', [(
    '''    property real grow: layer.pressed && layer.active ? 1 : 0
    Behavior on grow { NumberAnimation { duration: 280; easing.type: Easing.OutCubic } }

    property real fade: layer.pressed && layer.active ? Theme.pressedOpacity : 0
    Behavior on fade { NumberAnimation { duration: 220; easing.type: Easing.OutQuad } }
''', wave('220'))])

edit('dil/controls/materialyou/state_layer.dil', [
    ('''    property real grow: layer.pressed && layer.active ? 1 : 0
    Behavior on grow { NumberAnimation { duration: 280; easing.type: Easing.OutCubic } }

    property real fade: layer.pressed && layer.active ? Theme.pressedOpacity : 0
    Behavior on fade { NumberAnimation { duration: Theme.motionDefaultEffects; easing.type: Easing.OutQuad } }
''', wave('Theme.motionDefaultEffects')),
    ('''    property real veil: !layer.active ? 0
                      : layer.focused ? Theme.focusedOpacity
                      : layer.hovered ? Theme.hoveredOpacity
                      : 0
    Behavior on veil { NumberAnimation { duration: Theme.motionFastEffects; easing.type: Easing.OutCubic } }

    clip: true

    Rectangle {
        visible: layer.veil > 0
        anchors.fill: parent
        radius: layer.cornerRadius
        color: Dil.alpha(layer.ink, layer.veil)
    }
''', '''    // It fades by an animation of the veil's own opacity: fast frames.
    readonly property real veil: !layer.active ? 0
                               : layer.focused ? Theme.focusedOpacity
                               : layer.hovered ? Theme.hoveredOpacity
                               : 0
    onVeilChanged: veilFade.restart()
    Component.onCompleted: veilShape.opacity = layer.veil

    clip: true

    Rectangle {
        id: veilShape
        anchors.fill: parent
        radius: layer.cornerRadius
        color: layer.ink
        opacity: 0
    }
    NumberAnimation {
        id: veilFade
        target: veilShape; property: "opacity"
        to: layer.veil
        duration: Theme.motionFastEffects; easing.type: Easing.OutCubic
    }
'''),
])
print('done')
