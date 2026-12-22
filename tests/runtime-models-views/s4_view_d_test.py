"""v9 stage 4, slice D: the views test plays add, remove and displaced
transitions, and holds a removal back with ListView.delayRemove."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

d = Patch('tests/runtime-models-views/views-test.dil')
d.rep(r'''//   8 grouped ListView over the people model, sectioned by the first letter of
//             `team`, labels inline and held at the start''', r'''//   8 grouped ListView over the people model, sectioned by the first letter of
//             `team`, labels inline and held at the start
//   9 animated ListView over a ListModel with add, remove and displaced
//             transitions; its rows count onAdd and onRemove, and hold their
//             removal back while `hold` is true
//  10 buttons Row: 0 insert at 1, 1 remove row 1, 2 release held rows
//  11 events  Text: what onAdd and onRemove counted''')
d.rep(r'''    property int           pooled: 0
    property int           reused: 0''', r'''    property int           pooled: 0
    property int           reused: 0
    property int           adds: 0
    property int           removes: 0
    property bool          hold: false''')
d.rep(r'''        delegate: Text {
            height: 20
            text: "{model.name} {ListView.section}{ListView.previousSection == ListView.section ? 0 : 1}"
        }
    }
}''', r'''        delegate: Text {
            height: 20
            text: "{model.name} {ListView.section}{ListView.previousSection == ListView.section ? 0 : 1}"
        }
    }

    ListView {
        id: animated
        height: 100
        model: ListModel {
            id: steps
            ListElement { label: "one" }
            ListElement { label: "two" }
            ListElement { label: "three" }
        }
        add: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 100 } }
        remove: Transition { NumberAnimation { property: "opacity"; to: 0; duration: 100 } }
        displaced: Transition { NumberAnimation { properties: "x,y"; duration: 100 } }
        delegate: Rectangle {
            height: 20
            Text { text: model.label }
            ListView.onAdd: { root.adds += 1 }
            ListView.onRemove: {
                root.removes += 1
                ListView.delayRemove = root.hold
            }
            Timer {
                interval: 10
                repeat: true
                running: true
                onTriggered: {
                    if !root.hold {
                        ListView.delayRemove = false
                    }
                }
            }
        }
    }

    Row {
        Text {
            text: "insert"
            onClicked: steps.insert(1, { label: "new" })
        }
        Text {
            text: "remove"
            onClicked: steps.remove(1)
        }
        Text {
            text: "release"
            onClicked: root.hold = false
        }
    }

    Text { text: "adds {adds} removes {removes}" }
}''')
d.save()

c = Patch('tests/runtime-models-views/views-test.cpp')
c.rep(r'''void int_view()
{''', r'''// The y of the copy showing `text`, from the view's top; -1 when none shows it.
int y_of(ui::ViewsTest& s, dil::ListView* v, const std::string& text)
{
    (void)s;
    for (dil::Item* k : kids(v))
        if (tree(k) == "[" + text + "]")
            return (int)(k->frame.y - v->frame.y);
    return -1;
}

void transitions()
{
    ui::ViewsTest s;
    frame(s);
    frame(s);
    dil::ListView* v = view(s, 9);
    dil::Item*     b = child(s, 10);
    same(std::to_string(y_of(s, v, "three")), "40", "three rows");

    // An insert: the rows after it slide down, over 100 ms.
    tap(s, kids(b)[0]);
    same(tree(child(s, 11)), "adds 1 removes 0", "onAdd ran for the inserted row");
    const int mid = y_of(s, v, "two");
    check(mid > 20 && mid < 40, "two is on its way down: " + std::to_string(mid));
    for (int i = 0; i < 20; ++i)
        frame(s);
    same(std::to_string(y_of(s, v, "two")), "40", "two is where it goes");
    same(std::to_string(y_of(s, v, "new")), "20", "and the new row where it was put");

    // A removal: its copy stays while `remove` plays, the rows after slide up.
    tap(s, kids(b)[1]);
    same(tree(child(s, 11)), "adds 1 removes 1", "onRemove ran");
    check(y_of(s, v, "new") == 20, "the removed row's copy is still shown, where it was");
    same(std::to_string(v->dying_count()), "1", "one copy on its way out");
    for (int i = 0; i < 20; ++i)
        frame(s);
    same(std::to_string(v->dying_count()), "0", "and gone once it played");
    same(std::to_string(y_of(s, v, "new")), "-1", "no longer shown");
    same(std::to_string(y_of(s, v, "two")), "20", "two moved up into its place");

    // Held back: delayRemove keeps it past its transition, until let go.
    s.set_hold(true);
    frame(s);
    tap(s, kids(b)[1]);
    for (int i = 0; i < 30; ++i)
        frame(s);
    same(std::to_string(v->dying_count()), "1", "a removal held with delayRemove stays");
    tap(s, kids(b)[2]);
    for (int i = 0; i < 10; ++i)
        frame(s);
    same(std::to_string(v->dying_count()), "0", "and goes once let go");
    same(tree(child(s, 11)), "adds 1 removes 2", "two removals told");
}

void int_view()
{''')
c.rep(r'''    sectioned();
    int_view();''', r'''    sectioned();
    transitions();
    int_view();''')
c.save()
print('ok')
