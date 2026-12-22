"""v9 stage 4, slice B: views-test exercises the current row, header, footer,
highlight, isCurrentItem, ListView.view, currentItem and reuse handlers."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

d = Patch('tests/runtime-models-views/views-test.dil')
d.rep(r'''//   6 buttons Row of Texts: 0 jump, 1 add fruit, 2 remove fruit, 3 item at''', r'''//   6 buttons Row of Texts: 0 jump, 1 add fruit, 2 remove fruit, 3 item at,
//             4 next person, 5 current person
//   7 recycled Text: what the tag view's copies said as they were pooled and reused''')
d.rep(r'''    property string        status: ""
    property int           made: 0''', r'''    property string        status: ""
    property int           made: 0
    property int           pooled: 0
    property int           reused: 0''')
d.rep(r'''    ListView {
        id: peopleView
        height: 300
        cacheBuffer: 0
        model: root.people
        delegate: Rectangle {
            height: 30
            Text { text: "{index}:{model.name}:{model.age}" }
            onClicked: root.status = "tapped {model.name}"
        }
    }''', r'''    ListView {
        id: peopleView
        height: 300
        cacheBuffer: 0
        currentIndex: 2
        highlightMoveDuration: 0
        model: root.people
        header: Rectangle { height: 10; Text { text: "head" } }
        footer: Rectangle { height: 5 }
        highlight: Rectangle { color: "#ff0000" }
        delegate: Rectangle {
            height: 30
            width: ListView.view.width - 10
            Text { text: "{index}:{model.name}:{model.age}{ListView.isCurrentItem ? "*" : ""}" }
            onClicked: root.status = "tapped {model.name}"
        }
    }''')
d.rep(r'''        reuseItems: true
        model: root.tags
        delegate: Rectangle {
            width: 25
            height: 20
            Text { text: modelData }
        }''', r'''        reuseItems: true
        model: root.tags
        delegate: Rectangle {
            width: 25
            height: 20
            Text { text: modelData }
            ListView.onPooled: root.pooled += 1
            ListView.onReused: root.reused += 1
        }''')
d.rep(r'''        Text {
            text: "at"
            onClicked: {
                let row = ints.indexAt(5, ints.contentY + 25)
                let item = ints.itemAtIndex(row)
                status = "row {row} valid {item.valid}"
            }
        }
    }
}''', r'''        Text {
            text: "at"
            onClicked: {
                let row = ints.indexAt(5, ints.contentY + 25)
                let item = ints.itemAtIndex(row)
                status = "row {row} valid {item.valid}"
            }
        }
        Text {
            text: "next"
            onClicked: peopleView.incrementCurrentIndex()
        }
        Text {
            text: "current"
            onClicked: status = "current {peopleView.currentIndex} valid {peopleView.currentItem.valid}"
        }
    }

    Text { text: "pooled {pooled} reused {reused}" }
}''')
d.save()

t = Patch('tests/runtime-models-views/views-test.cpp')
t.rep(r'''    same(window(*v), "0..9", "only ten copies for a 300 px view of 30 px rows");
    same(tree(v->item_at_index(3)), "[3:p3:3]", "a copy reads its row");
    same(std::to_string((int)v->content_size().h), "300000", "content from the delegate's height");''', r'''    // A 10 px header: rows 0 to 9 start before 300.
    same(window(*v), "0..9", "only ten copies for a 300 px view of 30 px rows");
    same(tree(v->item_at_index(3)), "[3:p3:3]", "a copy reads its row");
    same(tree(v->item_at_index(2)), "[2:p2:2*]", "the current row knows it is current");
    same(std::to_string((int)v->content_size().h), "300015", "content: header, rows and footer");
    same(std::to_string((int)(v->item_at_index(0)->frame.y - v->frame.y)), "10", "rows after the header");
    same(std::to_string((int)v->item_at_index(0)->frame.w), "390", "ListView.view.width - 10");
    same(tree(kids(v)[0]), "[]", "the highlight first, under the rows");
    same(std::to_string((int)(kids(v)[0]->frame.y - v->frame.y)), "70", "the highlight on row 2");''')
t.rep(r'''    same(window(*v), "5000..5009", "the window moved: " + window(*v));
    same(tree(v->item_at_index(5000)), "[5000:p5000:5000]", "row 5000's copy reads row 5000");
    check((int)v->item_at_index(5000)->frame.y == (int)v->frame.y, "and is at the top of the view");''', r'''    same(window(*v), "4999..5008", "the window moved, the header before the rows: " + window(*v));
    same(tree(v->item_at_index(5000)), "[5000:p5000:5000]", "row 5000's copy reads row 5000");
    check((int)v->item_at_index(5000)->frame.y == (int)v->frame.y + 10, "and is 10 px down");''')
t.rep(r'''    // A tap on a copy reaches its handler.
    tap(s, v->item_at_index(5003), 50.0f);
    same(tree(child(s, 0)), "tapped p5002", "a tap in a copy runs its handler with its row");

    // The component's inspector sees the block's live copies only.
    same(std::to_string(v->live_count()), "10", "ten live copies");''', r'''    // A tap on a copy reaches its handler.
    tap(s, v->item_at_index(5003), 50.0f);
    same(tree(child(s, 0)), "tapped p5002", "a tap in a copy runs its handler with its row");

    // The component's inspector sees the block's live copies only.
    same(std::to_string(v->live_count()), "10", "ten live copies");

    // The current row: it followed the insert, and moves the view back to it.
    same(std::to_string(v->current_index()), "3", "the current row followed the insert");
    tap(s, kids(child(s, 6))[4]);
    for (int i = 0; i < 200; ++i)
        frame(s);
    same(std::to_string(v->current_index()), "4", "incrementCurrentIndex");
    same(window(*v).substr(0, 2), "0.", "the view went back to it: " + window(*v));
    same(tree(v->item_at_index(4)), "[4:p3:3*]", "row 4 is current now");
    tap(s, kids(child(s, 6))[5]);
    same(tree(child(s, 0)), "current 4 valid true", "currentIndex and currentItem from a handler");''')
t.rep(r'''    same(tree(v->item_at_index(7)), "[h]", "a reused copy shows its new row");
    same(std::to_string(v->live_count() + v->pooled_count()), "4", "reusing: never more than four copies");''', r'''    same(tree(v->item_at_index(7)), "[h]", "a reused copy shows its new row");
    same(std::to_string(v->live_count() + v->pooled_count()), "4", "reusing: never more than four copies");
    same(tree(child(s, 7)), "pooled 4 reused 4", "each copy said it was pooled, then reused");''')
t.save()
print('ok')
