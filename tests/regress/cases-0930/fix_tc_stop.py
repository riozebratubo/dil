# One-off edit for the 2026-09-30 review fixes: testcase_stmt()'s early
# returns use `stop` (return; or return {};). Kept per the artifacts policy.
p = r'dil\compiler\dil_emit.cpp'
s = open(p, encoding='utf-8', newline='').read()
i = s.index('    bool testcase_stmt(std::ostringstream& o')
j = s.index('        default:\n            return false;', i)
body = s[i:j]
a = '")) return;\\n";'
b = '")) " << stop << "\\n";'
c = '"); return; }\\n";'
d = '"); " << stop << " }\\n";'
print(body.count(a), body.count(c))
body = body.replace(a, b).replace(c, d)
s = s[:i] + body + s[j:]
open(p, 'w', encoding='utf-8', newline='').write(s)
