# Writes v5 stage 5's dilc cases (mirroring) into tests/runtime-layout/cases.
import sys
sys.path.insert(0, 'tests/runtime-layout')
from patchlib import write

C = 'tests/runtime-layout/cases/'

write(C + 'ok_mirroring.dil', '''// expect: ok
// v5 stage 5: LayoutMirroring on the root, handed down with childrenInherit and
// bound to a property; layoutDirection on the layouts; an anchored child under a
// Rectangle that turns mirroring off and a state that turns it on; a Row laid out
// right to left.
Screen : ColumnLayout {
    id: root
    property bool flipped: false
    LayoutMirroring.enabled: root.flipped
    LayoutMirroring.childrenInherit: true
    spacing: 8

    states [
        rtl : { card.LayoutMirroring.enabled: true }
    ]

    RowLayout {
        layoutDirection: Dil.RightToLeft
        Rectangle { width: 20; height: 20; color: "#ffffff" }
        Rectangle { width: 30; height: 20; color: "#ffffff" }
    }
    GridLayout {
        columns: 2
        layoutDirection: "rightToLeft"
        Rectangle { height: 10; color: "#ffffff" }
        Rectangle { height: 10; color: "#ffffff" }
    }
    ColumnLayout {
        layoutDirection: Dil.LeftToRight
        Rectangle { width: 20; height: 10; color: "#ffffff"; alignment: "start" }
    }
    Rectangle {
        id: card
        height: 60
        LayoutMirroring.enabled: false
        Rectangle {
            id: dot
            width: 10
            height: 10
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
        }
    }
    Row {
        layoutDirection: Dil.RightToLeft
        Rectangle { width: 10; height: 10 }
        Rectangle { width: 20; height: 10 }
    }
    Text {
        text: "{Math.round(dot.x)}"
        onClicked: {
            root.flipped = !root.flipped
            if state == rtl {
                state = base
            } else {
                state = rtl
            }
        }
    }
}
''')

write(C + 'ok_mirroring_instance.dil', '''// expect: ok
// Mirroring set on an instance, from where it is used.
Screen : ColumnLayout {
    Button { text: "mirrored"; LayoutMirroring.enabled: true; LayoutMirroring.childrenInherit: true }
}
''')

write(C + 'err_read_mirroring.dil', '''// expect: 'LayoutMirroring.enabled' cannot be read
Screen : Item {
    Rectangle { id: r; LayoutMirroring.enabled: true }
    Text { y: 20; text: "{r.LayoutMirroring.enabled}" }
}
''')

write(C + 'err_mirroring_unknown.dil', '''// expect: there is no 'LayoutMirroring.everything'
Screen : Item {
    LayoutMirroring.everything: true
}
''')

write(C + 'err_attaches_nothing.dil', '''// expect: attaches nothing; DIL's attached properties are Layout.* and LayoutMirroring.*
Screen : Item {
    Keys.enabled: true
}
''')
