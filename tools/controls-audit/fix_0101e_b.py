# Eighth controls audit (2027-01-01), the controls' fixes 4-12: whole-dp
# button heights, a SegmentedButton's segments under the style's StateLayer, a
# screen's own disabled fill in fluent and cupertino, a SpinBox's background in
# the outlined look, the raw sp sizes through the style's size function, the
# controls that move by themselves stopping out of sight (SightProbe), `tint`
# and `outline` working alone, and a Dial that leaves a finger's radial drag
# to the page around it.
#
#     python tools/controls-audit/fix_0101e_b.py
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

C = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'dil', 'controls')
ALL = ['simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu']


def c(*p):
    return os.path.join(C, *p)


def sub(path, pattern, repl, expect=None):
    s = open(path, encoding='utf-8', newline='').read()
    s2, n = re.subn(pattern, repl, s)
    assert n > 0 and (expect is None or n == expect), (path, n, pattern[:50])
    open(path, 'w', encoding='utf-8', newline='').write(s2)
    return n


# 4 -- Button and what is built on it (ToolButton, DelayButton, RoundButton).
edit(c('common', 'button.dil'), [
    ('''    implicitHeight: labelHolder.implicitHeight
    minWidth:  Theme.buttonMinWidth
''', '''    // Whole dp: material's and cupertino's ToolButton, which hug what they
    // hold, were 38.75 and 37.4 high on a line of 18.75 and 21.4, and what
    // stood under one sat off the pixel (controls audit 2027-01-01g).
    implicitHeight: Math.ceil(labelHolder.implicitHeight - 0.01)
    minWidth:  Theme.buttonMinWidth
'''),
    # 11 -- an outline colour alone draws a line.
    ('''    property real  outlineWidth:       Theme.buttonOutlineWidth
''', '''    // A colour given and no width: 1 dp, where the style has none of its
    // own (every style's is 0, so `outline: "red"` alone drew nothing;
    // controls audit 2027-01-01g).
    property real  outlineWidth:       Theme.buttonOutlineWidth > 0 || Dil.colorEqual(control.outline, Theme.buttonOutline)
                                       ? Theme.buttonOutlineWidth : 1
'''),
])

# 11 -- a tint given is a tint used.
edit(c('common', 'slider.dil'), [
    ('''    property bool  tinted: false
    property color tint: "#FFFFFFFF"
''', '''    // (`tinted` follows a `tint` that is written: alone, the colour did
    // nothing; controls audit 2027-01-01g. White itself needs `tinted: true`.)
    property bool  tinted: !Dil.colorEqual(control.tint, "#FFFFFFFF")
    property color tint: "#FFFFFFFF"
'''),
])

# 5 -- the segments' hover and press: the style's StateLayer, clipped to the
# segment, so a Material segment ripples and one of a style that fades its
# hover fades, as a Button or a TabButton beside it does.
edit(c('common', 'segmented_button.dil'), [
    ('''                SegmentBackground {
                    visible: segArea.containsMouse && !seg.chosen && control.enabled
                    anchors.fill: parent
                    veil: true
                    cornerRadius: control.cornerRadius
                    leftEnd: seg.leftEnd
                    rightEnd: seg.rightEnd
                    // The label's ink at the style's hover strength: the
                    // flat checked fill it used to borrow is clear in some
                    // styles (materialp), and nothing showed (controls
                    // review 2026-12-25). Held, that and the style's press.
                    fill: Dil.alpha(Theme.buttonTextColor, segArea.pressed
                                    ? Theme.hoveredOpacity + Theme.pressedOpacity : Theme.hoveredOpacity)
                }
''', '''                //
                // The style's StateLayer, as every other button's: it was a
                // veil of this control's own that neither rippled nor faded
                // where the style's buttons do (controls audit 2027-01-01g).
                // A layer is round on every corner, so one at the row's end
                // is made twice the segment's width, toward the row's middle,
                // and cut there by the box (a corner's width more would do,
                // but a width worked out from the row's height is a layout
                // cycle); where the
                // style's chosen segment is a key standing clear of the rim
                // (Theme.segmentKeyInset, neu) it is that key's shape.
                readonly property bool dil_whole: Theme.segmentKeyInset > 0 || (seg.leftEnd && seg.rightEnd)
                readonly property real dil_over: seg.dil_whole || !(seg.leftEnd || seg.rightEnd) ? 0 : seg.width
                property real dil_px: 0
                property real dil_py: 0
                Item {
                    visible: !seg.chosen && control.enabled
                    anchors.fill: parent
                    anchors.margins: Theme.segmentKeyInset
                    clip: true
                    StateLayer {
                        anchors.fill: parent
                        anchors.leftMargin: seg.rightEnd && seg.dil_over > 0 ? -seg.dil_over : 0
                        anchors.rightMargin: seg.leftEnd && seg.dil_over > 0 ? -seg.dil_over : 0
                        ink: Theme.buttonTextColor
                        cornerRadius: Theme.segmentKeyInset > 0 ? Math.max(0, control.cornerRadius - Theme.segmentKeyInset)
                                    : seg.leftEnd || seg.rightEnd ? control.cornerRadius : 0
                        pressed: segArea.pressed
                        hovered: segArea.containsMouse
                        pressX: seg.dil_px - Theme.segmentKeyInset + (seg.rightEnd ? seg.dil_over : 0)
                        pressY: seg.dil_py - Theme.segmentKeyInset
                    }
                }
'''),
    ('''                    onClicked: {
                        if !Dil.platform.isMobile { control.forceActiveFocus() }
                        control.dil_choose(index)
                    }
''', '''                    onPressed: {
                        seg.dil_px = x
                        seg.dil_py = y
                    }
                    onClicked: {
                        if !Dil.platform.isMobile { control.forceActiveFocus() }
                        control.dil_choose(index)
                    }
'''),
])
for st in ALL:
    sub(c(st, 'theme.dil'), r'(    property color +segmentOutline:[^\r\n]*(\r?\n))',
        lambda m: m.group(1) + '    // How far the chosen segment (and the hover over another) stands in\n'.replace('\n', m.group(2))
        + '    // from the row\'s rim: 0 where it is part of the row.\n'.replace('\n', m.group(2))
        + ('    property real   segmentKeyInset:            %s\n' % ('3' if st == 'neu' else '0')).replace('\n', m.group(2)),
        expect=1)

# 6 -- a disabled button is handed the screen's own disabled fill, when it
# wrote one: fluent and cupertino drew the style's whatever came.
edit(c('fluent', 'button_background.dil'), [
    ('''    readonly property color shownFill:
        !art.active ? (art.subtle ? "#00000000" : art.checked && !art.flat ? art.fill
                       : art.solid ? Theme.accentFillDisabled : Theme.controlFillDisabled)
''', '''    // A fill that is not the one a disabled button is handed by the style
    // is the screen's own (Button.disabledBackground), and is drawn: it was
    // replaced by the style's here (controls audit 2027-01-01g).
    readonly property bool ownDisabled: !art.active && !art.checked
        && !Dil.colorEqual(art.fill, art.flat ? Theme.flatButtonColor : Theme.disabledButtonColor)
    readonly property color shownFill:
        !art.active ? (art.subtle ? "#00000000" : (art.checked && !art.flat) || art.ownDisabled ? art.fill
                       : art.solid ? Theme.accentFillDisabled : Theme.controlFillDisabled)
'''),
])
edit(c('cupertino', 'button_background.dil'), [
    ('''    readonly property color shownFill:
        art.subtle ? "#00000000"
        : !art.active ? (art.checked && !art.flat ? art.fill : art.solid ? Theme.fillPrimary : Theme.tintedFillDisabled)
''', '''    // A fill that is not the one a disabled button is handed by the style
    // is the screen's own (Button.disabledBackground), and is drawn: it was
    // replaced by the style's here (controls audit 2027-01-01g).
    readonly property bool ownDisabled: !art.active && !art.checked
        && !Dil.colorEqual(art.fill, art.flat ? Theme.flatButtonColor : Theme.disabledButtonColor)
    readonly property color shownFill:
        art.subtle ? "#00000000"
        : !art.active ? ((art.checked && !art.flat) || art.ownDisabled ? art.fill
                         : art.solid ? Theme.fillPrimary : Theme.tintedFillDisabled)
'''),
])

# 7 -- a background of the screen's own is a box of its own in the outlined look too.
edit(c('common', 'spin_box.dil'), [
    ('''    // A box of its own, where a screen gives `background` or `cornerRadius`
    // (not in the outlined look, which has no fill to give).
    readonly property bool dil_ownBox: !control.outlined
        && (!Dil.colorEqual(control.background, Theme.spinBoxColor) || control.cornerRadius != Theme.smallRadius)
''', '''    // A box of its own, where a screen gives `background` or `cornerRadius`.
    // A `background` in the outlined look too: that look has no fill of its
    // own to replace, and the colour was dropped in the five styles that
    // have it (controls audit 2027-01-01g; under the style's box it showed
    // only at the corners of one that is not see-through, neu's). A
    // `cornerRadius` alone is not the outlined look's to take.
    readonly property bool dil_ownBox: !Dil.colorEqual(control.background, Theme.spinBoxColor)
        || (!control.outlined && control.cornerRadius != Theme.smallRadius)
'''),
])

# 8 -- the sizes written bare, as a line's height, go through the function
# that keeps a line's height what it draws with FONT_SIZES em too: the nav
# bar's, the badge's, the pickers' and the app bar's titles were the only ones
# that changed their glyphs with the app's setting. material2 and materialp
# read every size as the em themselves, whatever the app says: nothing to do.
RAW = (r'(property real +(?:navLabelFontSize|navLabelSelectedFontSize|navBadgeFontSize|appBarSmallTitleSize|'
       r'appBarMediumTitleSize|appBarLargeTitleSize|timePickerDisplayFontSize|timePickerNumberFontSize|'
       r'datePickerFontSize|datePickerHeadlineFontSize): +)([0-9.]+sp)')
LINE_FN = '''
    // A size written as the height of its line, which is how the sizes below
    // that are not of the type scale were measured (the navigation bar's, a
    // badge's, the pickers', the app bar's titles): itself, or with an app
    // built with FONT_SIZES em the em that draws the same glyphs
    // (dil::font::style_px). Written bare they changed with the app's
    // setting while the rest of the style did not (controls audit 2027-01-01g).
    function lineSize(px: real) -> real reads() native {
        return dil::font::style_px((float)px);
    }
'''
for st, fn in (('simple', 'textSize'), ('fluent', 'textSize'), ('neu', 'textSize'),
               ('material', 'lineSize'), ('materialyou', 'lineSize'), ('cupertino', 'lineSize')):
    p = c(st, 'theme.dil')
    sub(p, RAW, lambda m: m.group(1) + fn + '(' + m.group(2) + ')', expect=10)
    if fn == 'lineSize':
        s = open(p, encoding='utf-8', newline='').read()
        eol = '\r\n' if '\r\n' in s else '\n'
        m = re.search(r'    function textSize\(px: real\) -> real reads\(\) native \{\r?\n[^\r\n]*\r?\n    \}\r?\n', s)
        assert m, p
        s = s[:m.end()] + LINE_FN.replace('\n', eol) + s[m.end():]
        open(p, 'w', encoding='utf-8', newline='').write(s)

# 9 -- SightProbe, and the five that move by themselves.
probe = c('common', 'sight_probe.dil')
open(probe, 'w', encoding='utf-8', newline='').write('''// SightProbe -- whether any of what it is written in can be seen: shown, not
// faded to nothing, and not wholly outside what clips it or outside its
// window (dil::sight, dil.h).
//
//     SightProbe { id: sight }
//     NumberAnimation on sweep { running: art.indeterminate && art.visible && sight.seen }
//
// `visible` says the first of those only. A control that moves by itself
// -- BusyIndicator, LoadingIndicator, an indeterminate ProgressBar, a
// Skeleton -- went on asking for sixty frames a second on a SwipeView's page
// that was not the one up, scrolled out of a list, or in a box of opacity 0
// (controls audit 2027-01-01g). It fills what holds it, draws nothing and
// takes no press.

SightProbe : Item {
    id: probe

    property bool seen: true

    anchors.fill: parent
    Accessible.ignored: true

    function dil_watch() native {
        dil::sight::watch(&self.root(), +[](void* s_, bool seen_) {
            static_cast<decltype(&self)>(s_)->set_seen(seen_);
        }, &self);
    }
    Component.onCompleted: { probe.dil_watch() }
    Component.onDestruction: native {
        dil::sight::forget(&self);
    }
}
'''.replace('\n', '\r\n'))

edit(c('common', 'busy_indicator.dil'), [
    ('''    slot contentItem: spinnerHolder
''', '''    slot contentItem: spinnerHolder

    // Turning only where it can be seen (SightProbe).
    SightProbe { id: sight }
'''),
    ('            running: control.running && control.visible\n', '            running: control.running && control.visible && sight.seen\n'),
])
edit(c('common', 'loading_indicator.dil'), [
    ('''    readonly property bool dil_spinning: control.running && control.visible
''', '''    readonly property bool dil_spinning: control.running && control.visible && sight.seen
    // (only where it can be seen: SightProbe)
    SightProbe { id: sight }
'''),
])
edit(c('common', 'skeleton.dil'), [
    ('''    readonly property bool dil_animating: control.running && control.visible && control.animation != "none"
''', '''    readonly property bool dil_animating: control.running && control.visible && sight.seen && control.animation != "none"
    // (only where it can be seen: SightProbe)
    SightProbe { id: sight }
'''),
])
for st in ('common', 'materialyou', 'neu'):
    edit(c(st, 'progress_track.dil'), [
        ('''    property real sweep: 0
    NumberAnimation on sweep {
        running: art.indeterminate && art.visible
''', '''    property real sweep: 0
    // (only where it can be seen: SightProbe)
    SightProbe { id: sight }
    NumberAnimation on sweep {
        running: art.indeterminate && art.visible && sight.seen
'''),
    ])
edit(c('materialyou', 'progress_track.dil'), [
    ('        running: art.wavy && art.visible && !Theme.reduceMotion',
     '        running: art.wavy && art.visible && sight.seen && !Theme.reduceMotion'),
])

# 12 -- a finger on a dial that is pointed at: the drag is the dial's when it
# goes round, and the page's when it goes along the radius.
edit(c('common', 'dial.dil'), [
    ('''    property bool dil_tracked: false
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: control.hoverEnabled
        // Either way past the slop, the dial keeps the finger: kept from a list
        // around it on the move that gets there, which the list hears first.
        keepAxis: Drag.XAndYAxis
        onPressed: {
            control.dil_taken = false
            area.preventStealing = false
''', '''    property bool dil_tracked: false
    // A finger on a dial that is pointed at turns it by going round, not by
    // going in or out along the radius -- and along the radius is how a page
    // around the dial is scrolled from its top, its foot or its middle: up
    // from the middle moved neither the dial nor the page (controls audit
    // 2027-01-01g). So the axis kept from a list around it is the one
    // across the radius where the finger landed: sideways at the top, the
    // foot and the middle, up and down at the sides, and both on the
    // diagonals, where going round is both. Only what a list may take
    // changes: with none around, or one that does not move that way, the
    // drag is the dial's past the slop in any direction, as it always was.
    property int  dil_axis: Drag.XAndYAxis
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: control.hoverEnabled
        // Past the slop, the dial keeps the finger: kept from a list around
        // it on the move that gets there, which the list hears first. Either
        // way for a mouse and the modes that are dragged; see dil_axis.
        keepAxis: control.dil_axis
        onPressed: {
            control.dil_taken = false
            area.preventStealing = false
            control.dil_axis = Drag.XAndYAxis
            if !area.pressedByMouse && control.inputMode == Dial.Circular {
                let dx: real = Math.abs(x - control.width * 0.5)
                let dy: real = Math.abs(y - control.height * 0.5)
                let near: bool = Math.sqrt(dx * dx + dy * dy) <= Math.min(control.width, control.height) * 0.125
                control.dil_axis = near || dx * 2 <= dy ? Drag.XAxis
                                 : dy * 2 <= dx ? Drag.YAxis : Drag.XAndYAxis
            }
'''),
])
print('ok')
