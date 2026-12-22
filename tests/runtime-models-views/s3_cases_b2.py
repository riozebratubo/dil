"""Writes v9 stage 3 slice B2's compile cases (connect, disconnect)."""
import os

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cases')

CASES = {
'err_connect_signature.dil': r'''// expect: 'onClosed' is not something 'closed' can call: it takes the sender, then what the signal carries, as in onClosed(sender: Card, why: string)
Card : Rectangle { signal closed(string why) }
Screen : VerticalLayout {
    property Card last
    function onClosed(sender: Card) { }
    Text { text: "x"; onClicked: last.closed.connect(onClosed) }
}
''',
'err_connect_sender_type.dil': r'''// expect: 'onClosed' is not something 'closed' can call
Card : Rectangle { signal closed() }
Note : Rectangle { }
Screen : VerticalLayout {
    property Card last
    function onClosed(sender: Note) { }
    Text { text: "x"; onClicked: last.closed.connect(onClosed) }
}
''',
'err_connect_unknown_signal.dil': r'''// expect: 'Card' has no signal 'shut'
Card : Rectangle { signal closed() }
Screen : VerticalLayout {
    property Card last
    function onClosed(sender: Card) { }
    Text { text: "x"; onClicked: last.shut.connect(onClosed) }
}
''',
'err_connect_not_function.dil': r'''// expect: 'connect' takes a function of this component
Card : Rectangle { signal closed() }
Screen : VerticalLayout {
    property Card last
    Text { text: "x"; onClicked: last.closed.connect(nothing) }
}
''',
'err_connect_item_handle.dil': r'''// expect: an Item handle has no signals
Card : Rectangle { signal closed() }
Screen : VerticalLayout {
    property Item any
    function onClosed(sender: Item) { }
    Text { text: "x"; onClicked: any.closed.connect(onClosed) }
}
''',
'err_connect_returns.dil': r'''// expect: 'onClosed' returns a value, which nothing would read
Card : Rectangle { signal closed() }
Screen : VerticalLayout {
    property Card last
    function onClosed(sender: Card) -> int { return 1 }
    Text { text: "x"; onClicked: last.closed.connect(onClosed) }
}
''',
'ok_connect.dil': r'''// expect: ok
// v9 stage 3: signals of created instances connected to functions, from a
// handler, a function and a block's handler; with an Item sender, with and
// without arguments, and disconnected.
struct Pair { a: int, b: string }

Card : Rectangle {
    signal closed(string why)
    signal moved(real x, Pair p, list<int> xs)
    signal poked()
    width: 10; height: 10
    Text { text: "x"; onClicked: { closed("tap"); poked(); moved(1.5, Pair { a: 1, b: "q" }, [1, 2]) } }
}

Screen : VerticalLayout {
    property string status
    property list<string> rows: ["a"]
    function onClosed(sender: Card, why: string) { status = why; sender.destroy() }
    function onMoved(sender: Item, x: real, p: Pair, xs: list<int>) { status = "{x} {p.b} {xs.length}" }
    function onPoked(sender: Card) { }
    function wire(c: Card) {
        c.closed.connect(onClosed)
        c.moved.connect(onMoved)
    }
    Column { id: board }
    Text {
        text: status
        onClicked: {
            let c = Card.create(board)
            wire(c)
            c.poked.connect(onPoked)
            c.poked.disconnect(onPoked)
        }
    }
    Column {
        for r in rows {
            Row {
                id: cell
                Text {
                    text: r
                    onClicked: {
                        let c = Card.create(cell)
                        c.closed.connect(onClosed)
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
