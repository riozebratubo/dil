import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('ui/main_screen.dil')

p.rep(r'''// v8: animation elements, on a page of their own.''', r'''// v9: models, on a page of their own. A C++ address book the app changes and
// announces row by row; a ListModel its handlers change; a list property and
// an int, each repeated.
//
// v8: animation elements, on a page of their own.''')

p.rep(r'''native {
#include "app_state.h"
}''', r'''native {
#include "app_state.h"
#include "contacts.h"
}''')

p.rep(r'''struct Stats {
    best: int
    moods: list<Mood>
    spot: point
}''', r'''struct Stats {
    best: int
    moods: list<Mood>
    spot: point
}

// v9: one row of the app's address book, which C++ fills.
struct Contact {
    name: string
    phone: string
    star: bool
}''')

p.rep(r'''    property bool faded:     false''', r'''    // v9 stage 1: the app's address book, handed over by C++, and what the
    // models page repeats besides.
    property model<Contact> contacts bind "app::contacts()"
    property list<string>   v9tags: ["red", "green"]
    property int            v9made: 0
    property int            v9dots: 3

    property bool faded:     false''')

p.rep(r'''    // A loop over a list.
    function total() -> int {''', r'''    // v9: what the models page asks of the app, which owns the address book.
    function contactsAdd() native { app::contacts_add(); }
    function contactsRemove() native { app::contacts_remove(); }
    function contactsRename() native { app::contacts_rename(); }
    function contactsRotate() native { app::contacts_rotate(); }
    function contactsReset() native { app::contacts_reset(); }
    function contactsStar(row: int) native { app::contacts_star(row); }

    // A loop over a list.
    function total() -> int {''')

p.rep(r'''        Button {
            height: 32
            text: "v8 layout"
            background: root.page == 6 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 6 }
        }
    }''', r'''        Button {
            height: 32
            text: "v8 layout"
            background: root.page == 6 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 6 }
        }
        Button {
            height: 32
            text: "v9 models"
            background: root.page == 7 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 7 }
        }
    }''')

p.rep(r'''                Button {
                    text: board.state == "across" ? "Back" : "Across"
                    onClicked: {
                        if board.state == "across" { board.state = "" } else { board.state = "across" }
                    }
                }
            }
        }
    }''', r'''                Button {
                    text: board.state == "across" ? "Back" : "Across"
                    onClicked: {
                        if board.state == "across" { board.state = "" } else { board.state = "across" }
                    }
                }
            }
        }

        // v9 stage 1: models. The address book is the app's: its buttons call
        // C++, which changes the rows and says which, so a row that is added,
        // removed or moved is the only one made, dropped or moved here, and a
        // star toggled redraws that star. The basket is a ListModel its own
        // handlers change -- a row's tap takes it out, its square adds one.
        ScrollView {
            id: modelsScroll

            VerticalLayout {
                id: modelsPage
                spacing: 10

                Text {
                    text: "{root.contacts.count} contacts; the first is {root.contacts.get(0).name}"
                    color: "#7d7d88"
                    pixelSize: 12
                }

                Flow {
                    spacing: 6
                    Button { height: 32; text: "Add"; onClicked: root.contactsAdd() }
                    Button { height: 32; text: "Remove 2nd"; onClicked: root.contactsRemove() }
                    Button { height: 32; text: "Rename 3rd"; onClicked: root.contactsRename() }
                    Button { height: 32; text: "Last to top"; onClicked: root.contactsRotate() }
                    Button { height: 32; text: "Reset"; onClicked: root.contactsReset() }
                }

                Column {
                    id: contactList
                    spacing: 4

                    for c[i] in root.contacts {
                        Rectangle {
                            width: modelsPage.width
                            height: 44
                            radius: 6
                            color: i % 2 == 0 ? "#262630" : "#212129"

                            Text {
                                x: 10
                                y: 5
                                text: "{i + 1}. {c.name}"
                                color: "#e8e8ee"
                                pixelSize: 14
                            }
                            Text {
                                x: 10
                                y: 25
                                text: c.phone
                                color: "#8e8e99"
                                pixelSize: 11
                            }
                            Rectangle {
                                anchors.right: parent.right
                                anchors.rightMargin: 12
                                anchors.verticalCenter: parent.verticalCenter
                                width: 22
                                height: 22
                                radius: 11
                                color: c.star ? "#f0c040" : "#00000000"
                                border.width: 2
                                border.color: "#f0c040"
                                onClicked: root.contactsStar(i)
                            }
                        }
                    }
                }

                ListModel {
                    id: basket
                    ListElement { name: "Apples"; amount: 3; tint: "#e05a5a" }
                    ListElement { name: "Kiwis"; amount: 5; tint: "#5ae07a" }
                    ListElement { name: "Plums"; amount: 2; tint: "#9a5ae0" }
                }

                Text {
                    text: "{basket.count} kinds in the basket; tap one to take it out, its square to add one"
                    color: "#7d7d88"
                    pixelSize: 12
                    wrapMode: Text.WordWrap
                }

                Column {
                    id: basketList
                    spacing: 4

                    Repeater {
                        model: basket
                        delegate: Rectangle {
                            width: modelsPage.width
                            height: 36
                            radius: 6
                            color: "#1c1c24"
                            onClicked: basket.remove(index)

                            Rectangle {
                                x: 8
                                y: 6
                                width: 24
                                height: 24
                                radius: 4
                                color: model.tint
                                onClicked: basket.setProperty(index, "amount", model.amount + 1)
                            }
                            Text {
                                x: 42
                                y: 9
                                text: "{model.name} x {model.amount}"
                                color: "#e8e8ee"
                                pixelSize: 14
                            }
                        }
                    }
                }

                HorizontalLayout {
                    height: 34
                    spacing: 8
                    Button {
                        text: "Add figs"
                        onClicked: basket.append({ name: "Figs", amount: 1, tint: "#e0a05a" })
                    }
                    Button {
                        text: "First to last"
                        onClicked: {
                            if basket.count > 1 {
                                basket.move(0, basket.count - 1, 1)
                            }
                        }
                    }
                    Button { text: "Clear"; onClicked: basket.clear() }
                }

                Text {
                    text: "{root.v9tags.length} tags and {root.v9dots} dots"
                    color: "#7d7d88"
                    pixelSize: 12
                }

                Flow {
                    spacing: 6
                    for t[k] in root.v9tags {
                        Rectangle {
                            width: 84
                            height: 26
                            radius: 13
                            color: k % 2 == 0 ? "#3a3a48" : "#303040"
                            Text {
                                anchors.centerIn: parent
                                text: t
                                color: "#e8e8ee"
                                pixelSize: 12
                            }
                        }
                    }
                }

                Row {
                    spacing: 6
                    Repeater {
                        model: root.v9dots
                        Rectangle {
                            width: 14
                            height: 14
                            radius: 7
                            color: index == 0 ? "#7a5af0" : "#5a5a66"
                        }
                    }
                }

                HorizontalLayout {
                    height: 34
                    spacing: 8
                    Button {
                        text: "Tag"
                        onClicked: {
                            root.v9made += 1
                            root.v9tags.append("tag {root.v9made}")
                        }
                    }
                    Button {
                        text: "Drop tag"
                        onClicked: {
                            if root.v9tags.length > 0 {
                                root.v9tags.removeAt(0)
                            }
                        }
                    }
                    Button { text: "Dot"; onClicked: { root.v9dots += 1 } }
                    Button {
                        text: "No dot"
                        onClicked: {
                            if root.v9dots > 0 {
                                root.v9dots -= 1
                            }
                        }
                    }
                }
            }
        }
    }''')
p.save()

q = Patch('ui/main_screen.preview.cpp')
q.rep(r'''#include "app_state.h"

#include "dil/runtime/dil.h"''', r'''#include "app_state.h"

#include "dil/runtime/dil.h"

// v9: the address book the models page shows. The app compiles it from src/;
// the preview does not build src/, so it is compiled here, into the same
// place as the screen that names it.
#include "contacts.cpp"''')
q.save()

r = Patch('CMakeLists.txt')
r.rep(r'''add_library(main SHARED
    src/main.cpp''', r'''add_library(main SHARED
    src/main.cpp
    src/contacts.cpp''')
r.save()

d = Patch('dil/CMakeLists.txt')
d.rep(r'''              "${DIL_ROOT}/runtime/dil_view_transition.cpp")''', r'''              "${DIL_ROOT}/runtime/dil_view_transition.cpp"
              "${DIL_ROOT}/runtime/dil_model.cpp")''')
d.save()

v = Patch('dil/preview/CMakeLists.txt')
v.rep(r'''    "${DIL_DIR}/runtime/dil_view_transition.cpp"  # a positioner's add, move, populate''', r'''    "${DIL_DIR}/runtime/dil_view_transition.cpp"  # a positioner's add, move, populate
    "${DIL_DIR}/runtime/dil_model.cpp"            # v9: models and what follows them''')
v.save()
