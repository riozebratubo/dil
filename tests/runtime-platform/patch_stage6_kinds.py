# Stage 6, part 2a: one list of element kinds.
#
# runtime_class() was a chain of `if (kind == "X") return "Y";`, which answers
# "what class is this?" but cannot be asked "what kinds are there?" -- which is
# what a "did you mean" needs. This turns the chain into a table both questions
# read, so the two can never drift.
#
# Run from the repository root:  python tests/runtime-platform/patch_stage6_kinds.py
import sys, os, re

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import edit_util

SRC = 'dil/compiler/dil_sema.cpp'


def main():
    s, crlf = edit_util.read(SRC)

    start = s.index('const char* runtime_class(const std::string& kind)\n{\n')
    end = s.index('    return nullptr;\n}\n', start) + len('    return nullptr;\n}\n')
    body = s[start:end]

    rows = []          # (kind, class)
    extra = []         # lines that are not a plain `kind == "X"` test

    line_re = re.compile(r'^\s*if \(((?:kind == "\w+"(?:\s*\|\|\s*)?)+)\)\s*$|'
                         r'^\s*if \(((?:kind == "\w+"(?:\s*\|\|\s*)?)+)\)\s*return (.+);\s*$')
    pending = None
    for line in body.split('\n'):
        if 'if (kind ==' in line or pending is not None:
            names = re.findall(r'kind == "(\w+)"', line)
            if pending is not None:
                ret = re.search(r'return (.+);', line)
                if not ret:
                    pending += names      # the test runs on over another line
                    continue
                for n in pending:
                    rows.append((n, ret.group(1)))
                pending = None
                continue
            ret = re.search(r'return (.+);', line)
            if ret:
                for n in names:
                    rows.append((n, ret.group(1)))
            else:
                pending = names
            continue
        if 'is_transform_step' in line:
            extra.append(line)

    assert rows, 'no rows parsed'
    assert not pending, pending
    assert extra, 'transform steps'

    width = max(len(k) for k, _ in rows) + 3
    table = ['// Every element kind DIL has, and the runtime class it becomes. One table,\n'
             '// because two questions are asked of it: what a kind compiles to, and -- when\n'
             '// a .dil names something that is not here -- what the nearest kind to what was\n'
             '// written is. A chain of comparisons can only answer the first.\n'
             'const ElementKind kElementKinds[] = {\n']
    for k, cls in rows:
        table.append('    { %s%s%s },\n' % (('"%s",' % k).ljust(width), ' ' * 0, cls))
    table.append('};\n\n')

    new = (''.join(table) +
           'const ElementKind* element_kinds(int& count)\n'
           '{\n'
           '    count = (int)(sizeof(kElementKinds) / sizeof(kElementKinds[0]));\n'
           '    return kElementKinds;\n'
           '}\n\n'
           'const char* runtime_class(const std::string& kind)\n'
           '{\n'
           '    for (const ElementKind& e : kElementKinds)\n'
           '        if (kind == e.name)\n'
           '            return e.cls;\n'
           '    // Rotation, Scale and Translate are one class under three names.\n'
           '    if (is_transform_step(kind))\n'
           '        return "dil::TransformStep";\n'
           '    return nullptr;\n'
           '}\n')

    s = s[:start] + new + s[end:]
    edit_util.write(SRC, s, crlf)
    print('kinds:', len(rows))


if __name__ == '__main__':
    main()
