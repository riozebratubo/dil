# `entity: native "T" boxed` -- parsed, and handed down
# with the entity (group default, `use`).
import sys
sys.path.insert(0, 'tools/gaps2')
from edlib import edit

A = 'dil/compiler/dil_qry_ast.h'
edit(A, [
 ('''    bool                    entity_group_default = false;   // it came from the group, not this block or a `use`:
                                                            // a default, which a query that returns no rows ignores
''',
  '''    bool                    entity_group_default = false;   // it came from the group, not this block or a `use`:
                                                            // a default, which a query that returns no rows ignores
    bool                    entity_boxed = false;   // `entity: native "T" boxed`: rows and instances are
                                                    // std::unique_ptr<T> (the plan decisions 6-8)
'''),
 ('''    QOpt<std::string> table;
    QOpt<std::string> entity;
};''',
  '''    QOpt<std::string> table;
    QOpt<std::string> entity;
    bool              entity_boxed = false;
};'''),
])

P = 'dil/compiler/dil_qry_parser.cpp'
edit(P, [
 ('''                if (v.empty())
                {
                    err(loc, "`entity: native` names a class");
                    continue;
                }
                set_once(q.entity, v, loc, kw);
                continue;''',
  '''                if (v.empty())
                {
                    err(loc, "`entity: native` names a class");
                    continue;
                }
                // `boxed`: each row on the heap, as std::unique_ptr<T>.
                const bool boxed = eat_ident("boxed");
                if (!q.entity.set)
                    q.entity_boxed = boxed;
                set_once(q.entity, v, loc, kw);
                continue;'''),
 ('''            g.entity   = q.entity;
''',
  '''            g.entity   = q.entity;
            g.entity_boxed = q.entity_boxed;
'''),
])

S = 'dil/compiler/dil_qry_sema.cpp'
edit(S, [
 ('''            database = g->database;
            table    = g->table;
            entity   = g->entity;
''',
  '''            database = g->database;
            table    = g->table;
            entity   = g->entity;
            boxed    = g->entity_boxed;
'''),
 ('''            if (src.entity.set)
            {
                entity          = src.entity;
                entity_from_use = true;
            }''',
  '''            if (src.entity.set)
            {
                entity          = src.entity;
                boxed           = src.entity_boxed;
                entity_from_use = true;
            }'''),
 ('''        if (!q.entity.set && entity.set)
        {
            q.entity.put(entity.v, entity.loc);
            q.entity_group_default = !entity_from_use;
        }''',
  '''        if (!q.entity.set && entity.set)
        {
            q.entity.put(entity.v, entity.loc);
            q.entity_boxed         = boxed;
            q.entity_group_default = !entity_from_use;
        }'''),
])
print('ok')
