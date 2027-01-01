# Seventh audit's fixes (2027-01-01): the BottomSheet's handle before its
# content in reading (and Tab) order; a read-only field says so; a password
# field with no placeholder has a name.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

C = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'dil', 'controls', 'common')

# --- BottomSheet: the handle's block moved up before contentHolder, z: 1 ---
p = os.path.join(C, 'bottom_sheet.dil')
s = open(p, encoding='utf-8', newline='').read()
nl = '\r\n' if '\r\n' in s else '\n'
lines = s.split(nl)
start = next(i for i, l in enumerate(lines) if l.strip() == "// The handle's strip, over the top of the content.")
assert lines[start + 1].strip() == 'Item {' and lines[start + 2].strip() == 'id: handleArea'
end = start + 1
while lines[end] != '        }':
    end += 1
block = lines[start:end + 1]
del lines[start:end + 1]
if lines[start - 1].strip() == '' and lines[start].strip() == '}':
    del lines[start - 1]
at = next(i for i, l in enumerate(lines) if l.strip() == 'id: contentHolder') - 1
assert lines[at].strip() == 'Item {'
block[0:3] = [
    "        // The handle's strip, over the top of the content: written before",
    "        // it and raised, so that a screen reader and Tab come to the handle",
    "        // first, as the eye does -- it was read after the sheet's last row",
    "        // (controls audit 2027-01-01g).",
    block[1],
    block[2],
    "            z: 1",
]
lines[at:at] = block + ['']
open(p, 'w', encoding='utf-8', newline='').write(nl.join(lines))

RO = """    // Read only is said too: nothing told a screen reader the field could
    // not be typed in (controls audit 2027-01-01g).
"""
edit(os.path.join(C, 'text_field.dil'), [(
    """    Accessible.name: control.placeholderText
    // Never a masked field's real text: TalkBack would read a password aloud.
    // `invalid` is said, not only drawn (the box's colour was all there was).
    Accessible.description: control.echoMode != "Normal" ? (control.invalid ? dTr("Invalid entry") : "")
                          : control.invalid ? dTr("Invalid entry") + ". " + control.text : control.text
""",
    """    // A masked field with no placeholder has neither name nor text to say:
    // it is called a password (controls audit 2027-01-01g).
    Accessible.name: control.placeholderText != "" ? control.placeholderText
                   : control.echoMode != "Normal" ? dTr("Password") : ""
    // Never a masked field's real text: TalkBack would read a password aloud.
    // `invalid` is said, not only drawn (the box's colour was all there was).
""" + RO + """    Accessible.description: (control.readOnly ? dTr("Read only") + ". " : "")
                          + (control.echoMode != "Normal" ? (control.invalid ? dTr("Invalid entry") : "")
                             : control.invalid ? dTr("Invalid entry") + ". " + control.text : control.text)
"""),
])
edit(os.path.join(C, 'text_area.dil'), [(
    """    Accessible.description: (control.invalid ? dTr("Invalid entry") + ". " : "")
                            + (edit.length > 2000 ? control.text.slice(0, 2000) : control.text)
""",
    RO + """    Accessible.description: (control.readOnly ? dTr("Read only") + ". " : "")
                            + (control.invalid ? dTr("Invalid entry") + ". " : "")
                            + (edit.length > 2000 ? control.text.slice(0, 2000) : control.text)
"""),
])
print('ok')
