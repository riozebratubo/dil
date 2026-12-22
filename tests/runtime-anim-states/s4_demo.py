#!/usr/bin/env python3
"""v8 stage 4's demo: a page of its own, "v8 layout", so the v8 animation page --
and what stages 1 to 3 measured on it -- stays as it was. A Row whose items
drop in and slide aside through add and move; a board whose puck swaps its
anchor along an AnchorAnimation and whose coin crosses to the other slot over
everything, through a ParentAnimation's via. Applied once; see patch.py.
"""
from patch import edit

P = "ui/main_screen.dil"

edit(P, """// reversible transition runs its sequence last to first on the way back.
""", """// reversible transition runs its sequence last to first on the way back.
// Stage 4 has a page of its own: a Row's add and move transitions, an
// AnchorAnimation and a ParentAnimation that takes its item through `via`.
""")

edit(P, """    // v8 stage 3: how many times the shelf's "wide" state was entered.
    property int    widened:   0
""", """    // v8 stage 3: how many times the shelf's "wide" state was entered.
    property int    widened:   0

    // v8 stage 4: the row on the layout page.
    property int    slides:    3
    property bool   leadShown: true
""")

edit(P, """        Button {
            height: 32
            text: "v8 animation"
            background: root.page == 5 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 5 }
        }
    }""", """        Button {
            height: 32
            text: "v8 animation"
            background: root.page == 5 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 5 }
        }
        Button {
            height: 32
            text: "v8 layout"
            background: root.page == 6 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 6 }
        }
    }""")

edit(P, """                    PauseAnimation { duration: 200 }
                }
            }
        }
    }

    Text {
        text: "{root.summary()}""", """                    PauseAnimation { duration: 200 }
                }
            }
        }

        // v8 stage 4: layout-aware animation. The row's items drop in and
        // slide aside through its add and move transitions, which the row plays
        // for each item it places, laid out where they are shown. The puck
        // follows its new anchors along AnchorAnimation's curve; the coin
        // crosses to the other slot above everything, held by the card -- the
        // ParentAnimation's `via` -- until it lands.
        VerticalLayout {
            id: layoutPage
            spacing: 10

            Text {
                text: "{root.slides} in the row; board {board.state}"
                color: "#7d7d88"
                pixelSize: 12
            }

            Rectangle {
                id: slideCard
                height: 110
                color: "#1c1c24"
                radius: 8

                Row {
                    id: slideRow
                    x: 12
                    y: 40
                    spacing: 8
                    add: Transition {
                        NumberAnimation { properties: "y"; from: -30; duration: 450; easing.type: Easing.OutBack }
                        NumberAnimation { property: "opacity"; from: 0; duration: 450 }
                    }
                    move: Transition {
                        NumberAnimation { properties: "x"; duration: 450; easing.type: Easing.OutCubic }
                    }

                    Rectangle {
                        id: lead
                        width: 36
                        height: 36
                        radius: 6
                        color: "#e05a5a"
                        visible: root.leadShown
                    }
                    for i in 0..root.slides {
                        Rectangle {
                            width: 36
                            height: 36
                            radius: 6
                            color: i % 2 == 0 ? "#5a9ae0" : "#5ae0a0"
                        }
                    }
                }
            }

            Rectangle {
                id: boardCard
                height: 132
                color: "#1c1c24"
                radius: 8

                Rectangle {
                    id: puck
                    y: 12
                    width: 28
                    height: 28
                    radius: 14
                    color: "#f08a3c"
                    anchors.left: parent.left
                    anchors.margins: 12
                }
                Rectangle {
                    id: laneA
                    x: 12
                    y: 56
                    width: 64
                    height: 64
                    radius: 6
                    color: "#2a2a34"

                    Rectangle {
                        id: coin
                        x: 16
                        y: 16
                        width: 32
                        height: 32
                        radius: 16
                        color: "#c05ae0"
                    }
                }
                Rectangle {
                    id: laneB
                    x: 240
                    y: 56
                    width: 64
                    height: 64
                    radius: 6
                    color: "#2a2a34"
                }
            }

            StateGroup {
                id: board
                states: [
                    State {
                        name: "across"
                        AnchorChanges {
                            target: puck
                            anchors.left: undefined
                            anchors.right: parent.right
                        }
                        ParentChange { target: coin; parent: laneB; x: 16; y: 16 }
                    }
                ]
                transitions: [
                    Transition {
                        AnchorAnimation { duration: 600; easing.type: Easing.OutCubic }
                        ParentAnimation {
                            via: boardCard
                            NumberAnimation { properties: "x,y"; duration: 600; easing.type: Easing.InOutQuad }
                        }
                    }
                ]
            }

            HorizontalLayout {
                height: 34
                spacing: 8

                Button {
                    text: "Add"
                    onClicked: { if root.slides < 6 { root.slides += 1 } else { root.slides = 1 } }
                }
                Button {
                    text: root.leadShown ? "Hide lead" : "Show lead"
                    onClicked: { root.leadShown = !root.leadShown }
                }
                Button {
                    text: board.state == "across" ? "Back" : "Across"
                    onClicked: {
                        if board.state == "across" { board.state = "" } else { board.state = "across" }
                    }
                }
            }
        }
    }

    Text {
        text: "{root.summary()}""")
