"""Writes v9 stage 4 slice C's compile cases (sections), and drops an unused
Ref value."""
import os
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

a = Patch('dil/compiler/dil_ast.h')
a.rep(r'''    ViewSection, // ListView.section / previousSection / nextSection: ref_elem the view's block,
                 // ref_what 'c' 'p' 'n'
    SectionText, // `section` in a section delegate: ref_elem is its block''', r'''    ViewSection, // ListView.section / previousSection / nextSection: ref_elem the view's block,
                 // ref_what 'c' 'p' 'n'. A section delegate's `section` is its own property.''')
a.save()

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cases')

HEAD = r'''struct Person { name: string, age: int, team: string, kind: Kind, score: real }
enum Kind { Small, Large }
'''

CASES = {
'ok_listview_sections.dil': r'''// expect: ok
// v9 stage 4: sections by a string, an enum and an int field, with labels in
// each placement, and the delegate's section names.
''' + HEAD + r'''
Screen : VerticalLayout {
    property model<Person> people
    property list<Person>  more
    Component { id: label; Rectangle { required property string section; height: 14; Text { text: section } } }

    ListView {
        height: 200
        model: people
        section.property: "team"
        section.criteria: ViewSection.FirstCharacter
        section.labelPositioning: ViewSection.InlineLabels | ViewSection.CurrentLabelAtStart | ViewSection.NextLabelAtEnd
        section.delegate: label
        delegate: Text {
            height: 20
            text: "{model.name} {ListView.section} {ListView.previousSection} {ListView.nextSection}"
        }
    }
    ListView {
        height: 200
        model: more
        section.property: "kind"
        section.criteria: ViewSection.FullString
        section.delegate: Component { Text { text: "== {section} ==" } }
        delegate: Text { text: model.name }
    }
    ListView {
        height: 200
        model: people
        section.property: "age"
        delegate: Text { text: ListView.section }
    }
}
''',
'err_section_not_literal.dil': r'''// expect: section.property names a field of the rows, written as a string
''' + HEAD + r'''
Screen : VerticalLayout {
    property model<Person> people
    property string field: "team"
    ListView { height: 100; model: people; section.property: field; delegate: Text { text: "x" } }
}
''',
'err_section_unknown_field.dil': r'''// expect: section.property names a field of the rows; 'group' is not one
''' + HEAD + r'''
Screen : VerticalLayout {
    property model<Person> people
    ListView { height: 100; model: people; section.property: "group"; delegate: Text { text: "x" } }
}
''',
'err_section_field_type.dil': r'''// expect: section.property's field is a label: a string, an enum or an int, not real
''' + HEAD + r'''
Screen : VerticalLayout {
    property model<Person> people
    ListView { height: 100; model: people; section.property: "score"; delegate: Text { text: "x" } }
}
''',
'err_section_no_fields.dil': r'''// expect: and these rows have no fields
Screen : VerticalLayout {
    ListView { height: 100; model: 10; section.property: "team"; delegate: Text { text: "x" } }
}
''',
'err_section_criteria.dil': r'''// expect: section.criteria is ViewSection.FullString or ViewSection.FirstCharacter
''' + HEAD + r'''
Screen : VerticalLayout {
    property model<Person> people
    ListView {
        height: 100
        model: people
        section.property: "team"
        section.criteria: ViewSection.LastCharacter
        delegate: Text { text: "x" }
    }
}
''',
'err_section_labels.dil': r'''// expect: section.labelPositioning takes ViewSection.InlineLabels
''' + HEAD + r'''
Screen : VerticalLayout {
    property model<Person> people
    ListView {
        height: 100
        model: people
        section.property: "team"
        section.labelPositioning: ViewSection.InlineLabels | ViewSection.Sticky
        delegate: Text { text: "x" }
    }
}
''',
'err_section_without_sections.dil': r'''// expect: 'ListView.section' needs the view to have sections
''' + HEAD + r'''
Screen : VerticalLayout {
    property model<Person> people
    ListView { height: 100; model: people; delegate: Text { text: ListView.section } }
}
''',
}

for name, text in CASES.items():
    with open(os.path.join(HERE, name), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
print('wrote', len(CASES))
