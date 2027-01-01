# Seventh audit's fixes (2027-01-01): a ComboBox's rows and a PianoKeyboard's
# keys as a screen reader is told of them; a read-only field and a password
# field; the BottomSheet's handle before its content.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

C = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'dil', 'controls', 'common')

edit(os.path.join(C, 'combo_box.dil'), [(
    """                        ItemDelegate {
                            id: comboRow
                            text: control.model[i]
""",
    """                        ItemDelegate {
                            id: comboRow
                            text: control.model[i]
                            // A row of a list to pick from, and which one is
                            // picked now: they were plain buttons, nothing
                            // said which was current (controls audit
                            // 2027-01-01g).
                            Accessible.role: Accessible.MenuItem
                            Accessible.checkable: true
                            Accessible.checked: i == control.currentIndex
"""),
])

edit(os.path.join(C, 'piano_keyboard.dil'), [(
    """            height: root.height
            color: !drawn ? "#00000000" : root.isPressed(midi) ? Theme.accent : "white"
""",
    """            height: root.height
            color: !drawn ? "#00000000" : root.isPressed(midi) ? Theme.accent : "white"
            // A key a screen reader can find and name: the keyboard was
            // nothing at all to one (controls audit 2027-01-01g). Its tap
            // lands in the key's middle, on the touch area the app put over
            // the keyboard, as a finger's does.
            Accessible.role: Accessible.Button
            Accessible.name: root.noteName(midi, true)
            Accessible.description: root.isPressed(midi) ? dTr("Pressed") : ""
            Accessible.ignored: !drawn
"""), (
    """            radius: 2
            color: root.isPressed(midi) ? Theme.accent : "#111111"
            border.color: "#000000"
""",
    """            radius: 2
            color: root.isPressed(midi) ? Theme.accent : "#111111"
            border.color: "#000000"
            Accessible.role: Accessible.Button
            Accessible.name: root.noteName(midi, true)
            Accessible.description: root.isPressed(midi) ? dTr("Pressed") : ""
"""),
])
print('ok')
