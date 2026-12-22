"""Replace text in a file, keeping its line endings (CRLF or LF).

    python patch_file.py FILE OLD_FILE NEW_FILE

OLD_FILE and NEW_FILE hold the text to find and its replacement (written with LF).
Exits 1 when OLD is not found exactly once. A scratch tool for editing build
scripts whose line endings the editor tool would otherwise fight with.
"""
import sys

path, old_path, new_path = sys.argv[1:4]
raw = open(path, 'rb').read()
crlf = b'\r\n' in raw
text = raw.decode('utf-8').replace('\r\n', '\n')
old = open(old_path, 'rb').read().decode('utf-8').replace('\r\n', '\n')
new = open(new_path, 'rb').read().decode('utf-8').replace('\r\n', '\n')
if text.count(old) != 1:
    print('found %d times: %r' % (text.count(old), old[:60]))
    sys.exit(1)
text = text.replace(old, new)
if crlf:
    text = text.replace('\n', '\r\n')
open(path, 'wb').write(text.encode('utf-8'))
