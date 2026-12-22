# 2026-09-23 DIL review fixes: some edits went through Python in text mode,
# which wrote LF over files the working tree keeps as CRLF. This puts CRLF
# back on every changed file that is now pure LF, and reports any control
# byte (other than tab, CR, LF) that a shell heredoc may have slipped in.
#
#   python tests/regress/crlf_and_ctrl_check.py
import subprocess

names = subprocess.run(['git', 'diff', '--name-only'], capture_output=True, text=True).stdout.split()
names += subprocess.run(['git', 'ls-files', '--others', '--exclude-standard', 'tests/regress'],
                        capture_output=True, text=True).stdout.split()
for n in names:
    b = open(n, 'rb').read()
    bad = [i for i, c in enumerate(b) if (c < 32 and c not in (9, 10, 13)) or c == 127]
    if bad:
        line = b[:bad[0]].count(b'\n') + 1
        print('CONTROL BYTE', n, 'line', line)
    if b'\r\n' not in b and b'\n' in b:
        open(n, 'wb').write(b.replace(b'\n', b'\r\n'))
        print('CRLF restored', n)
