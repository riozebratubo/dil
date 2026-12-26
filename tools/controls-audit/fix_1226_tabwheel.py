"""Controls review 2026-12-25e, what was left (2026-12-26): a TabBar with
`wheelEnabled` took every turn of the wheel as a step to the next tab, a
sideways one too -- so a touchpad's sideways swipe (or a tilt wheel) over a
row of tabs wider than the bar changed the tab where it should move the row,
which is what it does with wheelEnabled off. WheelSteps can now give a
sideways turn apart (`sidewaysApart`, `sideways(notches)`), and the TabBar
moves its row by it. Run once.
"""
import os
from edit_lib import sub, report

C = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "dil", "controls", "common"))

W = os.path.join(C, "wheel_steps.dil")
sub(W, """    callback turned(notches: real, whole: int)
""", """    callback turned(notches: real, whole: int)

    // A turn that is only sideways (a touchpad's sideways swipe, a tilt wheel)
    // is a step like any other unless this is set: then it is `sideways`, as
    // it came, for a control whose row it moves (a TabBar's tabs).
    property bool sidewaysApart: false
    callback sideways(notches: real)
""")
sub(W, """                onWheel: {
                    let n: real = deltaY != 0 ? deltaY : deltaX
                    wheel.turned(n, wheel.steps(n))
                }
""", """                onWheel: {
                    if wheel.sidewaysApart && deltaY == 0 && deltaX != 0 {
                        wheel.sideways(deltaX)
                        return
                    }
                    let n: real = deltaY != 0 ? deltaY : deltaX
                    wheel.turned(n, wheel.steps(n))
                }
""")

T = os.path.join(C, "tab_bar.dil")
sub(T, """    // wheelEnabled: whether the mouse wheel over it goes to the tab before or after.
""", """    // wheelEnabled: whether the mouse wheel over it goes to the tab before or after.
    // A turn that is only sideways moves a row of tabs wider than the bar, as
    // it does with this off: it was a step too, so a touchpad's sideways
    // swipe changed the tab (controls review 2026-12-25e).
""")
sub(T, """        WheelSteps {
            anchors.fill: parent
            onTurned: { control.dil_wheel(notches, whole) }
        }
    }
""", """        WheelSteps {
            anchors.fill: parent
            sidewaysApart: control.dil_scrolls
            onTurned: { control.dil_wheel(notches, whole) }
            onSideways: { control.dil_wheelAlong(notches) }
        }
    }
    // A sideways turn: the row moved the way it turns, 80 dp a notch.
    function dil_wheelAlong(notches: real) {
        if !control.enabled || !control.dil_scrolls { return }
        let x: real = Math.min(control.dil_scrollRoom, Math.max(0, scroller.contentX - notches * 80))
        if x != scroller.contentX { scroller.contentX = x }
    }
""")
report()
