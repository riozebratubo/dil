# Sixth audit (2027-01-01), improvements: a ProgressBar's own colour (a Slider
# has `tint`, a BusyIndicator `color`), and a toast with something to do on it
# ("Deleted -- Undo").
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
C = os.path.join(ROOT, 'dil', 'controls')

# -- ProgressBar.color --------------------------------------------------------
TINT = ('    // The filled part in a colour of the screen\'s own (ProgressBar.color);\n'
        '    // clear, the style\'s.\n'
        '    property color tint: "#00000000"\n')
edit(os.path.join(C, 'common', 'progress_track.dil'), [
    ('    property bool wavy: false   // drawn wavy by the Material You style only\n',
     '    property bool wavy: false   // drawn wavy by the Material You style only\n' + TINT),
    ('    readonly property color fill: art.active ? Theme.trackActiveColor : Theme.disabledIndicatorColor\n',
     '    readonly property color fill: !art.active ? Theme.disabledIndicatorColor\n'
     '                                : art.tint.a > 0 ? art.tint : Theme.trackActiveColor\n'),
])
edit(os.path.join(C, 'materialyou', 'progress_track.dil'), [
    ('    property bool wavy: false\n', '    property bool wavy: false\n' + TINT),
    ('    readonly property color fill: art.active ? Theme.trackActiveColor : Dil.alpha(Theme.onSurface, 0.38)\n',
     '    readonly property color fill: !art.active ? Dil.alpha(Theme.onSurface, 0.38)\n'
     '                                : art.tint.a > 0 ? art.tint : Theme.trackActiveColor\n'),
])
edit(os.path.join(C, 'neu', 'progress_track.dil'), [
    ('    property bool wavy: false   // drawn wavy by the Material You style only\n',
     '    property bool wavy: false   // drawn wavy by the Material You style only\n' + TINT),
])
edit(os.path.join(C, 'common', 'progress_bar.dil'), [
    ('    property bool wavy: Theme.progressWavy\n',
     '''    property bool wavy: Theme.progressWavy
    // The filled part's colour; clear (the default), the style's. As a
    // Slider's `tint` and a BusyIndicator's `color`: a bar could not be told
    // "this one is the warning's" (controls audit 2027-01-01f).
    property color color: "#00000000"
'''),
    ('                wavy: control.wavy\n', '                wavy: control.wavy\n                tint: control.color\n'),
])

# -- ToastManager: an action ---------------------------------------------------
p = os.path.join(C, 'common', 'toast_manager.dil')
edit(p, [
    ('''    property bool  dismissOnTap: false
''',
     '''    property bool  dismissOnTap: false
    // A toast may carry one thing to do -- show("Deleted", Toast.Long, "Undo")
    // -- drawn as a word at its end; a tap on it says actionTriggered(action)
    // and puts the toast away (Material's snackbar; controls audit
    // 2027-01-01f). Its colour, the text's unless given.
    property color actionColor: manager.textColor
    callback actionTriggered(string action)
'''),
    ('''    property list<int>    dil_durations: []
    property string       dil_current: ""
''',
     '''    property list<int>    dil_durations: []
    property list<string> dil_actions: []
    property string       dil_current: ""
    property string       dil_currentAction: ""
'''),
    ('''    function show(text: string, duration: int = 0) {
        if text == "" {
            return
        }
        if manager.dil_current == text && manager.dil_texts.length == 0 {
''',
     '''    function show(text: string, duration: int = 0, action: string = "") {
        if text == "" {
            return
        }
        if manager.dil_current == text && manager.dil_texts.length == 0 {
            manager.dil_currentAction = action
'''),
    ('''            if duration == 1 {
                manager.dil_durations[n - 1] = 1
            }
            return
        }
        manager.dil_texts.append(text)
        manager.dil_durations.append(duration)
        if manager.dil_texts.length > manager.dil_maxWaiting && manager.dil_current != "" {
            manager.dil_texts.removeAt(0)
            manager.dil_durations.removeAt(0)
        }
''',
     '''            if duration == 1 {
                manager.dil_durations[n - 1] = 1
            }
            manager.dil_actions[n - 1] = action
            return
        }
        manager.dil_texts.append(text)
        manager.dil_durations.append(duration)
        manager.dil_actions.append(action)
        if manager.dil_texts.length > manager.dil_maxWaiting && manager.dil_current != "" {
            manager.dil_texts.removeAt(0)
            manager.dil_durations.removeAt(0)
            manager.dil_actions.removeAt(0)
        }
'''),
    ('''        manager.dil_texts.clear()
        manager.dil_durations.clear()
''',
     '''        manager.dil_texts.clear()
        manager.dil_durations.clear()
        manager.dil_actions.clear()
        manager.dil_currentAction = ""
'''),
    ('''        if manager.dil_texts.length == 0 {
            manager.dil_current = ""
            return
        }
        manager.dil_current = manager.dil_texts[0]
        holdTimer.interval = manager.dil_holdMs(manager.dil_current, manager.dil_durations[0])
        manager.dil_texts.removeAt(0)
        manager.dil_durations.removeAt(0)
''',
     '''        if manager.dil_texts.length == 0 {
            manager.dil_current = ""
            manager.dil_currentAction = ""
            return
        }
        manager.dil_current = manager.dil_texts[0]
        manager.dil_currentAction = manager.dil_actions[0]
        holdTimer.interval = manager.dil_holdMs(manager.dil_current, manager.dil_durations[0])
        manager.dil_texts.removeAt(0)
        manager.dil_durations.removeAt(0)
        manager.dil_actions.removeAt(0)
'''),
    ('''        width: Math.min(label.implicitWidth + Theme.toastPaddingX * 2, manager.dil_cap)
''',
     '''        // The action's word and the gap before it, when there is one.
        readonly property real actionRoom: manager.dil_currentAction != ""
                                           ? actionLabel.implicitWidth + Theme.toastPaddingX : 0
        width: Math.min(label.implicitWidth + bubble.actionRoom + Theme.toastPaddingX * 2, manager.dil_cap)
'''),
    ('''            id: label
            anchors.centerIn: parent
            width: Math.min(implicitWidth, manager.dil_cap - Theme.toastPaddingX * 2)
''',
     '''            id: label
            // In the middle; with an action, from the start, the action after.
            x: bubble.actionRoom > 0 ? Theme.toastPaddingX : (bubble.width - label.width) * 0.5
            y: (bubble.height - label.height) * 0.5
            width: Math.min(implicitWidth, manager.dil_cap - Theme.toastPaddingX * 2 - bubble.actionRoom)
'''),
    ('''        // Only there while asked for: a toast takes no touches otherwise.
        if manager.dismissOnTap {
''',
     '''        // The action: a word at the end, a button to a screen reader. It
        // is written after the dismissing area below would be, so it is over
        // it; its own area reaches a finger's width round the word.
        Text {
            id: actionLabel
            visible: manager.dil_currentAction != ""
            x: bubble.width - Theme.toastPaddingX - actionLabel.width
            y: (bubble.height - actionLabel.height) * 0.5
            text: manager.dil_currentAction
            color: manager.actionColor
            font.pixelSize: manager.fontSize
            font.weight: 700
            Accessible.role: "Button"
            Accessible.name: manager.dil_currentAction
        }

        // Only there while asked for: a toast takes no touches otherwise.
        if manager.dismissOnTap {
'''),
    ('''    // Shown for its time, then faded out, then the next.
''',
     '''    // The action's own area, over the bubble's end (made only while a toast
    // with one is up: a toast takes no touches otherwise).
    if manager.dil_currentAction != "" {
        MouseArea {
            x: bubble.x + bubble.width - bubble.actionRoom - Theme.toastPaddingX
            y: bubble.y
            width: bubble.actionRoom + Theme.toastPaddingX
            height: bubble.height
            onClicked: {
                if manager.dil_shown {
                    let what: string = manager.dil_currentAction
                    holdTimer.stop()
                    manager.dil_shown = false
                    fadeTimer.restart()
                    manager.actionTriggered(what)
                }
            }
        }
    }

    // Shown for its time, then faded out, then the next.
'''),
])
edit(p, [
    ('''//     Button { text: "Save"; onClicked: { save(); toasts.show("Saved", Toast.Short) } }
''',
     '''//     Button { text: "Save"; onClicked: { save(); toasts.show("Saved", Toast.Short) } }
//
// A third word is something to do on it -- toasts.show("Deleted", Toast.Long,
// "Undo") -- and `onActionTriggered` hears the tap.
'''),
])
print('progress and toast edited')
