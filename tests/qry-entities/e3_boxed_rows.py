# `instances:` of a boxed entity -- each element is a
# std::unique_ptr<T>: dereferenced where a row is read, and a null one fails the
# run (Failure::Instance) before anything is written.
import sys
sys.path.insert(0, 'tools/gaps2')
from edlib import edit

E = 'dil/compiler/dil_qry_emit.cpp'
s = open(E, encoding='utf-8', newline='').read()
n = s.count('" = dil_rows[i];\\n";')
s = s.replace('" = dil_rows[i];\\n";', '" = " << inst_row(q, "dil_rows[i]") << ";\\n";')
s = s.replace('put_back("dil_rows[b.first]", "b.second")', 'put_back(inst_row(q, "dil_rows[b.first]"), "b.second")')
open(E, 'w', encoding='utf-8', newline='').write(s)
print('rows deref:', n)

edit(E, [
 # the fragment path
 ('''            const std::string row = q.row_name();
            if (!q.requires.empty())
            {
                o << "\\n    for (size_t i = 0; i < dil_rows.size(); ++i)\\n    {\\n";''',
  '''            const std::string row = q.row_name();
            null_rows_check(o, q);
            if (!q.requires.empty())
            {
                o << "\\n    for (size_t i = 0; i < dil_rows.size(); ++i)\\n    {\\n";'''),
 # the column path
 ('''        const bool writes = kind == QKind::Insert || kind == QKind::Upsert;
        if (!q.requires.empty())''',
  '''        const bool writes = kind == QKind::Insert || kind == QKind::Upsert;
        null_rows_check(o, q);
        if (!q.requires.empty())'''),
 # the helper
 ('''    // run(), run_async() and the rest of how a query is started, as the header''',
  '''    // `boxed` rows: a null one fails the run before anything is written.
    static void null_rows_check(std::ostringstream& o, const QryQuery& q)
    {
        if (!boxed(q))
            return;
        o << "\\n    for (size_t i = 0; i < dil_rows.size(); ++i)\\n"
             "        if (!dil_rows[i])\\n"
             "            return Q::fail(r, clk, Q::Failure::Instance, std::string("
          << cxx_string(q.final_id + ": row ") << ") + std::to_string(i) + \\" is null\\");\\n";
    }

    // run(), run_async() and the rest of how a query is started, as the header'''),
])
print('ok')
