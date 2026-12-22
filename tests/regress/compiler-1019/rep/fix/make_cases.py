# fix rep (2026-10-20): turns the review's probes for the `rep` findings into
# corpus cases (tests/regress/compiler-1019/cases/rep_*.dil): the probe's
# text under an `// expect:` line and a line naming the finding.
#   python tests/regress/compiler-1019/rep/fix/make_cases.py
import os

HERE = os.path.dirname(os.path.abspath(__file__))
REVIEW = os.path.normpath(os.path.join(HERE, '..', '..'))
CASES = os.path.join(REVIEW, 'cases')

# case name, probe (relative to the review folder), expect, finding
TABLE = [
    ('rep_forin_temp_index', 'emit1/forin_temp_index.dil', 'ok', 'E1-4 for-in over f()[0]'),
    ('rep_listbuiltin_temp_ref', 'emit1/listbuiltin_temp_ref.dil', 'ok', 'E1-4 list builtins on f()[0]'),
    ('rep_forin_global_list', 'emit1/forin_global_list.dil', 'ok', 'E1-5 global list iterated while written'),
    ('rep_forin_instance_list', 'emit1/forin_instance_list.dil', 'ok', 'E1-5 instance list iterated while written'),
    ('rep_forin_modelrow', 'emit1/forin_modelrow.dil', 'ok', 'E1-5 a row field iterated while its model grows'),
    ('rep_listbool_index', 'emit1/listbool_index.dil', 'ok', 'E1-6 list<bool> indexed by value'),
    ('rep_blockprop_pathwrite', 'emit1/blockprop_pathwrite.dil', 'ok', 'S2-12 cell.hits.push / cell.hits[0] = v'),
    ('rep_binding_into_copy', 'sema2/bind_in_repeat_target.dil',
     'a Binding outside that block cannot name it', 'S2-2 Binding on an id inside a Repeater'),
    ('rep_qualified_block_fn', 'sema2/child_funcs_repeat.dil', 'ok', 'S2-13 cell.hit() inside the copy'),
    ('rep_lm_in_component', 'sema2/lm_in_component_delegate.dil', 'ok', 'S2-14 ListModel in a Component, per copy'),
    ('rep_lm_nested_position', 'sema2/lm_nested_position.dil', 'ok', 'S2-14 ListModel in a Loader Component'),
    ('rep_row_nested_outer', 'sema2/rt_nested_outer_row.dil', 'ok', 'S2-5 <=> on the outer row from an inner block'),
    ('rep_row_loader', 'sema2/rt_loader_writeback.dil', 'ok', 'S2-5 <=> model.done through a Loader'),
    ('rep_row_listmodel', 'sema2/rt_listmodel_writeback.dil', 'ok', 'S2-5 <=> on a ListModel row (setProperty)'),
    ('rep_row_statement', 'sema2/rt_writeback_statement.dil', 'ok', 'S2-5/S4-10 row.done = v statements'),
    ('rep_blockprop_write', 'sema2/blockprop_write.dil', 'ok', 'S2-12 tags.append / p.n = 5'),
    ('rep_blockprop_model', 'sema2/rt_blockprop_model.dil', 'ok', 'S2-12 a delegate list appended to'),
    ('rep_row_nested_groups', 'sema3/s3_twoway_row_nested.dil', 'ok', 'S3-7 groups[i].items[j].done'),
    ('rep_row_variants', 'sema4/rowwrite_variants.dil', 'ok', 'S4-10 plain row writes'),
    ('rep_blockprop_changed', 'emit2/e2_blockprop_changed.dil', 'ok', 'I7 onNChanged on a delegate property'),
    ('rep_states_in_delegate', 'emit2/e2_states_in_repeat.dil',
     'states on an element inside a repeated block are not supported', 'I7 states on a delegate root: the real refusal'),
    ('rep_later_34', 'emit2/e2_later34.dil', 'ok', 'E2-5 callLater past 32'),
]

for name, probe, expect, finding in TABLE:
    with open(os.path.join(REVIEW, probe), encoding='utf-8') as f:
        text = f.read()
    head = f'// expect: {expect}\n// fix rep (2026-10-19 {finding}); from {probe}.\n'
    with open(os.path.join(CASES, name + '.dil'), 'w', encoding='utf-8', newline='\n') as f:
        f.write(head + text)
print(len(TABLE), 'cases written')
