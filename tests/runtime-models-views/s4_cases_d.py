"""Writes v9 stage 4 slice D's compile cases (view transitions, onAdd,
onRemove, delayRemove)."""
import os

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cases')

CASES = {
'ok_listview_transitions.dil': r'''// expect: ok
// v9 stage 4: every transition a ListView plays, reading ViewTransition, and
// the delegate's onAdd, onRemove and delayRemove.
Screen : VerticalLayout {
    id: root
    property list<string> words: ["a", "b"]
    property int told: 0
    ListView {
        height: 200
        model: root.words
        populate: Transition { NumberAnimation { property: "opacity"; from: 0; duration: 200 } }
        add: Transition {
            ParallelAnimation {
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 150 }
                NumberAnimation { property: "x"; from: 100; duration: 150 }
            }
        }
        remove: Transition { NumberAnimation { property: "scale"; to: 0; duration: 150 } }
        move: Transition { NumberAnimation { properties: "x,y"; duration: 150 } }
        displaced: Transition { NumberAnimation { properties: "y"; duration: 100 } }
        addDisplaced: Transition { NumberAnimation { properties: "y"; duration: 120 + ViewTransition.index * 10 } }
        removeDisplaced: Transition { PauseAnimation { duration: 50 } NumberAnimation { property: "y"; duration: 100 } }
        moveDisplaced: Transition { NumberAnimation { property: "y"; duration: 90 } }
        delegate: Text {
            height: 20
            text: modelData
            ListView.onAdd: { root.told += 1 }
            ListView.onRemove: {
                ListView.delayRemove = true
                root.told += ListView.delayRemove ? 1 : 0
            }
            onClicked: ListView.delayRemove = false
        }
    }
}
''',
'err_list_transition_on_row.dil': r'''// expect: 'remove' is a transition a ListView plays for its rows
Screen : VerticalLayout {
    Row {
        remove: Transition { NumberAnimation { property: "opacity"; duration: 100 } }
    }
}
''',
'err_list_transition_not_transition.dil': r'''// expect: 'displaced' takes a Transition, not a NumberAnimation
Screen : VerticalLayout {
    ListView {
        height: 100
        model: 3
        delegate: Text { text: "x" }
        displaced: NumberAnimation { property: "y"; duration: 100 }
    }
}
''',
'err_list_transition_twice.dil': r'''// expect: 'remove' is given twice
Screen : VerticalLayout {
    ListView {
        height: 100
        model: 3
        delegate: Text { text: "x" }
        remove: Transition { NumberAnimation { property: "opacity"; duration: 100 } }
        remove: Transition { NumberAnimation { property: "scale"; duration: 100 } }
    }
}
''',
'err_list_delay_remove_outside.dil': r'''// expect: 'ListView.delayRemove' is a ListView delegate's
Screen : VerticalLayout {
    Text { text: "x"; onClicked: ListView.delayRemove = true }
}
''',
'err_list_on_remove_outside.dil': r'''// expect: 'ListView.onRemove' belongs on a ListView's delegate
Screen : VerticalLayout {
    Text { text: "x"; ListView.onRemove: { } }
}
''',
'err_list_delay_remove_type.dil': r'''// expect: 'ListView.delayRemove' expects bool, got point
Screen : VerticalLayout {
    ListView {
        height: 100
        model: 3
        delegate: Text { text: "x"; ListView.onRemove: { ListView.delayRemove = Dil.point(1, 1) } }
    }
}
''',
}

for name, text in CASES.items():
    with open(os.path.join(HERE, name), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
print('wrote', len(CASES))
