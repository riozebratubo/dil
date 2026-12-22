"""Adds /MP to the cl command line of every raw-cl.exe script suite that
tests/dil-test.ps1 runs, so each one compiles its sources on every core instead
of one at a time. Every suite already passes /Fo<dir>\\ (a directory), which
/MP needs. Idempotent: a line that already has /MP is left alone.

    python tests/harness/parallel/add-mp.py [--dry-run]
"""
import pathlib
import re
import sys

root = pathlib.Path(__file__).resolve().parents[3]
listing = (root / 'tests' / 'dil-test.ps1').read_text(encoding='utf-8')
start = listing.index('$ScriptSuites = @(')
end = listing.index(')', listing.index("pin-leak-test.ps1"))
suites = re.findall(r"'([^']+\.ps1)'", listing[start:end])

dry = '--dry-run' in sys.argv
pattern = re.compile(r'"cl /nologo (?!/MP)(?=/std:)')
changed = skipped = 0
for rel in suites:
    path = root / rel.replace('\\', '/')
    raw = path.read_bytes()
    text = raw.decode('utf-8')
    new, n = pattern.subn('"cl /nologo /MP ', text)
    if n == 0:
        print(f'unchanged {rel}' + (' (already /MP)' if '/MP' in text else ' (no cl line)'))
        skipped += 1
        continue
    if n != 1:
        print(f'note      {rel}: {n} cl lines')
    if not dry:
        path.write_bytes(new.encode('utf-8'))
    print(f'/MP       {rel}')
    changed += 1
print(f'{changed} changed, {skipped} unchanged')
