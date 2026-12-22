# One-off, 2026-09-25: the locals the emitter declares inside path_write() and
# list_model_call() -- row_, v_, wrote_, i_, r_, f_, p0_ .. -- were named like
# the member a DIL property called `row`, `v`, `wrote`, `i`, `r` or `f` becomes
# (`<name>_`), so `xs[row] = v` came out as `const int row_ = row_;`. They are
# renamed dil_<name>_ here, a prefix no DIL name can take.
import re, sys, io

path = sys.argv[1] if len(sys.argv) > 1 else 'dil/compiler/dil_emit.cpp'
src = io.open(path, 'r', encoding='utf-8', newline='').read()

start = src.index('    void list_model_call(std::ostringstream& o, const Expr& call')
end = src.index('    void assign(std::ostringstream& o, const Stmt& s, const Ek& k')
region = src[start:end]

before = region
region = re.sub(r'\b(row|v|wrote|i|r|f)_\b', r'dil_\1_', region)
region = region.replace('"p0_"', '"dil_p0_"').replace('&p0_', '&dil_p0_').replace('"p" + std::to_string(i + 1) + "_"', '"dil_p" + std::to_string(i + 1) + "_"')
region = region.replace('std::string ptr = "p0_";', 'std::string ptr = "dil_p0_";')

changed = sum(1 for a, b in zip(before.splitlines(), region.splitlines()) if a != b)
io.open(path, 'w', encoding='utf-8', newline='').write(src[:start] + region + src[end:])
print('renamed emitter locals in', path, '-', changed, 'lines changed')
