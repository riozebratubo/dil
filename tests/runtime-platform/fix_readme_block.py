# One-off: a heredoc turned `\b`, `\n` and `\t` in README.md's new build
# commands into control characters. Puts the two lines back.
import os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import edit_util

text, crlf = edit_util.read('README.md')
lines = text.split('\n')
start = next(i for i, l in enumerate(lines) if l.startswith('.') and 'uild.ps1 -Sample notes -Install' in l)
end = next(i for i in range(start, len(lines)) if 'preview.ps1 -Project samples\notes' in lines[i])
lines[start:end + 1] = [
    r'.\build.ps1 samples\notes -Install      # out\notes.apk, com.example.dil.notes',
    r'.\tools\preview.ps1 -Project samples\notes      # the same app on the desktop',
]
edit_util.write('README.md', '\n'.join(lines), crlf)
print('fixed lines', start + 1, 'to', end + 1)
