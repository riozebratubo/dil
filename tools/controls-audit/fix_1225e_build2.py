"""Controls review 2026-12-25e: the widest text is a function of a global
(common/text_lines.dil) handed to each control's own hidden Text, not a
component round that Text (which cost the ComboBox a layout pass). Run once.
"""
from edit_lib import sub, report

C = "dil/controls/common/"
sub(C + "combo_box.dil", """    WidestLine {
        id: widest
        candidates: control.model
        measuring: !Theme.comboBoxFillsWidth
        fontSize: control.font_pixelSize
        fontFamily: control.font_family
        fontWeight: control.dil_shownWeight
        fontItalic: control.font_italic
        fontCapitalization: control.font_capitalization
    }
""", """    Text {
        id: widest
        visible: false
        text: Theme.comboBoxFillsWidth ? "" : TextLines.widest(control.model)
        font.pixelSize: control.font_pixelSize
        font.family: control.font_family
        font.weight: control.dil_shownWeight
        font.italic: control.font_italic
        font.capitalization: control.font_capitalization
    }
""")
sub(C + "tumbler.dil", """    WidestLine {
        id: widest
        candidates: control.model
        fontSize: control.fontSize
    }
""", """    Text {
        id: widest
        visible: false
        text: TextLines.widest(control.model)
        font.pixelSize: control.fontSize
    }
""")
report()
