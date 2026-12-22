"""Writes v9 stage 3 slice B1's compile cases into tests/runtime-models-views/cases."""
import os

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cases')

CASES = {
'err_create_in_binding.dil': r'''// expect: a binding cannot create
Card : Rectangle { property string title: "x" }
Screen : VerticalLayout {
    Column { id: board }
    Text { text: Card.create(board).valid ? "y" : "n" }
}
''',
'err_handle_read_binding.dil': r'''// expect: a binding cannot read through a handle
Card : Rectangle { property string title: "x" }
Screen : VerticalLayout {
    property Card last
    Text { text: last.title }
}
''',
'err_create_required.dil': r'''// expect: 'Card.create' has to give 'serial', which Card requires
Card : Rectangle { required property int serial }
Screen : VerticalLayout {
    Column { id: board }
    Text { text: "add"; onClicked: Card.create(board, { }) }
}
''',
'err_create_unknown_prop.dil': r'''// expect: 'Card' has no property 'titel'
Card : Rectangle { property string title: "x" }
Screen : VerticalLayout {
    Column { id: board }
    Text { text: "add"; onClicked: Card.create(board, { titel: "y" }) }
}
''',
'err_create_prop_type.dil': r'''// expect: 'title' expects string, got bool
Card : Rectangle { property string title: "x" }
Screen : VerticalLayout {
    Column { id: board }
    Text { text: "add"; onClicked: Card.create(board, { title: true }) }
}
''',
'err_create_derived.dil': r'''// expect: 'twice' is computed inside Card, so it cannot be given a value
Card : Rectangle { property int taps: 0; property int twice: taps * 2 }
Screen : VerticalLayout {
    Column { id: board }
    Text { text: "add"; onClicked: Card.create(board, { twice: 4 }) }
}
''',
'err_create_not_container.dil': r'''// expect: cannot hold created children
Card : Rectangle { }
Screen : VerticalLayout {
    Text { id: label; text: "add"; onClicked: Card.create(label) }
}
''',
'err_create_block_outside.dil': r'''// expect: create into it from inside that block
Card : Rectangle { }
Screen : VerticalLayout {
    for i in 0..2 {
        Row { id: cell }
    }
    Text { text: "add"; onClicked: Card.create(cell) }
}
''',
'err_create_index_type.dil': r'''// expect: the index of 'Card.create' expects int, got point
Card : Rectangle { }
Screen : VerticalLayout {
    Column { id: board }
    Text { text: "add"; onClicked: Card.create(board, { }, Dil.point(0, 0)) }
}
''',
'err_handle_item_prop.dil': r'''// expect: an Item handle has valid; cast it to read 'title'
Card : Rectangle { property string title: "x" }
Screen : VerticalLayout {
    property Item any
    property string seen
    Text { text: seen; onClicked: seen = any.title }
}
''',
'err_handle_downcast.dil': r'''// expect: 'c' expects Card, got Item; cast it, as in h as Card
Card : Rectangle { property string title: "x" }
Screen : VerticalLayout {
    property Item any
    Text { text: "x"; onClicked: { let c: Card = any } }
}
''',
'err_as_not_handle.dil': r'''// expect: 'as' casts a handle, not a int
Card : Rectangle { }
Screen : VerticalLayout {
    property int n
    Text { text: "x"; onClicked: { let c = n as Card } }
}
''',
'err_as_unknown_type.dil': r'''// expect: 'as' casts a handle to a component's type or to Item; 'Carrd' is neither
Card : Rectangle { }
Screen : VerticalLayout {
    property Item any
    Text { text: "x"; onClicked: { let c = any as Carrd } }
}
''',
'err_handle_write_valid.dil': r'''// expect: 'valid' says whether a handle names an instance, and cannot be assigned
Card : Rectangle { }
Screen : VerticalLayout {
    property Card last
    Text { text: "x"; onClicked: last.valid = false }
}
''',
'err_handle_write_derived.dil': r'''// expect: 'twice' is computed inside Card, so it cannot be assigned here
Card : Rectangle { property int taps: 0; property int twice: taps * 2 }
Screen : VerticalLayout {
    property Card last
    Text { text: "x"; onClicked: last.twice = 3 }
}
''',
'err_handle_unknown_function.dil': r'''// expect: 'Card' has no function 'bumpp'
Card : Rectangle { function bump() { } }
Screen : VerticalLayout {
    property Card last
    Text { text: "x"; onClicked: last.bumpp() }
}
''',
'err_handle_call_binding.dil': r'''// expect: a binding cannot call through a handle
Card : Rectangle { function label() -> string { return "x" } }
Screen : VerticalLayout {
    property Card last
    Text { text: last.label() }
}
''',
'err_handle_function_in_binding.dil': r'''// expect: 'peek' reads 'title' through a handle, so a binding cannot call it
Card : Rectangle { property string title: "x" }
Screen : VerticalLayout {
    property Card last
    function peek() -> string { return last.title }
    Text { text: peek() }
}
''',
'err_handle_interp.dil': r'''// expect: a handle cannot be interpolated
Card : Rectangle { }
Screen : VerticalLayout {
    property Card last
    property string s
    Text { text: s; onClicked: s = "{last}" }
}
''',
'err_handle_parent_not_container.dil': r'''// expect: an instance's parent is a container named by its id, as in card.parent = board
Card : Rectangle { }
Screen : VerticalLayout {
    property Card last
    Text { text: "x"; onClicked: last.parent = 3 }
}
''',
'err_created_count_outside.dil': r'''// expect: it can only be read from inside that block
Screen : VerticalLayout {
    for i in 0..2 {
        Row { id: cell }
    }
    Text { text: "{cell.count}" }
}
''',
'ok_handles.dil': r'''// expect: ok
// v9 stage 3: creating, handles in properties, lists, locals and parameters,
// functions and properties through them, casts, moves, and a container's
// count and children in bindings and inside a block.
enum Kind { Small, Large }

Card : Rectangle {
    property string title: "card"
    property Kind   kind: Kind.Small
    property int    taps: 0
    required property int serial
    signal closed(string why)
    width: 40
    height: 10 + taps
    function bump(by: int) -> int {
        taps = taps + by
        return taps
    }
    function reset() { taps = 0 }
    function label() -> string { return "{title}#{serial}" }
    Text { text: label() }
}

Note : Rectangle {
    property string body: ""
    width: 30; height: 8
}

Board : VerticalLayout {
    id: root
    property Card        current
    property Item        any
    property list<Card>  made
    property int         serials: 0
    property string      status: ""
    property list<string> groups: ["a", "b"]

    function add(title: string) -> Card {
        serials += 1
        let c = Card.create(board, { title: title, serial: serials, kind: Kind.Large })
        made.append(c)
        return c
    }

    function first(of: list<Card>) -> Card {
        return of.length > 0 ? of[0] : current
    }

    function pick(h: Item) {
        let c = h as Card
        if c.valid {
            current = c
        }
        any = h
    }

    Text { text: "{board.count} cards, {board.children.length} kids, {mixed.count} mixed, {side.count} side" }

    Column { id: board }
    Row { id: side }
    Flow { id: mixed }

    Text {
        text: "add"
        onClicked: {
            let c = add("x")
            c.title = "y"
            c.reset()
            let n = c.bump(2) + first(made).taps
            pick(c)
            status = "{n} {c.label()} {c.kind == Kind.Large} {c == current} {any == c}"
            Note.create(mixed, { body: "n" })
            Card.create(mixed, { serial: 0 }, 0)
            for k in mixed.children {
                let note = k as Note
                if note.valid {
                    note.body = "seen"
                }
            }
            if board.count > 3 {
                c.parent = side
                board.children[0].destroy()
                current.destroy()
            }
        }
    }

    Column {
        for g[gi] in groups {
            Row {
                id: cell
                Text {
                    text: "{g} {cell.count} {cell.children.length}"
                    onClicked: {
                        let c = Card.create(cell, { title: g, serial: gi })
                        c.parent = cell
                        root.current = c
                    }
                }
            }
        }
    }
}
''',
}

for name, text in CASES.items():
    with open(os.path.join(HERE, name), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
print('wrote', len(CASES))
