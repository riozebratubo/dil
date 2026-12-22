"""Writes v9 stage 5 slice C's compile cases: PathView."""
import os

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cases')

HEAD = 'struct Card { title: string, likes: int }\n'

def screen(body):
    return HEAD + 'Screen : VerticalLayout {\n    id: root\n    property list<Card> cards\n' + body + '}\n'

LINE = '''        path: Path {
            startX: 0
            startY: 50
            PathLine { x: 300; y: 50 }
        }
'''

def view(inner, extra=''):
    return '    PathView {\n        id: pv\n        height: 100\n        model: root.cards\n' + extra + LINE + inner + '    }\n'

CASES = {
'ok_pathview.dil': '// expect: ok\n// v9 stage 5: PathViews with every path element, attributes, percents and what a delegate reads.\n' +
screen(r'''    property model<Card> more
    property real bend: 40
    property string said
    PathView {
        id: carousel
        height: 200
        model: root.cards
        pathItemCount: 5
        cacheItemCount: 2
        preferredHighlightBegin: 0.5
        preferredHighlightEnd: 0.5
        highlightRangeMode: PathView.StrictlyEnforceRange
        snapMode: PathView.SnapToItem
        movementDirection: PathView.Shortest
        highlightMoveDuration: 250
        dragMargin: 40
        flickDeceleration: 120
        maximumFlickVelocity: 3000
        interactive: true
        offset: 0
        currentIndex: 1
        highlight: Component { Rectangle { width: 70; height: 90 } }
        path: Path {
            startX: 0
            startY: root.bend
            PathAttribute { name: "itemScale"; value: 0.5 }
            PathQuad { x: 150; y: 100; controlX: 75; controlY: root.bend }
            PathPercent { value: 0.3 }
            PathAttribute { name: "itemScale"; value: 1 }
            PathCubic { x: 300; y: 40; control1X: 200; control1Y: 100; control2X: 250; control2Y: 60 }
            PathArc { x: 400; y: 40; radiusX: 50; radiusY: 50; useLargeArc: false }
            PathSvg { path: "L 450 40" }
            PathAttribute { name: "fade"; value: root.bend / 100 }
            PathLine { x: 500; y: 40 }
            PathMove { x: 500; y: 41 }
        }
        delegate: Rectangle {
            property bool current: PathView.isCurrentItem
            width: 60
            height: 80
            scale: PathView.itemScale
            opacity: PathView.onPath ? PathView.fade : 0
            z: PathView.itemScale * 10
            Text { text: "{model.title} {index} {PathView.view.count} {PathView.view.currentIndex}" }
            onClicked: {
                root.said = "{model.title} {PathView.itemScale}"
                carousel.currentIndex = index
            }
        }
    }
    PathView {
        height: 100
        model: 12
        highlightRangeMode: PathView.NoHighlightRange
        path: Path { startX: 10; startY: 10; PathLine { x: 200; y: 10 } }
        delegate: Text { text: "{index}" }
    }
    PathView {
        height: 100
        model: DelegateModel { model: root.more; delegate: Text { text: model.title } }
        path: Path { startX: 10; startY: 10; PathLine { x: 200; y: 10 } }
    }
    PathView {
        height: 100
        path: Path { startX: 10; startY: 10; PathLine { x: 200; y: 10 } }
        for c in root.cards {
            Text { text: c.title }
        }
    }
    Text {
        text: "{carousel.currentIndex} {carousel.count} {carousel.offset} {carousel.moving} {carousel.flicking} {carousel.dragging}"
        onClicked: {
            carousel.incrementCurrentIndex()
            carousel.decrementCurrentIndex()
            carousel.positionViewAtIndex(2, PathView.Center)
            root.said = "{carousel.indexAt(10, 10)}"
            let h = carousel.itemAtIndex(0)
            let c = carousel.currentItem
            carousel.offset = 2.5
        }
    }
'''),
'err_pathview_no_path.dil': "// expect: a PathView places its rows along a path: give it one\n" +
screen('    PathView { height: 10; model: root.cards; delegate: Text { } }\n'),
'err_pathview_two_paths.dil': "// expect: a PathView has one path\n" +
screen('    PathView {\n        height: 10\n        model: root.cards\n        delegate: Text { }\n' + LINE + LINE + '    }\n'),
'err_pathview_path_empty.dil': "// expect: a Path with no elements has nowhere to put the rows\n" +
screen('    PathView {\n        height: 10\n        model: root.cards\n        delegate: Text { }\n'
       '        path: Path { startX: 0; startY: 0 }\n    }\n'),
'err_pathview_path_holds.dil': "// expect: a Path holds PathMove, PathLine, PathQuad, PathCubic, PathArc, PathSvg, PathAttribute and PathPercent, not a Text\n" +
screen('    PathView {\n        height: 10\n        model: root.cards\n        delegate: Text { }\n'
       '        path: Path { startX: 0; startY: 0; PathLine { x: 1; y: 1 } Text { } }\n    }\n'),
'err_pathview_path_elsewhere.dil': "// expect: 'path' is a PathView's\n" +
screen('    Rectangle {\n' + LINE + '    }\n'),
'err_pathview_path_not_path.dil': "// expect: 'path' takes a Path { }, not a ShapePath\n" +
screen('    PathView {\n        height: 10\n        model: root.cards\n        delegate: Text { }\n'
       '        path: ShapePath { PathLine { x: 1; y: 1 } }\n    }\n'),
'err_pathview_path_loose.dil': "// expect: a Path is a PathView's, as in path: Path { }\n" +
screen('    Path { PathLine { x: 1; y: 1 } }\n'),
'err_pathview_attr_loose.dil': "// expect: a PathAttribute is written inside a PathView's Path\n" +
screen('    PathAttribute { name: "a"; value: 1 }\n'),
'err_pathview_attr_no_name.dil': "// expect: a PathAttribute needs a name, which a delegate reads it by\n" +
screen(view('        delegate: Text { }\n').replace('PathLine { x: 300; y: 50 }', 'PathAttribute { value: 1 }\n            PathLine { x: 300; y: 50 }')),
'err_pathview_attr_name_literal.dil': "// expect: a PathAttribute's name is a literal\n" +
screen('    property string n: "a"\n' + view('        delegate: Text { }\n').replace('PathLine { x: 300; y: 50 }', 'PathAttribute { name: root.n; value: 1 }\n            PathLine { x: 300; y: 50 }')),
'err_pathview_attr_name_word.dil': "// expect: a PathAttribute's name is a name, as PathView.<name> reads it; not 'item scale'\n" +
screen(view('        delegate: Text { }\n').replace('PathLine { x: 300; y: 50 }', 'PathAttribute { name: "item scale"; value: 1 }\n            PathLine { x: 300; y: 50 }')),
'err_pathview_attr_reserved.dil': "// expect: 'onPath' is one of PathView's own names\n" +
screen(view('        delegate: Text { }\n').replace('PathLine { x: 300; y: 50 }', 'PathAttribute { name: "onPath"; value: 1 }\n            PathLine { x: 300; y: 50 }')),
'err_pathview_attr_prop.dil': "// expect: has no property 'from'\n" +
screen(view('        delegate: Text { }\n').replace('PathLine { x: 300; y: 50 }', 'PathAttribute { name: "a"; from: 1 }\n            PathLine { x: 300; y: 50 }')),
'err_pathview_attr_type.dil': "// expect: 'value'\n" +
screen(view('        delegate: Text { }\n').replace('PathLine { x: 300; y: 50 }', 'PathPercent { value: Dil.point(1, 1) }\n            PathLine { x: 300; y: 50 }')),
'err_pathview_read_unknown.dil': "// expect: a PathView's delegate reads isCurrentItem, onPath, view, itemScale; not 'itemZ'\n" +
screen(view('        delegate: Text { text: "{PathView.itemZ}" }\n').replace('PathLine { x: 300; y: 50 }', 'PathAttribute { name: "itemScale"; value: 1 }\n            PathLine { x: 300; y: 50 }')),
'err_pathview_read_none.dil': "// expect: which this one names none of\n" +
screen(view('        delegate: Text { text: "{PathView.itemZ}" }\n')),
'err_pathview_read_outside.dil': "// expect: 'PathView.onPath' is read in a PathView's delegate\n" +
screen('    Text { text: "{PathView.onPath}" }\n'),
'err_pathview_read_in_listview.dil': "// expect: 'PathView.isCurrentItem' is read in a PathView's delegate\n" +
screen('    ListView { height: 10; model: root.cards; delegate: Text { text: "{PathView.isCurrentItem}" } }\n'),
'err_pathview_listview_name.dil': "// expect: 'ListView.isCurrentItem' is read in a ListView's delegate\n" +
screen(view('        delegate: Text { text: "{ListView.isCurrentItem}" }\n')),
'err_pathview_view_prop.dil': "// expect: a PathView has no property 'contentY'\n" +
screen(view('        delegate: Text { text: "{PathView.view.contentY}" }\n')),
'err_pathview_listview_view.dil': "// expect: 'ListView.view' is read in a ListView's delegate\n" +
screen(view('        delegate: Text { text: "{ListView.view.count}" }\n')),
'err_pathview_listview_event.dil': "// expect: 'ListView.onAdd' belongs on a ListView's delegate\n" +
screen(view('        delegate: Text { ListView.onAdd: {} }\n')),
'err_pathview_constant.dil': "// expect: elsewhere PathView names positions\n" +
screen('    Text { text: "{PathView.Middle}" }\n'),
'err_pathview_method.dil': "// expect: a PathView has no method 'positionViewAtEnd'\n" +
screen(view('        delegate: Text { }\n') + '    Text { onClicked: pv.positionViewAtEnd() }\n'),
'err_pathview_method_unknown.dil': "// expect: a PathView has no method 'flick'\n" +
screen(view('        delegate: Text { }\n') + '    Text { onClicked: pv.flick() }\n'),
'err_pathview_prop.dil': "// expect: 'PathView' has no property 'spacing'\n" +
screen(view('        delegate: Text { }\n', '        spacing: 4\n')),
'err_pathview_sections.dil': "// expect: a PathView has no sections\n" +
screen(view('        delegate: Text { }\n', '        section.property: "title"\n')),
'err_pathview_header.dil': "// expect: 'header' is a ListView's\n" +
screen(view('        delegate: Text { }\n        header: Rectangle { height: 4 }\n')),
'err_pathview_transition.dil': "// expect: and a ListView for its rows\n" +
screen(view('        delegate: Text { }\n        add: Transition { NumberAnimation { property: "scale"; duration: 10 } }\n')),
'err_pathview_two_delegates.dil': "// expect: a PathView has one delegate\n" +
screen(view('        delegate: Text { }\n        for c in root.cards {\n            Text { }\n        }\n')),
'err_pathview_no_model.dil': "// expect: a PathView needs a model\n" +
screen('    PathView {\n        height: 10\n        delegate: Text { }\n' + LINE + '    }\n'),
'err_pathview_child.dil': "// expect: a PathView's rows come from its model and its delegate; a Rectangle cannot be written inside it\n" +
screen(view('        delegate: Text { }\n        Rectangle { }\n')),
'err_pathview_create_into.dil': "// expect: pv\n" +
'Card2 : Rectangle { }\n' + screen(view('        delegate: Text { }\n') + '    Text { onClicked: Card2.create(pv) }\n'),
}

for name, text in CASES.items():
    with open(os.path.join(HERE, name), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
print(len(CASES), 'cases written')
