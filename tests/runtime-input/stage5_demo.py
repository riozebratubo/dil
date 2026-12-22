# v6 stage 5, the demo: a text card at the top of the v6 page's outer list -- a
# plain field, a digits field with an IntValidator, a code field with a pattern
# dilc compiled, and a password field.
#
#   python tests/runtime-input/stage5_demo.py
from patchlib import patch

FIELD = '''                        Rectangle {{
{size}                            height: 40
                            radius: 6
                            color: {id}.activeFocus ? "#2f2a4a" : "#24242e"
                            TextInput {{
                                id: {id}
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                anchors.topMargin: 11
                                pixelSize: 16
                                clip: true
{extra}                                onAccepted: {{ root.textAccepts += 1 }}
                            }}
                        }}
'''

name_field = FIELD.format(
    id='textName', size='                            Layout.fillWidth: true\n',
    extra='                                color: "#e8e8f0"\n'
          '                                placeholderText: "Type here"\n')
pin_field = FIELD.format(
    id='textPin', size='                            width: 110\n',
    extra='                                color: acceptableInput ? "#e8e8f0" : "#e0a030"\n'
          '                                placeholderText: "0-9999"\n'
          '                                inputMethodHints: Dil.ImhDigitsOnly\n'
          '                                validator: IntValidator { bottom: 0; top: 9999 }\n')
code_field = FIELD.format(
    id='textCode', size='                            Layout.fillWidth: true\n',
    extra='                                color: acceptableInput ? "#e8e8f0" : "#e0a030"\n'
          '                                placeholderText: "AB-123"\n'
          '                                inputMethodHints: Dil.ImhPreferUppercase | Dil.ImhNoPredictiveText\n'
          '                                validator: RegularExpressionValidator { regularExpression: /[A-Z]{2}-\\d{3}/ }\n')
pass_field = FIELD.format(
    id='textPass', size='                            width: 140\n',
    extra='                                color: "#e8e8f0"\n'
          '                                placeholderText: "Password"\n'
          '                                echoMode: TextInput.Password\n')

CARD = '''                    // Stage 5: text. A tap gives a field focus and brings up the input
                    // method. The digits field takes 0 to 9999, the code field the
                    // pattern dilc compiled, and the password field shows dots.
                    Text {
                        text: "typed {textName.text} ({textName.length}), pin {textPin.acceptableInput}, code {textCode.acceptableInput}, accepted {root.textAccepts}"
                        color: "#7d7d88"
                        pixelSize: 12
                        wrap: true
                    }
                    RowLayout {
                        spacing: 8
''' + name_field + pin_field + '''                    }
                    RowLayout {
                        spacing: 8
''' + code_field + pass_field + '''                    }

'''

patch('ui/main_screen.dil', [
    ("    property bool catchKeys:  false\n",
     "    property bool catchKeys:  false\n"
     "\n"
     "    // v6 stage 5: how often a text field's input was accepted.\n"
     "    property int  textAccepts: 0\n"),

    ('                    Text { text: "the outer list"; color: "#8e8e99"; pixelSize: 12 }\n',
     '                    Text { text: "the outer list"; color: "#8e8e99"; pixelSize: 12 }\n'
     '\n' + CARD),
])
