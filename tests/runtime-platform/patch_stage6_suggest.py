# Stage 6, part 2b: "did you mean" on every name-like error.
#
# Each replacement below appends did_you_mean(...) to one error message, with
# the candidate list that error can actually offer. The helper lives at the top
# of dil_sema.cpp; the lists come from the element_candidates()/id_candidates()
# family next to the sema members.
#
# Run from the repository root:  python tests/runtime-platform/patch_stage6_suggest.py
import sys, os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import edit_util

SRC = 'dil/compiler/dil_sema.cpp'

EDITS = [
    # ---- unknown type ----------------------------------------------------
    ('        d_.error(loc, "unknown type \'" + t.name + "\'");\n',
     '        d_.error(loc, "unknown type \'" + t.name + "\'" +\n'
     '                      did_you_mean(t.name, type_candidates()));\n'),

    # ---- unknown base element --------------------------------------------
    ('            d_.error(c.loc, "unknown base element \'" + c.base + "\'");\n',
     '            d_.error(c.loc, "unknown base element \'" + c.base + "\'" +\n'
     '                            did_you_mean(c.base, element_candidates()));\n'),

    # ---- unknown element -------------------------------------------------
    ('                    d_.error(e->loc, "unknown element \'" + e->kind + "\'");\n',
     '                    d_.error(e->loc, "unknown element \'" + e->kind + "\'" +\n'
     '                                     did_you_mean(e->kind, element_candidates()));\n'),

    # ---- unknown property of this component ------------------------------
    ('            d_.error(loc, "unknown property \'" + whole + "\'");\n',
     '            d_.error(loc, "unknown property \'" + whole + "\'" +\n'
     '                          did_you_mean(whole, prop_candidates(c)));\n'),

    # ---- unknown struct --------------------------------------------------
    ('''            d_.error(e.loc, enums_.count(e.text)
                ? "'" + e.text + "' is an enum; write one of its values, as in " + e.text + ".Name"
                : "unknown struct '" + e.text + "'");
''',
     '''            d_.error(e.loc, enums_.count(e.text)
                ? "'" + e.text + "' is an enum; write one of its values, as in " + e.text + ".Name"
                : "unknown struct '" + e.text + "'" + did_you_mean(e.text, struct_candidates()));
'''),

    # ---- no function named -----------------------------------------------
    ('            d_.error(e.a[0]->loc, "no function named \'" + name + "\'");\n',
     '            d_.error(e.a[0]->loc, "no function named \'" + name + "\'" +\n'
     '                                  did_you_mean(name, fn_candidates()));\n'),
]

# ---- every "no element with id" ------------------------------------------
# They all reach for the same list, so they are done by pattern rather than one
# by one. Each is `d_.error(<loc>, "no element with id '" + <what> + "'"...);`
ID_SITES = [
    ('d_.error(target->value->loc, "no element with id \'" + target->value->text + "\'");',
     'd_.error(target->value->loc, "no element with id \'" + target->value->text + "\'" +\n'
     '                                         did_you_mean(target->value->text, id_candidates()));'),
    ('d_.error(t.loc, "no element with id \'" + t.a[0]->text + "\'");',
     'd_.error(t.loc, "no element with id \'" + t.a[0]->text + "\'" +\n'
     '                            did_you_mean(t.a[0]->text, id_candidates()));'),
    ('d_.error(a.value->loc, "no element with id \'" + a.value->text + "\'");',
     'd_.error(a.value->loc, "no element with id \'" + a.value->text + "\'" +\n'
     '                                   did_you_mean(a.value->text, id_candidates()));'),
    ('d_.error(loc, "no element with id \'" + path[0] + "\'");',
     'd_.error(loc, "no element with id \'" + path[0] + "\'" +\n'
     '                      did_you_mean(path[0], id_candidates()));'),
    ('d_.error(ch.loc, "no element with id \'" + ch.path[0] + "\'");',
     'd_.error(ch.loc, "no element with id \'" + ch.path[0] + "\'" +\n'
     '                         did_you_mean(ch.path[0], id_candidates()));'),
    ('d_.error(v.loc, "no element with id \'" + v.text + "\'");',
     'd_.error(v.loc, "no element with id \'" + v.text + "\'" +\n'
     '                        did_you_mean(v.text, id_candidates()));'),
    ('d_.error(t.a[0]->loc, "no element with id \'" + q + "\'");',
     'd_.error(t.a[0]->loc, "no element with id \'" + q + "\'" +\n'
     '                              did_you_mean(q, id_candidates()));'),
]


def main():
    s, crlf = edit_util.read(SRC)
    for old, new in EDITS:
        assert old in s, old[:60]
        assert s.count(old) == 1, ('not unique', old[:60])
        s = s.replace(old, new, 1)
    for old, new in ID_SITES:
        assert old in s, old[:60]
        s = s.replace(old, new)
    edit_util.write(SRC, s, crlf)
    print('sites:', len(EDITS) + len(ID_SITES))


if __name__ == '__main__':
    main()
