# One-off repair (2026-09-23 DIL review fixes): a shell heredoc turned the
# escapes in make-pngs.py's bad_length case into raw bytes. Rewrites that case.
p = 'tests/runtime-png/make-pngs.py'
b = open(p, 'rb').read()
start = b.index(b"    with open(os.path.join(out, 'bad_length.png'), 'wb') as f:\n")
end = b.index(b"    # A palette index past the end of the palette.")
good = (b"    with open(os.path.join(out, 'bad_length.png'), 'wb') as f:\n"
        b"        f.write(b'\\x89PNG\\r\\n\\x1a\\n' + chunk(b'IHDR', body) +\n"
        b"                struct.pack('>I', 0xFFFFFFF8) + b'IDAT' + b'\\0' * 16)\n\n")
open(p, 'wb').write(b[:start] + good + b[end:])
