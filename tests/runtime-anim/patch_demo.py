# The demo screen gets v2.5: an animated colour, two states with transitions,
# a component property that follows them, and a Button that assigns one.
import io
p = 'ui/main_screen.dil'
s = io.open(p, encoding='utf-8').read()
def rep(old, new):
    global s
    assert s.count(old) == 1, repr(old[:50])
    s = s.replace(old, new, 1)
rep('''// The DIL demo screen.
//
''', '''// The DIL demo screen.
//
// v2.5: animation, states and transitions. The band's colour animates whenever
// `warm` flips it; a Button assigns the `open` state, which opens a drawer with
// one curve and closes it with another; `ringing` follows `alarm` (tap the
// grid's alarm cell), and because it has a `when` it outranks `open`.
//
''')
rep('''            id: band
            width: 64
            color: root.accent
''', '''            id: band
            width: 64
            color: root.accent
            animate color { duration: 300ms; easing: ease-out }
''')
rep('''\n    Timer {\n''', '''
    // v2.5: the states, and a component property that follows them.
    states [
        open : {
            drawer.height: 72
            drawer.color: "#221d38"
            in  { animate drawer.height, drawer.color { duration: 350ms; easing: ease-out } }
            out { animate drawer.height, drawer.color { duration: 200ms; easing: ease-in } }
        }
        ringing when root.alarm : {
            pulse.width: 120
            pulse.color: "#e05a5a"
        }
    ]

    property real glow: state == open ? 1 : 0
    animate glow { duration: 500ms; easing: ease-in-out }

    Timer {
''')
rep('''    // Two pills a third of the row wide, rounded by their own height, and a
''', '''    // v2.5: the Button assigns a state; the pulse follows `alarm`.
    HorizontalLayout {
        height: 36
        spacing: 8

        Button {
            text: state == open ? "Close" : "Open"
            onClicked: {
                if state == open {
                    state = base
                } else {
                    state = open
                }
            }
        }

        Rectangle {
            id: pulse
            width: 40
            height: 12
            radius: 6
            color: "#3a3a48"
            alignment: "center"
            animate width, color { duration: 600ms; easing: ease-in-out }
        }

        Text {
            stretch: 1
            text: "{state}  glow {Math.round(root.glow * 100)}%"
            color: "#7d7d88"
            pixelSize: 12
            alignment: "center"
            horizontalAlignment: "end"
        }
    }

    VerticalLayout {
        id: drawer
        height: 0
        clip: true
        color: "#15151c"
        radius: 10
        padding: 10

        Text {
            text: "A drawer: in with one curve, out with another."
            color: "#b8b8c4"
            pixelSize: 12
        }
    }

    // Two pills a third of the row wide, rounded by their own height, and a
''')
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('demo patched')
