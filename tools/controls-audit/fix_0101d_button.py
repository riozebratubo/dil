# Seventh audit's fixes (2027-01-01): a Button with an icon beside its label
# as tall as one without (simple and neu: 38 dp beside 36, the 18 dp icon
# standing on the 16 dp line's paddings).
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

C = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'dil', 'controls', 'common')

edit(os.path.join(C, 'button.dil'), [(
    """        leftPadding: control.leftPadding
        rightPadding: control.rightPadding
        topPadding: control.topPadding
        bottomPadding: control.bottomPadding
        IconLabel {
            text: control.text
""",
    """        leftPadding: control.leftPadding
        rightPadding: control.rightPadding
        topPadding: Math.max(Math.min(4, control.topPadding), control.topPadding - control.dil_iconOver * 0.5)
        bottomPadding: Math.max(Math.min(4, control.bottomPadding), control.bottomPadding - control.dil_iconOver * 0.5)
        IconLabel {
            text: control.text
"""), (
    """    readonly property bool dil_rtlRow: control.LayoutMirroring.enabled
""",
    """    readonly property bool dil_rtlRow: control.LayoutMirroring.enabled
    // An icon taller than the label's line, beside it, takes what it is
    // taller by from the style's paddings (down to 4 dp), so a row of buttons
    // with and without icons is one height: simple's and neu's were 38 dp
    // and 36 (controls audit 2027-01-01g). Paddings a screen wrote stay, and
    // so does a button the style's own height already holds the icon in.
    readonly property real dil_iconOver: control.hasIcon && control.hasText && control.display == Display.TextBesideIcon
                                         && control.topPadding == control.contentPadding
                                         && control.bottomPadding == control.contentPadding
                                         && control.icon_height + 2 * control.contentPadding
                                            > Theme.buttonHeight + control.topInset + control.bottomInset
                                         ? Math.max(0, control.icon_height - lineMeasure.implicitHeight) : 0
    Text {
        id: lineMeasure
        visible: false
        text: "Ag"
        font.pixelSize: control.font_pixelSize
        font.family: control.font_family
    }
"""),
])
print('ok')
