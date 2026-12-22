"""Writes v9 stage 5 slice E's compile cases: TreeView."""
import os

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cases')

HEAD = 'struct Node { name: string, size: int, children: list<Node> }\nstruct File { name: string }\n'

def screen(body):
    return HEAD + 'Screen : VerticalLayout {\n    id: root\n    property list<Node> nodes\n' + body + '}\n'

CASES = {
'ok_treeview.dil': '// expect: ok\n// v9 stage 5: TreeViews over a recursive list and a tree<T>, with every name and method.\n' +
screen(r'''    property tree<File> files
    property tree<string> words
    property string said
    function widthOf(column: int) -> real { return column == 0 ? 160 : -1 }
    HorizontalHeaderView { height: 24; syncView: nodeView }
    TreeView {
        id: nodeView
        height: 200
        model: root.nodes
        columns: ["name", "size"]
        columnWidthProvider: widthOf
        delegate: Rectangle {
            property real indent: isTreeNode ? depth * 16 : 0
            property string sign: hasChildren ? (expanded ? "v" : ">") : " "
            implicitWidth: 80
            implicitHeight: 24
            Text { x: indent; text: "{sign} {display} {model.name} {row},{column} {TreeView.view.rows}" }
            onClicked: {
                nodeView.toggleExpanded(row)
                nodeView.expand(row)
                nodeView.collapse(row)
                nodeView.expandRecursively()
                nodeView.expandRecursively(row)
                nodeView.expandRecursively(row, 2)
                nodeView.collapseRecursively()
                nodeView.collapseRecursively(row)
                root.said = "{nodeView.isExpanded(row)} {nodeView.depth(row)} {nodeView.hasChildren(row)}"
                nodeView.positionViewAtRow(row, TableView.Contain)
                root.nodes[0].children.append(Node { name: "new", size: 0, children: [] })
            }
            TableView.onReused: { root.said = "reused" }
        }
    }
    TreeView {
        height: 100
        model: root.files
        columns: ["name"]
        delegate: Text { text: "{depth} {display} {expanded}" }
    }
    TreeView {
        height: 100
        model: root.words
        delegate: Text { text: "{depth} {display}" }
    }
'''),
'err_treeview_not_recursive.dil': "// expect: a TreeView's list is of a struct whose children are a list of itself, as in struct File { name: string, children: list<File> }; File has no such field\n" +
screen('    property list<File> flat\n    TreeView { height: 10; model: root.flat; columns: ["name"]; delegate: Text { } }\n'),
'err_treeview_model_type.dil': "// expect: a TreeView's model is a tree<T>, or a list of a struct whose children are a list of itself; not int\n" +
screen('    TreeView { height: 10; model: 5; delegate: Text { } }\n'),
'err_treeview_list_expr.dil': "// expect: a TreeView's list is a property of this component\n" +
screen('    TreeView { height: 10; model: [ Node { name: "a", size: 1, children: [] } ]; columns: ["name"]; delegate: Text { } }\n'),
'err_treeview_no_columns.dil': "// expect: a TreeView\n" +
screen('    TreeView { height: 10; model: root.nodes; delegate: Text { } }\n'),
'err_treeview_column_unknown.dil': "// expect: 'kind' is not a field of Node\n" +
screen('    TreeView { height: 10; model: root.nodes; columns: ["kind"]; delegate: Text { } }\n'),
'err_treeview_depth_outside.dil': "// expect: unknown name 'depth'\n" +
screen('    TableView { height: 10; model: 3; delegate: Text { text: "{depth}" } }\n'),
'err_treeview_method_table.dil': "// expect: a TableView has no method 'expand'\n" +
screen('    TableView { id: t; height: 10; model: 3; delegate: Text { } }\n    Text { onClicked: t.expand(0) }\n'),
'err_treeview_method_unknown.dil': "// expect: a TreeView has no method 'open'\n" +
screen('    TreeView { id: t; height: 10; model: root.nodes; columns: ["name"]; delegate: Text { } }\n'
       '    Text { onClicked: t.open(0) }\n'),
'err_treeview_type_elsewhere.dil': "// expect: a tree<T> is read through the TreeView that shows it\n" +
screen('    property tree<File> files\n    Text { text: "{root.files.count}" }\n'),
'err_treeview_type_init.dil': "// expect: a tree<T> property starts empty and is given its model by C++\n" +
screen('    property tree<File> files: 3\n'),
'err_treeview_type_nested.dil': "// expect: a tree's node is a struct or a single value, not a list<int>\n" +
screen('    property tree<list<int>> files\n'),
'err_treeview_type_listview.dil': "// expect: a repeated block runs over a model\n" +
screen('    property tree<File> files\n    ListView { height: 10; model: root.files; delegate: Text { } }\n'),
}

for name, text in CASES.items():
    with open(os.path.join(HERE, name), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
print(len(CASES), 'cases written')
