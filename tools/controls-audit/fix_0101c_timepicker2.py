# After fix_0101c_timepicker.py: an `if` block holds one element, so the
# colon and the seconds' box (and the typed ones) go in a Row of their own.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
P = os.path.join(ROOT, 'dil', 'controls', 'common', 'time_picker.dil')
edit(P, [
    ('''                if control.showSeconds {
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: ":"
''',
     '''                if control.showSeconds {
                Row {
                    spacing: 6
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: ":"
'''),
    ('''                }
            }
            Column {
                visible: !control.is24Hour
''',
     '''                }
                }
            }
            Column {
                visible: !control.is24Hour
'''),
    ('''            if control.showSeconds {
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: ":"
                    fontSize: Theme.titleFontSize
                }
                SpinBox {
                    Accessible.name: dTr("Second")
''',
     '''            if control.showSeconds {
            Row {
                spacing: 12
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: ":"
                    fontSize: Theme.titleFontSize
                }
                SpinBox {
                    Accessible.name: dTr("Second")
'''),
    ('''                    onValueModified: { control.dil_setSecond(value) }
                }
            }
''',
     '''                    onValueModified: { control.dil_setSecond(value) }
                }
            }
            }
'''),
])
print('time picker rows edited')
