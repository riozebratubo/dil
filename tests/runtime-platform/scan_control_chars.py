# Finds control characters (other than tab, CR and LF) in the text files git
# sees as changed or new -- what a shell heredoc leaves behind when it turns a
# `\b` or a `\f` meant for a file into the character itself.
#
#   python tests/runtime-platform/scan_control_chars.py
import os, re, subprocess

BAD = re.compile(rb'[\x00-\x08\x0b\x0c\x0e-\x1f]')
TEXT = ('.cpp', '.h', '.dil', '.md', '.txt', '.ps1', '.py', '.cmake', '.java', '.xml', '.po')

out = subprocess.run(['git', 'status', '--porcelain', '-uall'], capture_output=True, text=True).stdout
found = 0
for line in out.splitlines():
    path = line[3:].strip().strip('"')
    if ' -> ' in path:
        path = path.split(' -> ')[1]
    if not path.endswith(TEXT) and os.path.basename(path) != 'CMakeLists.txt':
        continue
    if not os.path.isfile(path):
        continue
    with open(path, 'rb') as f:
        for n, raw in enumerate(f, 1):
            if BAD.search(raw):
                found += 1
                print('%s:%d: %r' % (path, n, raw[:100]))
print('%d line(s) with control characters' % found)
