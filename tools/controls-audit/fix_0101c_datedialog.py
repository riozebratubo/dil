# Sixth audit (2027-01-01), improvement: a DatePickerDialog in a window too
# short for the date over the calendar (a phone on its side) has the date
# beside it and smaller days: a week and a half of the month showed, the rest
# under a scroll nothing hinted at.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
P = os.path.join(ROOT, 'dil', 'controls', 'common', 'date_picker_dialog.dil')
edit(P, [
    ('''    Dialog {
        id: dlg
        onOpened: { control.opened() }
        onClosed: { control.closed() }
        modal: control.modal
        width: Math.min(picker.implicitWidth + dlg.leftPadding + dlg.rightPadding + 8, Screen.width - 2 * Theme.popupMargin)
''',
     '''    // A window too short for the date over the calendar and wide enough for
    // the two side by side -- a phone on its side -- has them so, and days
    // as small as 30 dp: a week and a half of the month showed there
    // (controls audit 2027-01-01f). What still does not fit scrolls.
    readonly property bool dil_wide: Screen.height < 560 && Screen.width >= 600
    readonly property real dil_sideW: control.dil_wide && control.showHeadline ? 176 : 0
    readonly property real dil_cell: !control.dil_wide ? control.cellSize
        : Math.max(30, Math.min(control.cellSize, (Screen.height - 2 * Theme.popupMargin - 200) / 7))

    Dialog {
        id: dlg
        onOpened: { control.opened() }
        onClosed: { control.closed() }
        modal: control.modal
        width: Math.min(picker.implicitWidth + control.dil_sideW + dlg.leftPadding + dlg.rightPadding + 8, Screen.width - 2 * Theme.popupMargin)
'''),
    ('''            Label {
                visible: control.showHeadline
                width: picker.width
                text: control.dil_headline()
''',
     '''            Label {
                visible: control.showHeadline && !control.dil_wide
                width: picker.width
                text: control.dil_headline()
'''),
    ('''            height: Math.min(body.height, Math.max(48, Screen.height - 2 * Theme.popupMargin
                             - dlg.implicitHeaderHeight - dlg.implicitFooterHeight
                             - dlg.topPadding - dlg.bottomPadding))

        Column {
            id: body
            spacing: 4
            DatePicker {
                id: picker
                // No wider than the dialog leaves (a phone): the days shrink
                // and the time's boxes go compact rather than spill past it.
                width: Math.min(picker.implicitWidth, dlg.width - dlg.leftPadding - dlg.rightPadding - 8)
''',
     '''            height: Math.min(sides.height, Math.max(48, Screen.height - 2 * Theme.popupMargin
                             - dlg.implicitHeaderHeight - dlg.implicitFooterHeight
                             - dlg.topPadding - dlg.bottomPadding))

        // The date beside the calendar in a short window (dil_wide), over it
        // (in the header above) otherwise.
        Grid {
            id: sides
            columns: control.dil_wide ? 2 : 1
            spacing: 16
            Label {
                visible: control.dil_sideW > 0
                width: control.dil_sideW - 16
                text: control.dil_headline()
                fontSize: Theme.datePickerHeadlineFontSize
                color: Theme.datePickerHeaderColor
                wrapMode: "WordWrap"
            }
        Column {
            id: body
            spacing: 4
            DatePicker {
                id: picker
                // No wider than the dialog leaves (a phone): the days shrink
                // and the time's boxes go compact rather than spill past it.
                width: Math.min(picker.implicitWidth, dlg.width - control.dil_sideW - dlg.leftPadding - dlg.rightPadding - 8)
'''),
    ('''                cellSize: control.cellSize
                fontSize: control.fontSize
                previousMonthText: control.previousMonthText
''',
     '''                cellSize: control.dil_cell
                fontSize: control.fontSize
                previousMonthText: control.previousMonthText
'''),
    ('''                wheelEnabled: body.height <= scroller.height + 0.5
''',
     '''                wheelEnabled: sides.height <= scroller.height + 0.5
'''),
    ('''                onClicked: { control.dil_today() }
            }
        }
        }
    }
}
''',
     '''                onClicked: { control.dil_today() }
            }
        }
        }
        }
    }
}
'''),
])
print('date picker dialog edited')
