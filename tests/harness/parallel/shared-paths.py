"""Lists what each dil-test.ps1 script suite writes to or binds, so suites that
would collide when run at the same time can be found: $work/$gen/$dilc/$exe,
fixed ports, and the shared builders they call (gen-controls, req-build-dilc).

    python tests/harness/parallel/shared-paths.py
"""
import collections
import pathlib
import re

root = pathlib.Path(__file__).resolve().parents[3]
listing = (root / 'tests' / 'dil-test.ps1').read_text(encoding='utf-8')
start = listing.index('$ScriptSuites = @(')
end = listing.index(')', listing.index("pin-leak-test.ps1"))
suites = re.findall(r"'([^']+\.ps1)'", listing[start:end])

assign = re.compile(r"^\s*\$(work|gen|dilc|exe)\s*=\s*(.+)$")
port = re.compile(r"(?:--port'?,?\s*'?|port\s*=\s*|\b)(1[0-9]{4})\b")
uses = collections.defaultdict(list)
for rel in suites:
    path = root / rel.replace('\\', '/')
    if not path.exists():
        print(f'missing {rel}')
        continue
    text = path.read_text(encoding='utf-8', errors='replace')
    print(f'### {rel}')
    for line in text.splitlines():
        if line.lstrip().startswith('#'):
            continue
        m = assign.match(line)
        if m:
            print(f'  {m.group(1):5} = {m.group(2).strip()}')
            uses[(m.group(1), m.group(2).strip())].append(rel)
    for p in sorted(set(port.findall(text))):
        print(f'  port  {p}')
        uses[('port', p)].append(rel)
    for helper in ('gen-controls.ps1', 'req-build-dilc.ps1', 'build-dilc.ps1'):
        if helper in text:
            print(f'  calls {helper}')
            uses[('calls', helper)].append(rel)

print('\n=== shared by more than one suite ===')
for (kind, value), who in sorted(uses.items()):
    if len(who) > 1:
        print(f'{kind:5} {value}')
        for w in who:
            print(f'        {w}')
