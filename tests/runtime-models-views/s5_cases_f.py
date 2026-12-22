"""Writes v9 stage 5 slice F's compile cases: DelegateChooser and ObjectModel."""
import os

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cases')

HEAD = 'struct Msg { kind: string, text: string, n: int }\n'

def screen(body):
    return HEAD + 'Screen : VerticalLayout {\n    id: root\n    property list<Msg> msgs\n    property list<string> words\n' + body + '}\n'

def chooser(inner, role='        role: "kind"\n'):
    return ('    ListView {\n        height: 100\n        model: root.msgs\n        delegate: DelegateChooser {\n' +
            role + inner + '        }\n    }\n')

CASES = {
'ok_delegatechooser.dil': '// expect: ok\n// v9 stage 5: DelegateChoosers in every view, by role, index, row and column.\n' +
screen(r'''    property model<Msg> more
    Component { id: noteCard; Text { text: "card {model.text}" } }
    ListView {
        height: 100
        model: root.msgs
        delegate: DelegateChooser {
            role: "kind"
            DelegateChoice { roleValue: "note"; Text { text: "{model.text} {ListView.isCurrentItem}" } }
            DelegateChoice { roleValue: "card"; delegate: noteCard }
            DelegateChoice { roleValue: "boxed"; delegate: Component { Rectangle { height: 20 } } }
            DelegateChoice { index: 0; Text { text: "first" } }
            DelegateChoice { Text { text: "else" } }
        }
    }
    GridView {
        height: 100
        model: root.words
        delegate: DelegateChooser {
            DelegateChoice { roleValue: "x"; Text { text: modelData } }
            DelegateChoice { Rectangle { } }
        }
    }
    Repeater {
        model: root.more
        delegate: DelegateChooser {
            role: "n"
            DelegateChoice { roleValue: 1; Text { text: "one" } }
            DelegateChoice { Text { text: "{model.n}" } }
        }
    }
    TableView {
        height: 100
        model: root.msgs
        columns: ["kind", "n"]
        delegate: DelegateChooser {
            DelegateChoice { column: 1; row: 0; Text { text: "head {display}" } }
            DelegateChoice { column: 1; Text { text: "n {display}" } }
            DelegateChoice { Text { text: display } }
        }
    }
    PathView {
        height: 100
        model: root.msgs
        path: Path { startX: 0; startY: 0; PathLine { x: 100; y: 0 } }
        delegate: DelegateChooser {
            role: "kind"
            DelegateChoice { roleValue: "note"; Text { text: "{PathView.isCurrentItem}" } }
        }
    }
'''),
'ok_objectmodel.dil': '// expect: ok\n// v9 stage 5: ObjectModels shown by each kind of view, written apart and in place.\n' +
screen(r'''    property int taps
    ObjectModel {
        id: pages
        Rectangle {
            height: 40
            onClicked: root.taps = root.taps + 1
            Text { text: "one {ObjectModel.index} {root.taps}" }
        }
        Text { text: "two {ObjectModel.index}" }
        Column { Text { text: "three" } }
    }
    ListView { height: 100; model: pages; snapMode: ListView.SnapOneItem; orientation: ListView.Horizontal }
    GridView {
        height: 100
        model: ObjectModel {
            Rectangle { width: 10; height: 10 }
            Rectangle { width: 10; height: 10 }
        }
    }
    PathView {
        height: 100
        model: ObjectModel { Text { text: "a" } Text { text: "b" } }
        path: Path { startX: 0; startY: 0; PathLine { x: 100; y: 0 } }
    }
'''),
'err_chooser_role_literal.dil': "// expect: a DelegateChooser's role names a field of the rows as a literal\n" +
screen('    property string r: "kind"\n' + chooser('            DelegateChoice { Text { } }\n', '        role: root.r\n')),
'err_chooser_prop.dil': "// expect: a DelegateChooser takes a role and its DelegateChoices; not 'column'\n" +
screen(chooser('            DelegateChoice { Text { } }\n', '        role: "kind"\n        column: 1\n')),
'err_chooser_child.dil': "// expect: a DelegateChooser holds DelegateChoices, not a Text\n" +
screen(chooser('            Text { }\n            DelegateChoice { Text { } }\n')),
'err_chooser_empty.dil': "// expect: a DelegateChooser needs at least one DelegateChoice\n" +
screen(chooser('')),
'err_choice_prop.dil': "// expect: a DelegateChoice takes roleValue, index, row and column, and the element it makes; not 'value'\n" +
screen(chooser('            DelegateChoice { value: "a"; Text { } }\n')),
'err_choice_no_element.dil': "// expect: a DelegateChoice makes an element\n" +
screen(chooser('            DelegateChoice { roleValue: "a" }\n')),
'err_choice_two_elements.dil': "// expect: a DelegateChoice makes one element\n" +
screen(chooser('            DelegateChoice { roleValue: "a"; Text { } Text { } }\n')),
'err_choice_role_unknown.dil': "// expect: has no field 'kind'\n" +
'struct Other { name: string }\n' + screen('    property list<Other> others\n    ListView {\n        height: 10\n        model: root.others\n'
       '        delegate: DelegateChooser {\n            role: "kind"\n            DelegateChoice { roleValue: "a"; Text { } }\n        }\n    }\n'),
'err_choice_role_type.dil': "// expect: cannot compare string with point\n" +
screen(chooser('            DelegateChoice { roleValue: Dil.point(1, 2); Text { } }\n')),
'err_choice_handler.dil': "// expect: a DelegateChoice has no handlers\n" +
screen(chooser('            DelegateChoice { onClicked: {} Text { } }\n')),
'err_objectmodel_no_id.dil': "// expect: an ObjectModel needs an id\n" +
screen('    ObjectModel { Text { } }\n'),
'err_objectmodel_prop.dil': "// expect: an ObjectModel holds its items; 'count' is not something it takes\n" +
screen('    ObjectModel { id: pages; count: 2; Text { } }\n    ListView { height: 10; model: pages }\n'),
'err_objectmodel_block.dil': "// expect: an ObjectModel holds items, each one row; a block is not one\n" +
screen('    ObjectModel {\n        id: pages\n        for i in 0..3 {\n            Text { }\n        }\n    }\n    ListView { height: 10; model: pages }\n'),
'err_objectmodel_delegate.dil': "// expect: an ObjectModel's items are the rows; a ListView over one has no delegate\n" +
screen('    ObjectModel { id: pages; Text { } }\n    ListView { height: 10; model: pages; delegate: Text { } }\n'),
'err_objectmodel_two_views.dil': "// expect: 'pages' is the model of another view already\n" +
screen('    ObjectModel { id: pages; Text { } }\n    ListView { height: 10; model: pages }\n    ListView { height: 10; model: pages }\n'),
'err_objectmodel_index_outside.dil': "// expect: 'ObjectModel.index' is read in one of an ObjectModel's items\n" +
screen('    Text { text: "{ObjectModel.index}" }\n'),
'err_objectmodel_name.dil': "// expect: ObjectModel has index, in one of its items; not 'count'\n" +
screen('    ObjectModel { id: pages; Text { text: "{ObjectModel.count}" } }\n    ListView { height: 10; model: pages }\n'),
'err_objectmodel_in_block.dil': "// expect: an ObjectModel inside a repeated block would be one per copy\n" +
screen('    for i in 0..2 {\n        Rectangle {\n            ObjectModel { id: pages; Text { } }\n        }\n    }\n'),
}

for name, text in CASES.items():
    with open(os.path.join(HERE, name), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
print(len(CASES), 'cases written')
