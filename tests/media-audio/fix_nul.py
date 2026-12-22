# Replaces a raw NUL byte inside a C++ character literal with the escape "\0".
# (A python heredoc wrote the byte itself.)
import sys

for path in sys.argv[1:]:
    data = open(path, 'rb').read()
    fixed = data.replace(b"L'\x00'", b"L'\\0'").replace(b"'\x00'", b"'\\0'")
    if fixed != data:
        open(path, 'wb').write(fixed)
        print('fixed', path)
