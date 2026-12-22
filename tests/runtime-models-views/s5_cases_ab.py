"""Writes v9 stage 5 slices A and B's compile cases: SortFilterModel and
DelegateModel."""
import os

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cases')

PERSON = 'struct Person { name: string, age: int, tags: list<string> }\n'

def screen(body, head=''):
    return PERSON + head + 'Screen : VerticalLayout {\n    id: root\n    property list<Person> people\n' + body + '}\n'

CASES = {
# ---- SortFilterModel ----------------------------------------------------------
'ok_sortfilter.dil': '// expect: ok\n// v9 stage 5: SortFilterModels over each kind of source, and read every way.\n' +
screen(r'''    property model<Person> book
    property string key: "name"
    property int bar: 18
    function adult(p: Person) -> bool { return p.age >= bar }
    SortFilterModel { id: a; model: root.people; sortBy: "age"; ascending: false; filter: adult }
    SortFilterModel { id: b; model: root.book; sortBy: root.key }
    SortFilterModel { id: c; model: a; sortBy: "name" }
    ListModel { id: lm; ListElement { name: "x"; age: 3 } }
    SortFilterModel { id: d; model: lm }
    Text { text: "{a.count} {a.get(0).name} {a.mapToSource(0)} {c.mapFromSource(1)} {d.count}" }
    ListView {
        height: 100
        model: b
        delegate: Text { text: model.name }
    }
    for p in c {
        Text { text: p.name }
    }
    Repeater { model: d; delegate: Text { text: model.name } }
'''),
'err_sf_no_id.dil': "// expect: a SortFilterModel needs an id, which is how a view names it\n" +
screen('    SortFilterModel { model: root.people }\n'),
'err_sf_unknown_prop.dil': "// expect: a SortFilterModel takes model, sortBy, ascending and filter; not 'order'\n" +
screen('    SortFilterModel { id: s; model: root.people; order: 1 }\n'),
'err_sf_no_model.dil': "// expect: a SortFilterModel needs a model\n" +
screen('    SortFilterModel { id: s; sortBy: "age" }\n'),
'err_sf_bad_model.dil': "// expect: a SortFilterModel's model is a model<T>, a ListModel, a list property or another SortFilterModel, not int\n" +
screen('    SortFilterModel { id: s; model: 3 }\n'),
'err_sf_sortby_unknown.dil': "// expect: 'height' is not a field of Person\n" +
screen('    SortFilterModel { id: s; model: root.people; sortBy: "height" }\n'),
'err_sf_sortby_unsortable.dil': "// expect: which does not sort; sort by a number, a string, a bool or an enum\n" +
screen('    SortFilterModel { id: s; model: root.people; sortBy: "tags" }\n'),
'err_sf_sortby_type.dil': "// expect: 'sortBy'\n" +
screen('    SortFilterModel { id: s; model: root.people; sortBy: 3 }\n'),
'err_sf_filter_signature.dil': "// expect: 'young' filters rows of Person: it takes one\n" +
screen('    function young(a: int) -> bool { return a < 3 }\n'
       '    SortFilterModel { id: s; model: root.people; filter: young }\n'),
'err_sf_filter_unknown.dil': "// expect: a SortFilterModel's filter is a function of this component\n" +
screen('    SortFilterModel { id: s; model: root.people; filter: nobody }\n'),
'err_sf_filter_writes.dil': "// expect: so it cannot filter; a filter only reads\n" +
screen('    property int seen\n'
       '    function keep(p: Person) -> bool { seen = seen + 1; return true }\n'
       '    SortFilterModel { id: s; model: root.people; filter: keep }\n'),
'err_sf_cycle.dil': "// expect: is its own model, through another SortFilterModel\n" +
screen('    SortFilterModel { id: s; model: t }\n'
       '    SortFilterModel { id: t; model: s }\n'),
'err_sf_member.dil': "// expect: a SortFilterModel has count, get(i), mapToSource(i) and mapFromSource(i); not 'rows'\n" +
screen('    SortFilterModel { id: s; model: root.people }\n'
       '    Text { text: "{s.rows}" }\n'),
'err_sf_method.dil': "// expect: a SortFilterModel has get(i), mapToSource(i) and mapFromSource(i); not 'sort'\n" +
screen('    SortFilterModel { id: s; model: root.people }\n'
       '    Text { text: "x"; onClicked: s.sort() }\n'),
'err_sf_in_block.dil': "// expect: a SortFilterModel inside a repeated block would be one per copy\n" +
screen('    for i in 0..3 {\n'
       '        Rectangle {\n'
       '            SortFilterModel { id: s; model: root.people }\n'
       '        }\n'
       '    }\n'),
'err_sf_children.dil': "// expect: a SortFilterModel holds no elements\n" +
screen('    SortFilterModel { id: s; model: root.people; Text { } }\n'),
'err_sf_handler.dil': "// expect: a SortFilterModel has no handlers\n" +
screen('    SortFilterModel { id: s; model: root.people; onCountChanged: {} }\n'),

# ---- DelegateModel -----------------------------------------------------------
'ok_delegatemodel.dil': '// expect: ok\n// v9 stage 5: DelegateModels given to each kind of view, with groups read and changed.\n' +
screen(r'''    property model<Person> book
    property string which: "items"
    DelegateModel {
        id: vm
        model: root.people
        groups: [
            DelegateModelGroup { id: sel; name: "selected" },
            DelegateModelGroup { id: fav; name: "favourite"; includeByDefault: true }
        ]
        filterOnGroup: root.which
        delegate: Text {
            text: "{model.name} {DelegateModel.inSelected} {DelegateModel.selectedIndex} {DelegateModel.itemsIndex} {DelegateModel.inItems}"
            onClicked: {
                DelegateModel.inSelected = !DelegateModel.inSelected
                DelegateModel.inFavourite = false
                sel.addGroups(0, sel.count, ["favourite", "selected"])
            }
        }
    }
    DelegateModel {
        id: grid
        model: root.book
        groups: DelegateModelGroup { name: "odd" }
        filterOnGroup: "odd"
        delegate: Component { Text { text: "{DelegateModel.oddIndex}" } }
    }
    SortFilterModel { id: sorted; model: vm; sortBy: "name" }
    DelegateModel { id: plain; model: sorted }
    Text { text: "{sel.count} {fav.count} {vm.items.count} {vm.count} {sel.get(0).name} {vm.items.get(1).age} {plain.count}" }
    ListView { height: 100; model: vm }
    GridView { height: 100; model: grid }
    Repeater { model: DelegateModel { model: root.people; delegate: Text { text: model.name } } }
    ListView { height: 100; model: plain; delegate: Text { text: model.name } }
    for p in plain {
        Text { text: "{p.name} {DelegateModel.inItems}" }
    }
    Text {
        text: "clear"
        onClicked: {
            sel.remove(0, sel.count)
            sel.remove(0)
            fav.removeGroups(0, 1, "favourite")
            vm.items.setGroups(0, vm.items.count, ["items"])
            vm.items.addGroups(1, "selected")
        }
    }
'''),
'err_dm_no_id.dil': "// expect: a DelegateModel needs an id\n" +
screen('    DelegateModel { model: root.people }\n'),
'err_dm_unknown_prop.dil': "// expect: a DelegateModel takes model, delegate, groups and filterOnGroup; not 'rootIndex'\n" +
screen('    DelegateModel { id: vm; model: root.people; rootIndex: 0 }\n'),
'err_dm_no_model.dil': "// expect: a DelegateModel needs a model\n" +
screen('    DelegateModel { id: vm }\n'),
'err_dm_bad_model.dil': "// expect: a DelegateModel's model is a model<T>, a ListModel, a list property or a SortFilterModel, not string\n" +
screen('    DelegateModel { id: vm; model: "x" }\n'),
'err_dm_handler.dil': "// expect: a DelegateModel has no handlers\n" +
screen('    DelegateModel { id: vm; model: root.people; onCountChanged: {} }\n'),
'err_dm_filter_unknown.dil': "// expect: 'vm' has no group 'chosen'; it has items, selected\n" +
screen('    DelegateModel {\n'
       '        id: vm\n'
       '        model: root.people\n'
       '        groups: [ DelegateModelGroup { name: "selected" } ]\n'
       '        filterOnGroup: "chosen"\n'
       '    }\n'),
'err_dm_filter_type.dil': "// expect: 'filterOnGroup'\n" +
screen('    DelegateModel { id: vm; model: root.people; filterOnGroup: 2 }\n'),
'err_dm_group_name_literal.dil': "// expect: a DelegateModelGroup's name is a literal\n" +
screen('    property string n: "a"\n'
       '    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { name: root.n } ] }\n'),
'err_dm_group_no_name.dil': "// expect: a DelegateModelGroup's name is a literal\n" +
screen('    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { } ] }\n'),
'err_dm_group_name_word.dil': "// expect: a group's name is a name, as DelegateModel.in<Name> reads it; not 'two words'\n" +
screen('    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { name: "two words" } ] }\n'),
'err_dm_group_name_items.dil': "// expect: 'items' is DelegateModel's own; name the group something else\n" +
screen('    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { name: "items" } ] }\n'),
'err_dm_group_name_persisted.dil': "// expect: 'persistedItems' is DelegateModel's own\n" +
screen('    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { name: "persistedItems" } ] }\n'),
'err_dm_group_dup.dil': "// expect: 'vm' has two groups named 'a'\n" +
screen('    DelegateModel {\n'
       '        id: vm\n'
       '        model: root.people\n'
       '        groups: [ DelegateModelGroup { name: "a" }, DelegateModelGroup { name: "a" } ]\n'
       '    }\n'),
'err_dm_group_include.dil': "// expect: includeByDefault is a literal: true or false\n" +
screen('    property bool on\n'
       '    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { name: "a"; includeByDefault: root.on } ] }\n'),
'err_dm_group_prop.dil': "// expect: a DelegateModelGroup takes a name and includeByDefault; not 'count'\n" +
screen('    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { name: "a"; count: 2 } ] }\n'),
'err_dm_group_handler.dil': "// expect: a DelegateModelGroup has no handlers\n" +
screen('    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { name: "a"; onChanged: {} } ] }\n'),
'err_dm_group_outside.dil': "// expect: a DelegateModelGroup is one of a DelegateModel's groups\n" +
screen('    DelegateModelGroup { id: g; name: "a" }\n'),
'err_dm_holds.dil': "// expect: a DelegateModel holds its delegate and its groups\n" +
screen('    DelegateModel { id: vm; model: root.people; Text { } }\n'),
'err_dm_groups_list.dil': "// expect: 'groups' takes a list of DelegateModelGroup blocks\n" +
screen('    DelegateModel { id: vm; model: root.people; groups: [ 3 ] }\n'),
'err_dm_in_block.dil': "// expect: a DelegateModel inside a repeated block would be one per copy\n" +
screen('    for i in 0..3 {\n'
       '        Rectangle {\n'
       '            DelegateModel { id: vm; model: root.people }\n'
       '        }\n'
       '    }\n'),
'err_dm_two_views.dil': "// expect: 'vm' gives its delegate to one view, and it is the model of another already\n" +
screen('    DelegateModel { id: vm; model: root.people; delegate: Text { } }\n'
       '    ListView { height: 10; model: vm }\n'
       '    Repeater { model: vm }\n'),
'err_dm_delegate_twice.dil': "// expect: the delegate is given twice: 'vm' has one, which is this view's\n" +
screen('    DelegateModel { id: vm; model: root.people; delegate: Text { } }\n'
       '    ListView { height: 10; model: vm; delegate: Text { } }\n'),
'err_dm_delegate_twice_for.dil': "// expect: the delegate is given twice\n" +
screen('    DelegateModel { id: vm; model: root.people; delegate: Text { } }\n'
       '    ListView { height: 10; model: vm; for p in 0..3 { Text { } } }\n'),
'err_dm_unused_delegate.dil': "// expect: 'vm' has a delegate for the view whose model it is, and no ListView, GridView or Repeater names it\n" +
screen('    DelegateModel { id: vm; model: root.people; delegate: Text { } }\n'
       '    for p in vm {\n'
       '        Text { text: p.name }\n'
       '    }\n'),
'err_dm_two_delegates.dil': "// expect: a DelegateModel has one delegate\n" +
screen('    DelegateModel {\n'
       '        id: vm\n'
       '        model: root.people\n'
       '        delegate: Text { }\n'
       '        delegate: Rectangle { }\n'
       '    }\n'
       '    ListView { height: 10; model: vm }\n'),
'err_dm_view_model_twice.dil': "// expect: the ListView's model is given twice\n" +
screen('    ListView {\n'
       '        height: 10\n'
       '        model: root.people\n'
       '        model: DelegateModel { model: root.people; delegate: Text { } }\n'
       '    }\n'),
'err_dm_attached_outside.dil': "// expect: 'DelegateModel.inSelected' is read in the delegate of a view whose model is a DelegateModel\n" +
screen('    Text { text: "{DelegateModel.inSelected}" }\n'),
'err_dm_attached_other_view.dil': "// expect: 'DelegateModel.inItems' is read in the delegate of a view whose model is a DelegateModel\n" +
screen('    ListView { height: 10; model: root.people; delegate: Text { text: "{DelegateModel.inItems}" } }\n'),
'err_dm_attached_unknown.dil': "// expect: a delegate of 'vm' reads inItems, itemsIndex, inSelected, selectedIndex; not 'inChosen'\n" +
screen('    DelegateModel {\n'
       '        id: vm\n'
       '        model: root.people\n'
       '        groups: [ DelegateModelGroup { name: "selected" } ]\n'
       '        delegate: Text { text: "{DelegateModel.inChosen}" }\n'
       '    }\n'
       '    ListView { height: 10; model: vm }\n'),
'err_dm_assign_index.dil': "// expect: a delegate assigns DelegateModel.in<Group>; 'DelegateModel.selectedIndex' cannot be\n" +
screen('    DelegateModel {\n'
       '        id: vm\n'
       '        model: root.people\n'
       '        groups: [ DelegateModelGroup { name: "selected" } ]\n'
       '        delegate: Text { onClicked: DelegateModel.selectedIndex = 2 }\n'
       '    }\n'
       '    ListView { height: 10; model: vm }\n'),
'err_dm_assign_items.dil': "// expect: every row is in items; 'DelegateModel.inItems' cannot be assigned\n" +
screen('    DelegateModel {\n'
       '        id: vm\n'
       '        model: root.people\n'
       '        delegate: Text { onClicked: DelegateModel.inItems = false }\n'
       '    }\n'
       '    ListView { height: 10; model: vm }\n'),
'err_dm_assign_type.dil': "// expect: 'DelegateModel.inSelected'\n" +
screen('    DelegateModel {\n'
       '        id: vm\n'
       '        model: root.people\n'
       '        groups: [ DelegateModelGroup { name: "selected" } ]\n'
       '        delegate: Text { onClicked: DelegateModel.inSelected = Dil.point(1, 1) }\n'
       '    }\n'
       '    ListView { height: 10; model: vm }\n'),
'err_dm_assign_outside.dil': "// expect: 'DelegateModel.inSelected' is a DelegateModel delegate's\n" +
screen('    Text { onClicked: DelegateModel.inSelected = true }\n'),
'err_dm_group_member.dil': "// expect: a DelegateModelGroup has count, get(i), remove(i, n), addGroups, removeGroups and setGroups; not 'name'\n" +
screen('    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { id: g; name: "a" } ] }\n'
       '    Text { text: g.name }\n'),
'err_dm_group_method.dil': "// expect: not 'insert'\n" +
screen('    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { id: g; name: "a" } ] }\n'
       '    Text { onClicked: g.insert(0) }\n'),
'err_dm_items_remove.dil': "// expect: every row is in items; remove rows from the model itself\n" +
screen('    DelegateModel { id: vm; model: root.people }\n'
       '    Text { onClicked: vm.items.remove(0) }\n'),
'err_dm_groups_not_literal.dil': "// expect: the groups are named as literals\n" +
screen('    property string n: "a"\n'
       '    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { id: g; name: "a" } ] }\n'
       '    Text { onClicked: vm.items.addGroups(0, 1, root.n) }\n'),
'err_dm_groups_unknown.dil': "// expect: 'vm' has no group 'b'; it has items, a\n" +
screen('    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { id: g; name: "a" } ] }\n'
       '    Text { onClicked: vm.items.addGroups(0, 1, ["a", "b"]) }\n'),
'err_dm_remove_items_group.dil': "// expect: every row is in items; it cannot be removed from it\n" +
screen('    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { id: g; name: "a" } ] }\n'
       '    Text { onClicked: g.removeGroups(0, 1, "items") }\n'),
'err_dm_groups_args.dil': "// expect: 'setGroups' takes an index, a count and the groups\n" +
screen('    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { id: g; name: "a" } ] }\n'
       '    Text { onClicked: g.setGroups("a") }\n'),
'err_dm_get_on_model.dil': "// expect: a DelegateModel's rows are read through its groups, as in vm.items.get(i)\n" +
screen('    DelegateModel { id: vm; model: root.people }\n'
       '    Text { text: vm.get(0).name }\n'),
'err_dm_member.dil': "// expect: a DelegateModel has count, and items and its groups have theirs, as in vm.items.count; not 'groups'\n" +
screen('    DelegateModel { id: vm; model: root.people }\n'
       '    Text { text: "{vm.groups}" }\n'),
'err_dm_function_writes.dil': "// expect: changes the groups of 'vm'\n" +
screen('    DelegateModel { id: vm; model: root.people; groups: [ DelegateModelGroup { id: g; name: "a" } ] }\n'
       '    function clear() -> int { g.remove(0); return 1 }\n'
       '    Text { text: "{clear()}" }\n'),
'err_dm_cycle.dil': "// expect: is its own model\n" +
screen('    DelegateModel { id: vm; model: vm }\n'),
}

for name, text in CASES.items():
    with open(os.path.join(HERE, name), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
print(len(CASES), 'cases written')
