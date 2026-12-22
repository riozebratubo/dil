# dil_qry_sema.cpp: the Sema's diagnostics go through a pointer, so check_query
# can collect a block's into a scratch Diags and pass each one on once.
import re
p = 'dil/compiler/dil_qry_sema.cpp'
s = open(p, encoding='utf-8').read()
s = s.replace('        , d_(d)\n', '        , out_(d)\n', 1)
s = s.replace('    Diags&                                                    d_;\n',
              '    Diags&                                                    out_;\n'
              '    Diags*                                                    dp_ = &out_;   // where diagnostics go now\n', 1)
s = re.sub(r'(?<![A-Za-z0-9_])d_\.', 'dp_->', s)
s = re.sub(r'&d_(?![A-Za-z0-9_])', 'dp_', s)
open(p, 'w', encoding='utf-8', newline='').write(s)
print(len(re.findall(r'(?<![A-Za-z0-9_])d_\b', s)))
