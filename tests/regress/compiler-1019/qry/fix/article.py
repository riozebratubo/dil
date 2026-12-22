# "a int" -> "an int": the .qry messages get their article from qry_a() (dilc review 2026-10-19).
import re
AST = 'dil/compiler/dil_qry_ast.h'
s = open(AST, encoding='utf-8').read()
anchor = '// A whole-number token as the int64 it spells'
if 'qry_a(' not in s:
    s = s.replace(anchor, '''// `int` -> "an int", `string` -> "a string": a type's name with its article,
// for messages.
inline std::string qry_a(const std::string& w)
{
    const char c = w.empty() ? 'x' : w[0];
    return (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' ? "an " : "a ") + w;
}

''' + anchor, 1)
    open(AST, 'w', encoding='utf-8', newline='').write(s)

for p in ['dil/compiler/dil_qry_check.cpp', 'dil/compiler/dil_qry_sema.cpp']:
    s = open(p, encoding='utf-8').read()
    n0 = s.count('is a " + qtype_name(')
    s = re.sub(r'is a " \+ qtype_name\(([^()]*(?:\([^()]*\))?[^()]*)\)', r'is " + qry_a(qtype_name(\1))', s)
    # the limit/offset message breaks the line after "is a "
    s = s.replace('''" is a " +
                                     qtype_name(p->type.kind) + " property''', '''" is " +
                                     qry_a(qtype_name(p->type.kind)) + " property''')
    open(p, 'w', encoding='utf-8', newline='').write(s)
    print(p, n0, s.count('qry_a('))
