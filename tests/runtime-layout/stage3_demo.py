# v5 stage 3, demo: positioners, at the top of the positioning page so the
# tag cloud is still on screen in landscape, where its wrapping is checked.
import sys
sys.path.insert(0, 'tests/runtime-layout')
from patchlib import patch

patch('ui/main_screen.dil', [
('''        id: positioning
        visible: root.page == 1
        clip: false   // the badge over the card's corner reaches past it
        stretch: 1
        spacing: 12
''',
'''        id: positioning
        visible: root.page == 1
        clip: false   // the badge over the card's corner reaches past it
        stretch: 1
        spacing: 12

        // Stage 3: positioners, which keep every child at its own size. A tag
        // cloud in a Flow, wrapping at the page's width -- turn the phone and it
        // wraps again -- each tag a Row with padding and a background. Then a
        // Row laid out right to left, and a Grid of three columns with its
        // children centred in their cells.
        Flow {
            id: cloud
            spacing: 6
            for i in 0..root.tags.length {
                Row {
                    leftPadding: 10
                    rightPadding: 10
                    topPadding: 5
                    bottomPadding: 5
                    color: "#2a2a34"
                    radius: 12
                    Text { text: root.tags[i]; color: "#c8c8d0"; pixelSize: 12 }
                }
            }
        }

        HorizontalLayout {
            height: 44
            spacing: 16

            Row {
                id: backwards
                spacing: 6
                layoutDirection: Dil.RightToLeft
                alignment: "center"
                Rectangle { width: 24; height: 24; radius: 6; color: "#3a7bd5" }
                Rectangle { width: 24; height: 24; radius: 6; color: "#2a8a5a" }
                Rectangle { width: 24; height: 24; radius: 6; color: "#e0a030" }
            }

            Grid {
                id: cells
                columns: 3
                spacing: 4
                horizontalItemAlignment: Grid.AlignHCenter
                verticalItemAlignment: Grid.AlignVCenter
                alignment: "center"
                Rectangle { width: 30; height: 16; radius: 3; color: "#7a5af0" }
                Rectangle { width: 16; height: 16; radius: 3; color: "#b39cff" }
                Rectangle { width: 22; height: 8;  radius: 3; color: "#5ac8e0" }
                Rectangle { width: 12; height: 20; radius: 3; color: "#e05a5a" }
                Rectangle { width: 30; height: 10; radius: 3; color: "#7a5af0" }
            }

            Text {
                stretch: 1
                alignment: "center"
                text: "cloud {Math.round(cloud.height)} dp, row {Math.round(backwards.width)}, grid {Math.round(cells.width)} x {Math.round(cells.height)}"
                color: "#7d7d88"
                pixelSize: 12
            }
        }
'''),
('''    // v5: which page shows. 0 is v2 to v4, 1 is positioning.
    property int page: 0
''',
'''    // v5: which page shows. 0 is v2 to v4, 1 is positioning.
    property int page: 0

    // v5 stage 3: the tag cloud's words.
    property list<string> tags: ["Item", "x and y", "z", "anchors", "margins", "baseline",
                                 "Row", "Column", "Flow", "Grid", "wraps", "when", "the",
                                 "phone", "turns"]
'''),
('''// big as its children, and a Rectangle given an implicit width. Stage 2: a
// profile card laid out entirely with anchors.
''',
'''// big as its children, and a Rectangle given an implicit width. Stage 2: a
// profile card laid out entirely with anchors. Stage 3, at the top of the page:
// a tag cloud in a Flow, a Row laid out right to left, and a Grid.
'''),
])
