"""Writes v9 stage 3 slice B3's compile cases (inline Components created)."""
import os

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cases')

CASES = {
'ok_inline_create.dil': r'''// expect: ok
// v9 stage 3: inline Components created while running -- at the component's
// level and inside a block, typed by their ids, in properties, lists and
// casts, reading the component and the copy around them.
Screen : VerticalLayout {
    id: root
    property int         clicks: 0
    property note        last
    property list<note>  all
    property list<string> groups: ["a", "b"]

    Component {
        id: note
        Rectangle {
            required property string body
            property int stamp: 0
            property string shown: "{body} {stamp} {root.clicks}"
            width: 30; height: 8
            Text { text: shown }
        }
    }

    Text {
        text: "{notes.count} notes, {notes.children.length}"
        onClicked: {
            clicks += 1
            last = note.create(notes, { body: "x" })
            last.stamp = clicks
            all.append(last)
            for n in notes.children {
                n.body = n.shown
            }
            let any: Item = last
            if (any as note).valid {
                all[0].destroy()
            }
        }
    }
    Flow { id: notes }

    Column {
        for g[gi] in groups {
            Row {
                id: cell
                Component {
                    id: chip
                    Text { property int n: 0; text: "{g}{gi}{n}{cell.count}" }
                }
                Text {
                    text: g
                    onClicked: {
                        let c = chip.create(cell, { n: gi })
                        c.n = c.n + 1
                        let c2 = note.create(cell, { body: g })
                        c2.parent = notes
                    }
                }
            }
        }
    }
}
''',
'err_inline_create_outside_block.dil': r'''// expect: 'chip' is written inside a repeated block; create it from inside that block
Screen : VerticalLayout {
    Column {
        for i in 0..2 {
            Row {
                id: cell
                Component { id: chip; Text { text: "c" } }
            }
        }
    }
    Row { id: other }
    Text { text: "x"; onClicked: chip.create(other) }
}
''',
'err_inline_create_container_outside.dil': r'''// expect: is outside the block 'chip' is written in
Screen : VerticalLayout {
    Row { id: other }
    Column {
        for i in 0..2 {
            Row {
                Component { id: chip; Text { text: "c" } }
                Text { text: "x"; onClicked: chip.create(other) }
            }
        }
    }
}
''',
'err_inline_create_required.dil': r'''// expect: 'note.create' has to give 'body', which note requires
Screen : VerticalLayout {
    Component { id: note; Rectangle { required property string body } }
    Row { id: notes }
    Text { text: "x"; onClicked: note.create(notes) }
}
''',
'err_inline_create_derived.dil': r'''// expect: 'shown' is computed from other values, so it cannot be given a value through a handle
Screen : VerticalLayout {
    property int k: 0
    Component { id: note; Rectangle { property string shown: "{k}" } }
    Row { id: notes }
    Text { text: "x"; onClicked: note.create(notes, { shown: "y" }) }
}
''',
'err_inline_handle_function.dil': r'''// expect: 'note' is an inline Component: it has properties, and destroy(), but no functions
Screen : VerticalLayout {
    property note last
    Component { id: note; Rectangle { property string body } }
    Row { id: notes }
    Text { text: "x"; onClicked: { last = note.create(notes); last.bump() } }
}
''',
'err_inline_handle_unknown_prop.dil': r'''// expect: 'note' has no property 'bod'
Screen : VerticalLayout {
    property note last
    Component { id: note; Rectangle { property string body } }
    Row { id: notes }
    Text { text: "x"; onClicked: { last = note.create(notes); last.bod = "y" } }
}
''',
}

for name, text in CASES.items():
    with open(os.path.join(HERE, name), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
print('wrote', len(CASES))
