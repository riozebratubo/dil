# Eighth controls audit (2027-01-01), fixes 1-4: a BottomSheet's first
# opening slides; materialyou's buttons morph only for a press; CheckBox and
# RadioButton line up and are a touch target high; whole-dp implicit heights.
#
#     python tools/controls-audit/fix_0101e_a.py
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

C = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'dil', 'controls')


def c(*p):
    return os.path.join(C, *p)


# 1 -- the sheet has no height of its own until it first takes the overlay:
# open() slid to a detent of 0 and the refit that followed wrote the real
# height straight in.
edit(c('common', 'bottom_sheet.dil'), [
    ('''    property int dil_at: -1   // the detent it rests at, or is heading for
''', '''    property int dil_at: -1   // the detent it rests at, or is heading for
    // Told to open before it had any room to open into (it has no height of
    // its own until it first takes the overlay): the refit that brings the
    // room slides to the detent instead of writing it. The first open() of
    // every sheet jumped to its height in one frame (controls audit
    // 2027-01-01g).
    property bool dil_owesSlide: false
'''),
    ('''        if n >= 0 || control.sheetHeight > 0.5 { control.dil_hold() }
        control.dil_slideTo(n < 0 ? 0 : control.detentHeight(n))
''', '''        if n >= 0 || control.sheetHeight > 0.5 { control.dil_hold() }
        control.dil_owesSlide = n >= 0 && control.detentHeight(n) < 0.5
        control.dil_slideTo(n < 0 ? 0 : control.detentHeight(n))
'''),
    ('''            if slide.running {
                control.dil_slideTo(control.detentHeight(control.dil_at))
            } else {
''', '''            if slide.running || control.dil_owesSlide {
                if control.detentHeight(control.dil_at) >= 0.5 { control.dil_owesSlide = false }
                control.dil_slideTo(control.detentHeight(control.dil_at))
            } else {
'''),
])

# 2 -- the Behavior was on the radius itself, so a radius that arrived after
# the art was made (a DelayButton's, a ToolButton's that follows its height)
# was animated to: the button started square and grew round.
edit(c('materialyou', 'button_background.dil'), [
    ('''    property real shownRadius: art.pressed && art.active
                               ? Math.min(art.cornerRadius, Math.min(art.width, art.height) * 0.5) * Theme.buttonPressedShape
                               : art.cornerRadius
    Behavior on shownRadius {
        NumberAnimation { duration: Theme.motionFastSpatial; easing.type: Easing.OutBack; easing.overshoot: 0.8 }
    }
    // Never past a pill, and never below square, whatever the overshoot does.
    readonly property real r: Math.max(0, Math.min(art.shownRadius, Math.min(art.width, art.height) * 0.5))
''', '''    // The press is what moves, not the radius: with the Behavior on the
    // radius, one that arrived after the art was made (a DelayButton's, a
    // ToolButton's that follows its height) was animated to, and the button
    // started square and grew round on every screen (controls audit
    // 2027-01-01g).
    property real squeeze: art.pressed && art.active ? Theme.buttonPressedShape : 1
    Behavior on squeeze {
        NumberAnimation { duration: Theme.motionFastSpatial; easing.type: Easing.OutBack; easing.overshoot: 0.8 }
    }
    readonly property real shownRadius: Math.min(art.cornerRadius, Math.min(art.width, art.height) * 0.5) * art.squeeze
    // Never past a pill, and never below square, whatever the overshoot does.
    readonly property real r: Math.max(0, Math.min(art.shownRadius, Math.min(art.width, art.height) * 0.5))
'''),
])

# 3, 4 -- CheckBox: the room above and below from a line of the label when
# that is the taller (Material's 18.75 line on an 18 box made it 48.8 high).
MEASURE = '''
    // One line of the label, for the room above and below: where the line
    // is taller than the indicator (Material's 18.75 on an 18 dp box) the
    // control came out a fraction over its touch target, 48.8, and a
    // RadioButton beside it 48 (controls audit 2027-01-01g).
    Text {
        id: lineMeasure
        visible: false
        text: "Ag"
        font.pixelSize: control.font_pixelSize
        font.family: control.font_family
    }
'''
edit(c('common', 'check_box.dil'), [
    ('''    topPadding:    control.verticalPadding >= 0 ? control.verticalPadding : (Theme.touchTarget - Theme.indicatorSize) * 0.5
    bottomPadding: control.verticalPadding >= 0 ? control.verticalPadding : (Theme.touchTarget - Theme.indicatorSize) * 0.5
''', '''    readonly property real dil_tall: Math.max(Theme.indicatorSize, lineMeasure.implicitHeight)
    topPadding:    control.verticalPadding >= 0 ? control.verticalPadding : Math.max(0, (Theme.touchTarget - control.dil_tall) * 0.5)
    bottomPadding: control.verticalPadding >= 0 ? control.verticalPadding : Math.max(0, (Theme.touchTarget - control.dil_tall) * 0.5)
'''),
    ('''    implicitHeight: Math.max(labelHolder.implicitHeight, Theme.indicatorSize) +
                    control.topPadding + control.bottomPadding
    minHeight: Theme.touchTarget
''', '''    implicitHeight: Math.ceil(Math.max(labelHolder.implicitHeight, Theme.indicatorSize) +
                              control.topPadding + control.bottomPadding - 0.01)
    minHeight: Theme.touchTarget
''' + MEASURE),
])

# RadioButton: the same, and a ring wider than the check box (20 against 18
# in material2, materialp and materialyou) sits on the box's middle with its
# label where a CheckBox's starts: it was 1 dp to the right and its label 2.
edit(c('common', 'radio_button.dil'), [
    ('''    leftPadding:   control.horizontalPadding >= 0 ? control.horizontalPadding : Theme.indicatorPadding
''', '''    // Half of what the ring is wider than a CheckBox's box: taken off the
    // room before it and off the gap after it, so the two indicators share a
    // middle and the two labels a start (controls audit 2027-01-01g).
    readonly property real dil_ringOver: Math.max(0, (Theme.radioIndicatorSize - Theme.indicatorSize) * 0.5)
    readonly property real dil_gap: Math.max(0, control.spacing - control.dil_ringOver)
    leftPadding:   control.horizontalPadding >= 0 ? control.horizontalPadding
                 : Math.max(0, Theme.indicatorPadding - control.dil_ringOver)
'''),
    ('''                 : control.dil_bare ? Theme.indicatorPadding : Theme.indicatorEndPadding
    topPadding:    control.verticalPadding >= 0 ? control.verticalPadding : (Theme.touchTarget - Theme.radioIndicatorSize) * 0.5
    bottomPadding: control.verticalPadding >= 0 ? control.verticalPadding : (Theme.touchTarget - Theme.radioIndicatorSize) * 0.5
''', '''                 : control.dil_bare ? Math.max(0, Theme.indicatorPadding - control.dil_ringOver) : Theme.indicatorEndPadding
    readonly property real dil_tall: Math.max(Theme.radioIndicatorSize, lineMeasure.implicitHeight)
    topPadding:    control.verticalPadding >= 0 ? control.verticalPadding : Math.max(0, (Theme.touchTarget - control.dil_tall) * 0.5)
    bottomPadding: control.verticalPadding >= 0 ? control.verticalPadding : Math.max(0, (Theme.touchTarget - control.dil_tall) * 0.5)
'''),
    ('''    implicitHeight: Math.max(labelHolder.implicitHeight, Theme.radioIndicatorSize) +
                    control.topPadding + control.bottomPadding
    minHeight: Theme.touchTarget
''', '''    implicitHeight: Math.ceil(Math.max(labelHolder.implicitHeight, Theme.radioIndicatorSize) +
                              control.topPadding + control.bottomPadding - 0.01)
    minHeight: Theme.touchTarget
''' + MEASURE),
])
edit(c('common', 'radio_button.dil'), [
    ('(control.dil_bare ? 0 : control.spacing)', '(control.dil_bare ? 0 : control.dil_gap)'),
], count=5)

# 4 -- a button that hugs what it holds (material's and cupertino's
# ToolButton) is a whole number of dp high: a line of 18.75 made it 38.75,
# and everything under it in a column sat off the pixel.
edit(c('common', 'abstract_button.dil'), [
    ('''    implicitHeight: control.topPadding + contentHolder.implicitHeight + control.bottomPadding
''', '''    // Whole dp (controls audit 2027-01-01g: a line of 18.75 made a
    // ToolButton 38.75 high, and what stood under it sat off the pixel).
    implicitHeight: Math.ceil(control.topPadding + contentHolder.implicitHeight + control.bottomPadding - 0.01)
'''),
])
print('ok')
