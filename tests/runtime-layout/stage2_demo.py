# v5 stage 2, demo: a profile card laid out with anchors, on the positioning
# page under stage 1's rows.
import sys
sys.path.insert(0, 'tests/runtime-layout')
from patchlib import patch

patch('ui/main_screen.dil', [
('''            Text {
                stretch: 1
                alignment: "center"
                text: "hug {Math.round(hug.implicitWidth)} x {Math.round(hug.implicitHeight)}, told {Math.round(told.width)}, badge x {Math.round(badge.x)}"
                color: "#7d7d88"
                pixelSize: 12
            }
        }
''',
'''            Text {
                stretch: 1
                alignment: "center"
                text: "hug {Math.round(hug.implicitWidth)} x {Math.round(hug.implicitHeight)}, told {Math.round(told.width)}, badge x {Math.round(badge.x)}"
                color: "#7d7d88"
                pixelSize: 12
            }
        }

        // Stage 2: anchors. An avatar on the card's left edge, centred on it; a
        // name and a line under it following the avatar's right edge; a year on
        // the name's baseline; a pill in the top-right corner, off both edges by
        // its margins; and a bar whose width is the two edges it follows.
        Rectangle {
            id: profile
            height: 88
            color: "#1d1d26"
            radius: 12

            Rectangle {
                id: avatar
                width: 48
                height: 48
                radius: 24
                color: "#5ac8e0"
                anchors.left: parent.left
                anchors.leftMargin: 16
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                id: person
                text: "Ada Lovelace"
                color: "#e8e8f0"
                pixelSize: 16
                anchors.left: avatar.right
                anchors.leftMargin: 12
                anchors.top: avatar.top
            }
            Text {
                text: "b. 1815"
                color: "#8e8e99"
                pixelSize: 11
                anchors.left: person.right
                anchors.leftMargin: 6
                anchors.baseline: person.baseline
            }
            Text {
                text: "anchored to the avatar's right edge"
                color: "#8e8e99"
                pixelSize: 12
                anchors.left: person.left
                anchors.top: person.bottom
                anchors.topMargin: 2
            }
            Rectangle {
                id: pill
                width: 44
                height: 20
                radius: 10
                color: "#e0a030"
                anchors.top: parent.top
                anchors.right: parent.right
                anchors.margins: 8
            }
            Rectangle {
                id: bar
                height: 4
                radius: 2
                color: "#3a7bd5"
                anchors.left: avatar.right
                anchors.leftMargin: 12
                anchors.right: parent.right
                anchors.rightMargin: 16
                anchors.bottom: avatar.bottom
            }
        }

        Text {
            text: "avatar at {Math.round(avatar.x)},{Math.round(avatar.y)}, pill at {Math.round(pill.x)},{Math.round(pill.y)}, bar {Math.round(bar.width)} dp"
            color: "#7d7d88"
            pixelSize: 12
        }
'''),
('''// three squares stacked by z against the order they are written in, an Item as
// big as its children, and a Rectangle given an implicit width.
''',
'''// three squares stacked by z against the order they are written in, an Item as
// big as its children, and a Rectangle given an implicit width. Stage 2: a
// profile card laid out entirely with anchors.
'''),
])
