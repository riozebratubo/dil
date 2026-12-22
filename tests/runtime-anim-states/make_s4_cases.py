#!/usr/bin/env python3
"""Writes v8 stage 4's cases into tests/runtime-anim-states/cases/: positioner transitions,
AnchorAnimation and ParentAnimation.

    python tests/runtime-anim-states/make_s4_cases.py
"""
import os

HERE = os.path.dirname(os.path.abspath(__file__))

CASES = {
"ok_view_transitions.dil": '''// expect: ok
// v8 stage 4: add, move and populate on each positioner, ViewTransition.* in
// their animations' values, a PropertyAction, a RotationAnimation and a
// PropertyAnimation; and a positioner root with states, whose transitions are
// its states' and whose add is its own.
Lists : Column {
    id: root
    property int count: 3
    spacing: 4

    Row {
        id: row
        spacing: 8
        add: Transition {
            id: rowAdd
            SequentialAnimation {
                PauseAnimation { duration: ViewTransition.index * 20 }
                NumberAnimation {
                    properties: "x"
                    from: ViewTransition.destination.x + 100
                    duration: 300 + ViewTransition.targetIndexes.length * 10
                    easing.type: Easing.OutBack
                }
            }
            NumberAnimation { property: "opacity"; from: 0; duration: 300 }
        }
        move: Transition {
            NumberAnimation { properties: "x,y"; duration: 400; easing.type: Easing.OutBounce }
            RotationAnimation { from: -10; duration: 400; direction: RotationAnimation.Shortest }
        }
        populate: Transition {
            PropertyAction { property: "scale"; value: 0.5 }
            PropertyAnimation { property: "scale"; to: 1; duration: 200 }
        }
        for i in 0..root.count {
            Rectangle { width: 40; height: 40; color: "#5a9ae0" }
        }
        Rectangle { id: last; width: 20; height: 20 }
    }

    Column {
        move: Transition { NumberAnimation { duration: 200 } }
        Rectangle { width: 10; height: 10; visible: root.count > 3 }
        Rectangle { width: 10; height: 10 }
    }

    Flow {
        add: Transition { NumberAnimation { properties: "y"; from: -20 } }
        Rectangle { width: 30; height: 10 }
    }

    Grid {
        columns: 2
        populate: Transition { NumberAnimation { properties: "opacity, scale"; from: 0; duration: 150 } }
        Rectangle { width: 10; height: 10 }
        Rectangle { width: 10; height: 10 }
    }

    Text { text: "last at {last.x}" }

    states: [ State { name: "big"; PropertyChanges { target: last; width: 40 } } ]
    transitions: [ Transition { NumberAnimation { properties: "width"; duration: 100 } } ]
    add: Transition { NumberAnimation { properties: "x"; from: 50 } }

    Rectangle {
        width: 30
        height: 30
        onClicked: {
            root.count += 1
            if root.state == "big" { root.state = "" } else { root.state = "big" }
        }
    }
}
''',

"ok_anchor_parent_anim.dil": '''// expect: ok
// v8 stage 4: AnchorAnimation, on everything the states anchor anew and on
// `targets`; ParentAnimation with `via` and a `target`, holding the animations
// that move x and y, in a reversible transition and in a StateGroup's.
Moves : Item {
    id: root
    property bool swapped: false

    Rectangle { id: stage; width: 400; height: 400 }
    Rectangle { id: dock; x: 200; y: 200; width: 100; height: 100 }
    Rectangle { id: home; x: 10; y: 200; width: 100; height: 100
        Rectangle { id: chip; x: 10; y: 10; width: 20; height: 20 }
    }
    Rectangle { id: tag; y: 100; width: 30; height: 10; anchors.left: parent.left }
    Rectangle { id: rider; y: 120; width: 10; height: 10; anchors.left: tag.right }
    Rectangle { id: flag; y: 140; width: 30; height: 10; anchors.left: parent.left }
    Rectangle { id: pin; x: 5; y: 5; width: 5; height: 5 }

    states: [
        State {
            name: "moved"
            AnchorChanges { target: tag; anchors.left: undefined; anchors.right: parent.right }
            AnchorChanges { target: flag; anchors.left: undefined; anchors.horizontalCenter: parent.horizontalCenter }
            ParentChange { target: chip; parent: dock; x: 5; y: 5 }
        }
    ]
    transitions: [
        Transition {
            from: ""
            to: "moved"
            reversible: true
            SequentialAnimation {
                AnchorAnimation { duration: 300; easing.type: Easing.InOutQuad }
                ParentAnimation {
                    target: chip
                    via: stage
                    NumberAnimation { properties: "x,y"; duration: 300 }
                }
            }
        }
    ]

    StateGroup {
        id: side
        states: [
            State {
                name: "right"
                AnchorChanges { target: rider; anchors.left: undefined; anchors.right: parent.right }
                ParentChange { target: pin; parent: home }
            }
        ]
        transitions: [
            Transition {
                AnchorAnimation { targets: [rider]; duration: 200 }
                ParentAnimation { NumberAnimation { properties: "x"; duration: 200 } }
            }
        ]
    }

    Rectangle {
        y: 300
        width: 40
        height: 40
        onClicked: {
            if root.state == "moved" { root.state = "" } else { root.state = "moved" }
            if side.state == "right" { side.state = "" } else { side.state = "right" }
        }
    }
}
''',

"err_view_not_positioner.dil": '''// expect: 'add' is a transition a Row, a Column, a Flow or a Grid plays
Screen : Item {
    Rectangle { add: Transition { NumberAnimation { duration: 100 } } }
}
''',

"err_view_not_transition.dil": '''// expect: 'move' takes a Transition, not a NumberAnimation
Screen : Row {
    move: NumberAnimation { duration: 100 }
    Rectangle { width: 10; height: 10 }
}
''',

"err_view_twice.dil": '''// expect: 'add' is given twice
Screen : Row {
    add: Transition { NumberAnimation { duration: 100 } }
    add: Transition { NumberAnimation { duration: 200 } }
    Rectangle { width: 10; height: 10 }
}
''',

"err_view_spring.dil": '''// expect: is played again from its start for each item it moves
Screen : Row {
    move: Transition { SpringAnimation { spring: 2 } }
    Rectangle { width: 10; height: 10 }
}
''',

"err_view_target.dil": '''// expect: moves the item being placed; it names no target
Screen : Row {
    move: Transition { NumberAnimation { target: box; property: "x"; duration: 100 } }
    Rectangle { id: box; width: 10; height: 10 }
}
''',

"err_view_property.dil": '''// expect: moves an item's x, y, opacity, scale and rotation, not 'width'
Screen : Row {
    add: Transition { NumberAnimation { properties: "x, width"; duration: 100 } }
    Rectangle { width: 10; height: 10 }
}
''',

"err_view_from.dil": '''// expect: a positioner's transition answers every item it moves; it has no 'from'
Screen : Row {
    add: Transition { from: "*"; NumberAnimation { duration: 100 } }
    Rectangle { width: 10; height: 10 }
}
''',

"err_view_handler.dil": '''// expect: nothing in it has handlers
Screen : Row {
    property int n: 0
    add: Transition { NumberAnimation { duration: 100; onStarted: { root.n += 1 } } }
    Rectangle { width: 10; height: 10 }
}
''',

"err_view_read_outside.dil": '''// expect: ViewTransition.index is read in the properties of the animations in a positioner's
Screen : Row {
    Rectangle { width: ViewTransition.index; height: 10 }
}
''',

"err_view_item.dil": '''// expect: ViewTransition.item is an item, which a value in DIL cannot hold
Screen : Row {
    add: Transition { NumberAnimation { duration: ViewTransition.item } }
    Rectangle { width: 10; height: 10 }
}
''',

"err_view_member.dil": '''// expect: ViewTransition has index, destination and targetIndexes, not 'count'
Screen : Row {
    add: Transition { NumberAnimation { duration: ViewTransition.count } }
    Rectangle { width: 10; height: 10 }
}
''',

"err_view_action_property.dil": '''// expect: a PropertyAction in a positioner's transition names what it sets
Screen : Row {
    add: Transition { PropertyAction { value: 1 } }
    Rectangle { width: 10; height: 10 }
}
''',

"err_view_start.dil": '''// expect: a positioner's transition runs when the positioner moves an item
Screen : Row {
    add: Transition { id: slide; NumberAnimation { duration: 100 } }
    Rectangle { width: 10; height: 10; onClicked: { slide.start() } }
}
''',

"err_view_read_running.dil": '''// expect: is played again for each item its positioner moves, so there is nothing in it to read
Screen : Row {
    add: Transition { id: slide; NumberAnimation { duration: 100 } }
    Text { text: "{slide.running}" }
}
''',

"err_view_in_repeat.dil": '''// expect: an animation cannot be written inside a repeated block yet
Screen : Column {
    for i in 0..3 {
        Row {
            add: Transition { NumberAnimation { duration: 100 } }
            Rectangle { width: 10; height: 10 }
        }
    }
}
''',

"err_anchoranim_outside.dil": '''// expect: an AnchorAnimation belongs in a state's Transition
Screen : Item {
    AnchorAnimation { id: a; duration: 100 }
}
''',

"err_anchoranim_in_view.dil": '''// expect: an AnchorAnimation belongs in a state's Transition
Screen : Row {
    add: Transition { AnchorAnimation { duration: 100 } }
    Rectangle { width: 10; height: 10 }
}
''',

"err_anchoranim_target.dil": '''// expect: 'box' has no AnchorChanges in these states, so there is nothing to move on it
Screen : Item {
    Rectangle { id: tag; width: 10; height: 10; anchors.left: parent.left }
    Rectangle { id: box; width: 10; height: 10 }
    states: [ State { name: "a"; AnchorChanges { target: tag; anchors.left: undefined; anchors.right: parent.right } } ]
    transitions: [ Transition { AnchorAnimation { targets: [box]; duration: 100 } } ]
}
''',

"warn_anchoranim_nothing.dil": '''// expect: warning: this AnchorAnimation moves nothing: no state here has an AnchorChanges
Screen : Item {
    Rectangle { id: box; width: 10; height: 10 }
    states: [ State { name: "a"; PropertyChanges { target: box; width: 20 } } ]
    transitions: [ Transition { AnchorAnimation { duration: 100 } } ]
}
''',

"err_parentanim_outside.dil": '''// expect: a ParentAnimation belongs in a state's Transition
Screen : Item {
    ParentAnimation { id: p }
}
''',

"err_parentanim_newparent.dil": '''// expect: 'newParent' is for a ParentAnimation run on its own
Screen : Item {
    Rectangle { id: dock; width: 50; height: 50 }
    Rectangle { id: chip; width: 10; height: 10 }
    states: [ State { name: "a"; ParentChange { target: chip; parent: dock } } ]
    transitions: [ Transition { ParentAnimation { newParent: dock } } ]
}
''',

"err_parentanim_via_layout.dil": '''// expect: 'via' is an Item, a Rectangle, a MouseArea or a Flickable, which holds the item on its way
Screen : Item {
    Rectangle { id: dock; width: 50; height: 50 }
    Rectangle { id: chip; width: 10; height: 10 }
    VerticalLayout { id: stack; Rectangle { height: 10 } }
    states: [ State { name: "a"; ParentChange { target: chip; parent: dock } } ]
    transitions: [ Transition { ParentAnimation { via: stack } } ]
}
''',

"err_parentanim_via_inside.dil": '''// expect: 'inner' is inside 'chip', which cannot hold itself
Screen : Item {
    Rectangle { id: dock; width: 50; height: 50 }
    Rectangle { id: chip; width: 10; height: 10
        Rectangle { id: inner; width: 5; height: 5 }
    }
    states: [ State { name: "a"; ParentChange { target: chip; parent: dock } } ]
    transitions: [ Transition { ParentAnimation { via: inner } } ]
}
''',

"err_parentanim_target.dil": '''// expect: 'dock' has no ParentChange in these states, so there is nothing to move
Screen : Item {
    Rectangle { id: dock; width: 50; height: 50 }
    Rectangle { id: chip; width: 10; height: 10 }
    states: [ State { name: "a"; ParentChange { target: chip; parent: dock } } ]
    transitions: [ Transition { ParentAnimation { target: dock } } ]
}
''',
}

for name, text in CASES.items():
    with open(os.path.join(HERE, "cases", name), "w", newline="\n") as f:
        f.write(text)
    print("wrote", name)
