"""Controls review 2026-12-25e: what the first build said (a handler in a block
needs an element round it; a component's font is its own to hand on). Run once."""
from edit_lib import sub, report
C = "dil/controls/common/"
sub(C + "wheel_steps.dil", """    if wheel.listens {
        WheelHandler {
            onWheel: {
                let n: real = deltaY != 0 ? deltaY : deltaX
                wheel.turned(n, wheel.steps(n))
            }
        }
    }
""", """    if wheel.listens {
        Item {
            anchors.fill: parent
            WheelHandler {
                onWheel: {
                    let n: real = deltaY != 0 ? deltaY : deltaX
                    wheel.turned(n, wheel.steps(n))
                }
            }
        }
    }
""")
sub(C + "widest_line.dil", """//     WidestLine { id: widest; candidates: control.model; font.pixelSize: control.fontSize }
//     implicitWidth: widest.implicitWidth + 24
""", """//     WidestLine { id: widest; candidates: control.model; fontSize: control.fontSize }
//     implicitWidth: widest.implicitWidth + 24
""")
sub(C + "widest_line.dil", """WidestLine : Text {
    id: line

    property list<string> candidates: []
    property bool measuring: true

    visible: false
    text: line.measuring ? line.dil_lines() : ""
""", """WidestLine : Item {
    id: line

    property list<string> candidates: []
    property bool measuring: true
    // The face the control draws its texts in.
    property real   fontSize: Theme.fontSize
    property string fontFamily: ""
    property int    fontWeight: 0
    property bool   fontItalic: false
    property string fontCapitalization: "MixedCase"

    // Nothing to see, and no room taken: `implicitWidth` is the answer.
    visible: false
    width: 0
    height: 0
    implicitWidth: measure.implicitWidth

    Text {
        id: measure
        text: line.measuring ? line.dil_lines() : ""
        font.pixelSize: line.fontSize
        font.family: line.fontFamily
        font.weight: line.fontWeight
        font.italic: line.fontItalic
        font.capitalization: line.fontCapitalization
    }
""")
sub(C + "combo_box.dil", """        measuring: !Theme.comboBoxFillsWidth
        font.pixelSize: control.font_pixelSize
        font.family: control.font_family
        font.weight: control.dil_shownWeight
        font.italic: control.font_italic
        font.capitalization: control.font_capitalization
""", """        measuring: !Theme.comboBoxFillsWidth
        fontSize: control.font_pixelSize
        fontFamily: control.font_family
        fontWeight: control.dil_shownWeight
        fontItalic: control.font_italic
        fontCapitalization: control.font_capitalization
""")
sub(C + "tumbler.dil", """        candidates: control.model
        font.pixelSize: control.fontSize
""", """        candidates: control.model
        fontSize: control.fontSize
""")
report()
