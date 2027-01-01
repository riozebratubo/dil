# Lists the files git says are changed whose line endings are mixed (some
# lines CRLF, some LF): what a scripted edit leaves when it writes "\n" into a
# CRLF file.  python eol_check.py [--fix]   (--fix: make each all of its
# majority ending)
import subprocess
import sys

out = subprocess.run(['git', 'status', '--porcelain'], capture_output=True, text=True).stdout
bad = 0
for line in out.splitlines():
    path = line[3:].strip().strip('"')
    try:
        data = open(path, 'rb').read()
    except (IsADirectoryError, FileNotFoundError, PermissionError):
        continue
    crlf = data.count(b'\r\n')
    lf = data.count(b'\n') - crlf
    if crlf and lf:
        bad += 1
        print('%s: %d CRLF, %d LF' % (path, crlf, lf))
        if '--fix' in sys.argv:
            data = data.replace(b'\r\n', b'\n')
            if crlf >= lf:
                data = data.replace(b'\n', b'\r\n')
            open(path, 'wb').write(data)
print('%d mixed' % bad)
