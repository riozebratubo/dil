# Sixth audit (2027-01-01), improvements: a TimePicker with seconds (a
# TimeSpinner and a DatePicker's time have them), with an earliest and a
# latest time (a DatePicker has its dates'), and with its boxes beside the
# dial where a window is short -- a phone on its side showed half a dial and
# scrolled for the rest.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
C = os.path.join(ROOT, 'dil', 'controls', 'common')
P = os.path.join(C, 'time_picker.dil')

# The seconds' box and spin box are the minute's, word for word.
src = open(P, encoding='utf-8', newline='').read().replace('\r\n', '\n')
a = src.index('                Rectangle {\n                    id: minuteBox\n')
b = src.index('                }\n            }\n            Column {\n                visible: !control.is24Hour\n', a)
minute_box = src[a:b + len('                }\n')]
second_box = (minute_box.replace('minuteBox', 'secondBox').replace('minuteText', 'secondText')
              .replace('minuteArea', 'secondArea').replace('"minute"', '"second"')
              .replace('control.minute', 'control.second').replace('stepMinute', 'stepSecond')
              .replace('dTr("Minute")', 'dTr("Second")'))
assert 'minute' not in second_box.replace('the minute', ''), 'a minute left in the second box'
second_box = ''.join('    ' + line + '\n' if line else '\n' for line in second_box.split('\n')[:-1])

edit(P, [
    # -- what it holds -------------------------------------------------------
    ('''    property int    hour: 7
    property int    minute: 0
''',
     '''    property int    hour: 7
    property int    minute: 0
    // The seconds, picked as the minute is once `showSeconds` is on (a third
    // box, a third turn of the dial, a third box to type in): a TimeSpinner
    // and a DatePicker's time had them, this had not (controls audit
    // 2027-01-01f).
    property int    second: 0
    property bool   showSeconds: false
    // The earliest and the latest time a person can pick, to the minute: a
    // pick outside is brought to the nearer of the two, and the dial's numbers
    // outside are greyed. The latest before the earliest is a span over
    // midnight (22:00 to 06:00). Written from code, `hour` and `minute` are
    // left as they are.
    property int    minimumHour: 0
    property int    minimumMinute: 0
    property int    maximumHour: 23
    property int    maximumMinute: 59
    // The boxes beside the dial, not over it: for a window too short for the
    // two one over the other (a TimePickerDialog turns it on by itself on a
    // phone on its side, where half the dial was out of sight).
    property bool   sideBySide: false
'''),
    ('    property string mode: "hour"          // "hour" | "minute"\n',
     '    property string mode: "hour"          // "hour" | "minute" | "second"\n'),
    ('    readonly property real dil_typedRow: 2 * 144 + 32\n',
     '    readonly property real dil_typedRow: control.showSeconds ? 3 * 144 + 64 : 2 * 144 + 32\n'),
    ('    readonly property real dil_hk: Math.min(1, control.dil_k)\n',
     '    // (three boxes, with the seconds: each three quarters the size)\n'
     '    readonly property real dil_hk: Math.min(1, control.dil_k) * (control.showSeconds ? 0.72 : 1)\n'),
    ('''    readonly property real selAngle: control.mode == "hour" ? (control.hour % 12) * 30 : control.minute * 6
''',
     '''    readonly property int  dil_sixty: control.mode == "second" ? control.second : control.minute
    readonly property real selAngle: control.mode == "hour" ? (control.hour % 12) * 30 : control.dil_sixty * 6
'''),
    ('    readonly property bool onLabel: control.mode == "hour" || control.minute % 5 == 0\n',
     '    readonly property bool onLabel: control.mode == "hour" || control.dil_sixty % 5 == 0\n'),
    ('''    Accessible.description: control.shownHour() + ":" + control.pad(control.minute)
''',
     '''    Accessible.description: control.shownHour() + ":" + control.pad(control.minute)
                            + (control.showSeconds ? ":" + control.pad(control.second) : "")
'''),
    ('''            if control.mode == "hour" { control.stepHour(by) } else { control.stepMinute(by) }
''',
     '''            if control.mode == "hour" { control.stepHour(by) }
            else if control.mode == "second" { control.stepSecond(by) }
            else { control.stepMinute(by) }
'''),
    # -- picking --------------------------------------------------------------
    ('''        } else {
            control.dil_set(control.hour, Math.round(ang / 6) % 60)
        }
    }
''',
     '''        } else if control.mode == "second" {
            control.dil_setSecond(Math.round(ang / 6) % 60)
        } else {
            control.dil_set(control.hour, Math.round(ang / 6) % 60)
        }
    }

    // The span a person may pick in, in minutes of the day.
    readonly property int dil_lo: Math.max(0, Math.min(1439, control.minimumHour * 60 + control.minimumMinute))
    readonly property int dil_hi: Math.max(0, Math.min(1439, control.maximumHour * 60 + control.maximumMinute))
    readonly property bool dil_bounded: control.dil_lo > 0 || control.dil_hi < 1439
    function dil_timeAllowed(t: int) -> bool {
        if control.dil_lo <= control.dil_hi { return t >= control.dil_lo && t <= control.dil_hi }
        return t >= control.dil_lo || t <= control.dil_hi
    }
    // Any minute of hour `h`.
    function dil_hourAllowed(h: int) -> bool {
        if !control.dil_bounded { return true }
        if control.dil_timeAllowed(h * 60) || control.dil_timeAllowed(h * 60 + 59) { return true }
        // ...or a span that begins and ends inside the hour.
        return Math.floor(control.dil_lo / 60) == h || Math.floor(control.dil_hi / 60) == h
    }
    // What the dial's outer number `i` (0 to 11) stands for, as it is now.
    function dil_labelAllowed(i: int) -> bool {
        if !control.dil_bounded || control.mode == "second" { return true }
        if control.mode == "hour" {
            return control.dil_hourAllowed(control.is24Hour ? (i == 0 ? 12 : i) : i + (control.pm ? 12 : 0))
        }
        return control.dil_timeAllowed(control.hour * 60 + i * 5)
    }
    // `t` brought into the span: the nearer end, round the clock.
    function dil_bound(t: int) -> int {
        if control.dil_timeAllowed(t) { return t }
        let toLo: int = ((control.dil_lo - t) % 1440 + 1440) % 1440
        let toHi: int = ((t - control.dil_hi) % 1440 + 1440) % 1440
        return toLo <= toHi ? control.dil_lo : control.dil_hi
    }
'''),
    ('''    function dil_set(h: int, m: int) {
        if h != control.hour || m != control.minute {
            control.hour = h
            control.minute = m
            control.edited()
        }
    }
''',
     '''    function dil_set(h: int, m: int) {
        let t: int = control.dil_bound(h * 60 + m)
        let hh: int = Math.floor(t / 60)
        let mm: int = t % 60
        if hh != control.hour || mm != control.minute {
            control.hour = hh
            control.minute = mm
            control.edited()
        }
    }
    function dil_setSecond(s: int) {
        if s != control.second {
            control.second = s
            control.edited()
        }
    }
'''),
    ('''    function stepMinute(by: int) {
        control.dil_set(control.hour, ((control.minute + by) % 60 + 60) % 60)
    }
''',
     '''    function stepMinute(by: int) {
        control.dil_set(control.hour, ((control.minute + by) % 60 + 60) % 60)
    }
    function stepSecond(by: int) {
        control.dil_setSecond(((control.second + by) % 60 + 60) % 60)
    }
'''),
    ('''    onMinuteChanged: { if control.minute < 0 { control.minute = 0 } else if control.minute > 59 { control.minute = 59 } }
    Component.onCompleted: {
''',
     '''    onMinuteChanged: { if control.minute < 0 { control.minute = 0 } else if control.minute > 59 { control.minute = 59 } }
    onSecondChanged: { if control.second < 0 { control.second = 0 } else if control.second > 59 { control.second = 59 } }
    // The seconds switched off with the dial on them: back to the minute.
    onShowSecondsChanged: { if !control.showSeconds && control.mode == "second" { control.mode = "minute" } }
    Component.onCompleted: {
        if control.second < 0 { control.second = 0 } else if control.second > 59 { control.second = 59 }
'''),
    # -- the layout: the boxes and the dial in a grid of one column or two ----
    ('''    Column {
        id: body
        spacing: 20

        // ---- the time, as the two buttons ----------------------------------------
        // Dimmed while disabled, as the dial is; the keyboard's spin boxes
        // grey themselves (review 2026-12-22).
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 6
''',
     '''    Column {
        id: body
        spacing: 20

        // The boxes over the dial, or beside it (`sideBySide`): a grid of one
        // column or of two, each part in the middle of its cell. (Its parts
        // are not indented a step further, to keep their history readable.)
        Grid {
            anchors.horizontalCenter: parent.horizontalCenter
            columns: control.sideBySide ? 2 : 1
            spacing: 20
            horizontalItemAlignment: Grid.AlignHCenter
            verticalItemAlignment: Grid.AlignVCenter

        // ---- the time, as the two buttons ----------------------------------------
        // Dimmed while disabled, as the dial is; the keyboard's spin boxes
        // grey themselves (review 2026-12-22).
        Row {
            spacing: 6
'''),
    ('''        Item {
            id: dial
            anchors.horizontalCenter: parent.horizontalCenter
            width: control.dialSize
''',
     '''        Item {
            id: dial
            width: control.dialSize
'''),
    ('''        if control.inputMode == "keyboard" {
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 12
''',
     '''        if control.inputMode == "keyboard" {
        Row {
            spacing: 12
'''),
    ('''                onValueModified: { control.dil_set(control.hour, value) }
            }
        }
        }

        Button {
            visible: control.showModeToggle
''',
     '''                onValueModified: { control.dil_set(control.hour, value) }
            }
            if control.showSeconds {
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: ":"
                    fontSize: Theme.titleFontSize
                }
                SpinBox {
                    Accessible.name: dTr("Second")
                    from: 0
                    to: 59
                    value: control.second
                    editable: true
                    stacked: control.stackedInput
                    wrap: true
                    textFromValue: function(value, locale) { return control.pad(value) }
                    onValueModified: { control.dil_setSecond(value) }
                }
            }
        }
        }
        }

        Button {
            visible: control.showModeToggle
'''),
    # -- the seconds' box, after the minute's ----------------------------------
    (minute_box + '            }\n            Column {\n                visible: !control.is24Hour\n',
     minute_box + '''                if control.showSeconds {
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: ":"
                        pixelSize: Theme.timePickerDisplayFontSize * control.dil_hk
                        color: Theme.timePickerOnBoxColor
                    }
''' + second_box + '''                }
            }
            Column {
                visible: !control.is24Hour
'''),
    # -- the dial --------------------------------------------------------------
    ('''                    readonly property bool picked: control.onLabel &&
                        (control.mode == "hour" ? (!control.innerHour && control.hour % 12 == modelData)
                                                : control.minute == modelData * 5)
''',
     '''                    readonly property bool picked: control.onLabel &&
                        (control.mode == "hour" ? (!control.innerHour && control.hour % 12 == modelData)
                                                : control.dil_sixty == modelData * 5)
'''),
    ('''                    color: picked ? Theme.timePickerOnHandColor : Theme.timePickerNumberColor
''',
     '''                    color: picked ? Theme.timePickerOnHandColor
                         : control.dil_labelAllowed(modelData) ? Theme.timePickerNumberColor : Theme.disabledText
'''),
    ('''                    color: picked ? Theme.timePickerOnHandColor : Theme.timePickerInnerNumberColor
''',
     '''                    color: picked ? Theme.timePickerOnHandColor
                         : control.dil_hourAllowed(h) ? Theme.timePickerInnerNumberColor : Theme.disabledText
'''),
    ('''                        if control.mode == "hour" {
                            control.mode = "minute"
                        }
''',
     '''                        if control.mode == "hour" {
                            control.mode = "minute"
                        } else if control.mode == "minute" && control.showSeconds {
                            control.mode = "second"
                        }
'''),
])

# -- the dialog ----------------------------------------------------------------
D = os.path.join(C, 'time_picker_dialog.dil')
edit(D, [
    ('''    property int    hour: 7
    property int    minute: 0
''',
     '''    property int    hour: 7
    property int    minute: 0
    // The picker's seconds, and its earliest and latest time.
    property int    second: 0
    property bool   showSeconds: false
    property int    minimumHour: 0
    property int    minimumMinute: 0
    property int    maximumHour: 23
    property int    maximumMinute: 59
'''),
    ('''    property int dil_minuteAtOpen: 0
''',
     '''    property int dil_minuteAtOpen: 0
    property int dil_secondAtOpen: 0
'''),
    ('''            control.dil_minuteAtOpen = control.minute
            picker.hour = control.hour
            picker.minute = control.minute
''',
     '''            control.dil_minuteAtOpen = control.minute
            control.dil_secondAtOpen = control.second
            picker.hour = control.hour
            picker.minute = control.minute
            picker.second = control.second
'''),
    ('''    onMinuteChanged: { if picker.minute != control.minute { picker.minute = control.minute } }
''',
     '''    onMinuteChanged: { if picker.minute != control.minute { picker.minute = control.minute } }
    onSecondChanged: { if picker.second != control.second { picker.second = control.second } }
'''),
    ('''    readonly property real dil_dial: Math.max(152, Math.min(control.dialSize,
        Math.min(Screen.width - 2 * Theme.popupMargin - dlg.leftPadding - dlg.rightPadding - 8,
                 Screen.height - 2 * Theme.popupMargin - 300)))
''',
     '''    // A window too short for the boxes over the dial and wide enough for
    // the two side by side -- a phone on its side -- has them so: the dial
    // was half out of sight there, and scrolled for its lower numbers
    // (controls audit 2027-01-01f). The dial is then as tall as the window
    // leaves between the title and the buttons (some 170 dp of them).
    readonly property bool dil_wide: Screen.height < 560 && Screen.width >= 600
    readonly property real dil_dial: control.dil_wide
        ? Math.max(152, Math.min(control.dialSize, Screen.height - 2 * Theme.popupMargin - 170))
        : Math.max(152, Math.min(control.dialSize,
            Math.min(Screen.width - 2 * Theme.popupMargin - dlg.leftPadding - dlg.rightPadding - 8,
                     Screen.height - 2 * Theme.popupMargin - 300)))
'''),
    ('''            control.hour = control.dil_hourAtOpen
            control.minute = control.dil_minuteAtOpen
            control.rejected()
''',
     '''            control.hour = control.dil_hourAtOpen
            control.minute = control.dil_minuteAtOpen
            control.second = control.dil_secondAtOpen
            control.rejected()
'''),
    ('''                dialSize: control.dil_dial
                toggleColor: Theme.dialogButtonsFilled ? Theme.flatButtonTextColor : Theme.dialogButtonColor
                onEdited: {
                    control.hour = picker.hour
                    control.minute = picker.minute
                }
''',
     '''                dialSize: control.dil_dial
                sideBySide: control.dil_wide
                showSeconds: control.showSeconds
                minimumHour: control.minimumHour
                minimumMinute: control.minimumMinute
                maximumHour: control.maximumHour
                maximumMinute: control.maximumMinute
                toggleColor: Theme.dialogButtonsFilled ? Theme.flatButtonTextColor : Theme.dialogButtonColor
                onEdited: {
                    control.hour = picker.hour
                    control.minute = picker.minute
                    control.second = picker.second
                }
'''),
])
print('time picker edited')
