# Seventh audit's fixes (2027-01-01): what a screen reader read twice.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

C = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'dil', 'controls', 'common')

WHY = "// Not read again after the %s that holds it (controls audit 2027-01-01g).\n"

edit(os.path.join(C, 'date_picker.dil'), [(
    """                        Label {
                            anchors.centerIn: parent
                            text: "{model.day}"
""",
    """                        Label {
                            anchors.centerIn: parent
                            text: "{model.day}"
                            """ + WHY % "day" + """                            Accessible.ignored: true
"""),
])

edit(os.path.join(C, 'time_picker.dil'), [(
    """                        id: amLabel
                        anchors.centerIn: parent
                        text: dTr("AM")
""",
    """                        id: amLabel
                        anchors.centerIn: parent
                        text: dTr("AM")
                        """ + WHY % "box" + """                        Accessible.ignored: true
"""), (
    """                        id: pmLabel
                        anchors.centerIn: parent
                        text: dTr("PM")
""",
    """                        id: pmLabel
                        anchors.centerIn: parent
                        text: dTr("PM")
                        Accessible.ignored: true
"""),
])

edit(os.path.join(C, 'dialog.dil'), [(
    """                // Said as a heading: what the dialog is, to a screen reader
                // that lands in it.
                Accessible.role: Accessible.Header
""",
    """                // Said as a heading: what the dialog is, to a screen reader
                // that lands in it.
                Accessible.role: Accessible.Header
                // ...once: the Dialog is named by its title, and the heading
                // said the same words again straight after (controls audit
                // 2027-01-01g).
                Accessible.ignored: true
"""),
])
print('ok')
