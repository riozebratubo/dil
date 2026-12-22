"""Writes the case that compiles the README's v9 stage 5 examples -- PathView,
TableView and headers, TreeView, DelegateChooser, ObjectModel, SortFilterModel
and DelegateModel -- inside components that declare what they name."""
import os

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cases')

CASE = r'''// expect: ok
// The README's examples under "PathView", "TableView, HorizontalHeaderView and
// VerticalHeaderView", "TreeView", "DelegateChooser and ObjectModel",
// "SortFilterModel" and "DelegateModel", inside components that declare what
// they name.
struct City { name: string, country: string, people: int }
struct Node { name: string, size: int, children: list<Node> }
struct Message { kind: string, text: string, url: string }
struct Person { name: string, age: int }

Settings : Rectangle { }

Screen : VerticalLayout {
    id: root
    property model<City>    cities
    property list<Node>     nodes
    property model<Message> messages
    property model<Person>  people
    property string         sortKey: "name"
    property string         key: "age"
    property bool           up: true
    property int            minAge: 18
    property bool           onlyChosen: false

    function widthOf(column: int) -> real { return column == 0 ? 120 : -1 }
    function adult(p: Person) -> bool { return p.age >= root.minAge }

    PathView {
        id: carousel
        height: 200
        model: 12
        pathItemCount: 7
        preferredHighlightBegin: 0.5
        preferredHighlightEnd: 0.5
        path: Path {
            startX: 0; startY: 120
            PathAttribute { name: "itemScale"; value: 0.55 }
            PathQuad { x: carousel.width / 2; y: 96; controlX: carousel.width / 4; controlY: 90 }
            PathAttribute { name: "itemScale"; value: 1.0 }
            PathPercent { value: 0.5 }
            PathQuad { x: carousel.width; y: 120; controlX: carousel.width * 0.75; controlY: 90 }
            PathAttribute { name: "itemScale"; value: 0.55 }
        }
        delegate: Rectangle {
            width: 110; height: 150
            scale: PathView.itemScale
            z: PathView.itemScale * 10
            border.width: PathView.isCurrentItem ? 3 : 0
            onClicked: carousel.currentIndex = index
        }
    }

    SortFilterModel { id: sorted; model: root.cities; sortBy: root.sortKey }

    HorizontalHeaderView {
        height: 34
        syncView: cityTable
        delegate: Rectangle {
            implicitHeight: 34
            Text { text: display }
            onClicked: root.sortKey = display
        }
    }

    TableView {
        id: cityTable
        stretch: 1
        model: sorted
        columns: ["name", "country", "people"]
        columnSpacing: 1
        columnWidthProvider: widthOf
        delegate: Rectangle {
            implicitWidth: 100; implicitHeight: 32
            color: row % 2 == 0 ? "#24242e" : "#1c1c24"
            Text { text: display }
        }
    }

    TreeView {
        id: files
        height: 200
        model: root.nodes
        columns: ["name", "size"]
        delegate: Rectangle {
            property string sign: hasChildren ? (expanded ? "v" : ">") : " "
            implicitHeight: 24
            Text { x: isTreeNode ? depth * 16 : 0; text: "{sign} {display}" }
            onClicked: files.toggleExpanded(row)
        }
    }

    ListView {
        height: 200
        model: root.messages
        delegate: DelegateChooser {
            role: "kind"
            DelegateChoice { roleValue: "photo"; Image { source: model.url } }
            DelegateChoice { Text { text: model.text } }
        }
    }

    ObjectModel {
        id: pages
        Rectangle { height: 400; Text { text: "page {ObjectModel.index}" } }
        Settings { height: 400 }
    }
    ListView { height: 400; model: pages; orientation: ListView.Horizontal; snapMode: ListView.SnapOneItem }

    SortFilterModel {
        id: grownUps
        model: root.people
        sortBy: root.key
        ascending: root.up
        filter: adult
    }
    ListView { height: 100; model: grownUps; delegate: Text { text: model.name } }

    DelegateModel {
        id: picker
        model: root.people
        groups: [ DelegateModelGroup { id: chosen; name: "selected" } ]
        filterOnGroup: root.onlyChosen ? "selected" : "items"
        delegate: Text {
            text: model.name
            color: DelegateModel.inSelected ? "#f0c040" : "#e8e8ee"
            onClicked: DelegateModel.inSelected = !DelegateModel.inSelected
        }
    }
    ListView { height: 100; model: picker }
    Text { text: "{chosen.count} chosen" }
}
'''

with open(os.path.join(HERE, 'ok_readme_stage5.dil'), 'w', encoding='utf-8', newline='\n') as f:
    f.write(CASE)
print('written')
