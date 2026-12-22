"""Writes v9 stage 4 slice E's compile cases (GridView)."""
import os

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cases')

CASES = {
'ok_gridview.dil': r'''// expect: ok
// v9 stage 4: GridViews in both flows, with what a ListView has but sections.
struct Photo { title: string, likes: int }

Screen : VerticalLayout {
    id: root
    property model<Photo> photos
    property string seen
    GridView {
        id: wall
        height: 300
        cellWidth: 90
        cellHeight: 110
        flow: GridView.FlowLeftToRight
        cacheBuffer: 110
        keyNavigationWraps: true
        snapMode: GridView.SnapToItem
        highlightRangeMode: GridView.ApplyRange
        preferredHighlightBegin: 0
        preferredHighlightEnd: 220
        reuseItems: true
        focus: true
        model: root.photos
        header: Rectangle { height: 20 }
        footer: Rectangle { height: 20 }
        highlight: Rectangle { color: "#445566" }
        add: Transition { NumberAnimation { property: "scale"; from: 0.5; to: 1; duration: 120 } }
        displaced: Transition { NumberAnimation { properties: "x,y"; duration: 120 } }
        delegate: Rectangle {
            width: GridView.view.cellWidth - 4
            height: GridView.view.cellHeight - 4
            color: GridView.isCurrentItem ? "#223344" : "#111111"
            Text { text: "{index} {model.title} {model.likes}" }
            GridView.onPooled: { root.seen = "pooled" }
            GridView.onReused: { root.seen = "reused" }
            GridView.onRemove: { GridView.delayRemove = false }
            onClicked: wall.currentIndex = index
        }
    }
    GridView {
        id: strip
        height: 120
        flow: GridView.FlowTopToBottom
        for i in 0..40 {
            Text { text: "{i}" }
        }
    }
    Text {
        text: "{wall.count} {strip.count} {wall.currentIndex}"
        onClicked: {
            wall.positionViewAtIndex(10, GridView.Contain)
            wall.incrementCurrentIndex()
            let cell = wall.itemAtIndex(wall.indexAt(10, 10))
            seen = "{cell.valid}"
        }
    }
}
''',
'err_gridview_spacing.dil': r'''// expect: has no property 'spacing'
Screen : VerticalLayout {
    GridView { height: 100; spacing: 4; model: 3; delegate: Text { text: "x" } }
}
''',
'err_gridview_sections.dil': r'''// expect: a GridView has no sections; a ListView does
struct Row { name: string }
Screen : VerticalLayout {
    property list<Row> rows
    GridView { height: 100; model: rows; section.property: "name"; delegate: Text { text: "x" } }
}
''',
}

for name, text in CASES.items():
    with open(os.path.join(HERE, name), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
print('wrote', len(CASES))
