# dil_qry_emit.cpp: the `pinned, &k<Name>_desc` arguments of execute()/Run/step(),
# written by one helper instead of three copies (dilc review 2026-10-19).
p = 'dil/compiler/dil_qry_emit.cpp'
s = open(p, encoding='utf-8').read()
old = 'std::string(q.checked.ran ? "true" : "false") + ", &k" + q.name + "_desc"'
assert s.count(old) == 3
s = s.replace(old, 'cache_args(q)')
anchor = '''    // A generated statement that takes an object: run(db, post) -- the row a'''
assert s.count(anchor) == 1
s = s.replace(anchor, '''    // What execute(), Run and Batch::step() are told of the statement cache: a
    // checked query's statement is pinned, and the descriptor owns it.
    static std::string cache_args(const QryQuery& q)
    {
        return std::string(q.checked.ran ? "true" : "false") + ", &k" + q.name + "_desc";
    }

''' + anchor)
open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
