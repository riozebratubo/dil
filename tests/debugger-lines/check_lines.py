"""Is every DIL statement in the line tables?

    py tests/debugger-lines/check_lines.py <file.dil> <generated.dil.cpp> [binary]

The lines of <file.dil> marked `// L` are the statements that must be
steppable. Checked twice:
  1. the generated .cpp names each in a `#line N "<file.dil>"` (dilc --debug-lines);
  2. with a binary (an exe with DWARF, or an unstripped .so), its DWARF line
     table has a row for each (llvm-dwarfdump --debug-line).
Exit 0 when nothing is missing.
"""
import os, re, subprocess, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
DWARFDUMP = os.path.join(ROOT, 'dil', 'third_party', 'lldb', 'bin', 'llvm-dwarfdump.exe')


def marked(dil):
    out = set()
    for n, line in enumerate(open(dil, encoding='utf-8'), 1):
        if not line.lstrip().startswith('//') and re.search(r'//\s*L\b', line):
            out.add(n)
    return out


def directive_lines(cpp, dil_name):
    out = set()
    pat = re.compile(r'^#line (\d+) "([^"]*)"')
    for line in open(cpp, encoding='utf-8'):
        m = pat.match(line)
        if m and os.path.basename(m.group(2)) == dil_name:
            out.add(int(m.group(1)))
    return out


def dwarf_lines(binary, dil_name):
    txt = subprocess.run([DWARFDUMP, '--debug-line', binary], capture_output=True, text=True,
                         errors='replace').stdout
    # Per line table: the file names, then rows "address line column file ...".
    out = set()
    files = {}
    for line in txt.splitlines():
        m = re.match(r'file_names\[\s*(\d+)\]:', line.strip())
        if m:
            cur = int(m.group(1))
            continue
        m = re.match(r'\s*name:\s*"(.*)"', line)
        if m and 'cur' in locals():
            files[cur] = m.group(1)
            continue
        if line.startswith('debug_line['):
            files = {}
        m = re.match(r'0x[0-9a-f]+\s+(\d+)\s+(\d+)\s+(\d+)\s', line)
        if m and os.path.basename(files.get(int(m.group(3)), '')) == dil_name:
            out.add(int(m.group(1)))
    return out


def main():
    dil, cpp = sys.argv[1], sys.argv[2]
    binary = sys.argv[3] if len(sys.argv) > 3 else None
    name = os.path.basename(dil)
    want = marked(dil)
    ok = True
    got = directive_lines(cpp, name)
    miss = sorted(want - got)
    print('%d marked statement lines; %d in #line directives%s' %
          (len(want), len(want & got), '' if not miss else ', MISSING ' + str(miss)))
    ok = ok and not miss
    if binary:
        got = dwarf_lines(binary, name)
        miss = sorted(want - got)
        print('line table of %s: %d of %d%s' % (os.path.basename(binary), len(want & got), len(want),
                                               '' if not miss else ', MISSING ' + str(miss)))
        ok = ok and not miss
    print('OK' if ok else 'FAILED')
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
