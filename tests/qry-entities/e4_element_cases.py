# A Query element over `returns: list T` / `map K -> V`
# reports rowCount and has no result.values.
import sys
sys.path.insert(0, 'tools/gaps2')
from edlib import edit

T = 'tests/qry-core/qry-element-error-test.ps1'
edit(T, [
 ('''    Limit { query: "SELECT count(*) FROM t WHERE n >= {threshold}"  property int threshold: 5  returns: scalar int }
}''',
  '''    Limit { query: "SELECT count(*) FROM t WHERE n >= {threshold}"  property int threshold: 5  returns: scalar int }
    Names { query: "SELECT name FROM t"  returns: list string }
    NameOf { query: "SELECT id, name FROM t"  returns: map int -> string }
}'''),
 ('''    @{ name = 'unknown-result'; want = "has no 'nope'"; src = @\'''',
  '''    @{ name = 'values-of-a-list-t'; want = 'which only C++ reads: a Query has no result.values'; src = @\'
S : Item {
    property int total: 0
    Query { id: q; query: "names"; onFinished: { total = result.values } }
}
\'@ },
    @{ name = 'values-of-a-map'; want = 'returns a map (`returns: map K -> V`)'; src = @\'
S : Item {
    property int total: 0
    Query { id: q; query: "nameOf"; onFinished: { total = result.values } }
}
\'@ },
    @{ name = 'unknown-result'; want = "has no 'nope'"; src = @\''''),
 ('''    Query { id: many; query: "many"; onFinished: { app.n = rowCount } }
''',
  '''    Query { id: many; query: "many"; onFinished: { app.n = rowCount } }
    Query { id: names; query: "names"; onFinished: { app.n = rowCount } }
    Query { id: nameOf; query: "nameOf"; onFinished: { app.n = rowCount } }
'''),
])
print('ok')
