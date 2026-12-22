"""Pulls the SQL out of the original an app sources, for the dil::sql test.

    python extract_sql.py an app's files <out dir>

Writes into <out dir>:
  schema.sql   every migration, in order, as `-- version N` followed by the
               statements of that migration separated by `-- @@` lines
  queries.sql  every other SQL literal in the sources that reads as a statement
               (SELECT/INSERT/UPDATE/DELETE/WITH/REPLACE/PRAGMA), separated by
               `-- @@` lines; `%1`-style placeholders are filled with the
               number 1 so the statement can be prepared

The C++ is not parsed, only its string literals: what follows `QStringLiteral(`
or `QLatin1String(` is read as the run of adjacent literals it holds.
"""
import os
import re
import sys


def read_literals(text, i):
    """From just after an opening '(', read adjacent C string literals; returns (string, index after)."""
    parts = []
    n = len(text)
    while i < n:
        while i < n and text[i] in ' \t\r\n':
            i += 1
        if text.startswith('//', i):
            while i < n and text[i] != '\n':
                i += 1
            continue
        if i < n and text[i] == '"':
            i += 1
            buf = []
            while i < n and text[i] != '"':
                if text[i] == '\\' and i + 1 < n:
                    c = text[i + 1]
                    buf.append({'n': '\n', 't': '\t', '"': '"', '\\': '\\', "'": "'"}.get(c, c))
                    i += 2
                else:
                    buf.append(text[i])
                    i += 1
            i += 1
            parts.append(''.join(buf))
        else:
            break
    return ''.join(parts), i


LITERAL_OPENERS = re.compile(r'(?:QStringLiteral|QLatin1String|QLatin1StringView)\s*\(')


def literals_of(text):
    out = []
    for m in LITERAL_OPENERS.finditer(text):
        s, end = read_literals(text, m.end())
        if s:
            out.append((m.start(), s))
    return out


def main(src, outdir):
    os.makedirs(outdir, exist_ok=True)
    db = open(os.path.join(src, 'core', 'Database.cpp'), encoding='utf-8').read()

    # ---- migrations ----
    versions = {}
    m1 = re.search(r'case 1:(.*?)case 2:', db, re.S)
    versions[1] = [s for _, s in literals_of(m1.group(1))]
    for n in range(2, 20):
        m = re.search(r'QStringList Database::schemaV%d\(\)\s*\{(.*?)\n\}' % n, db, re.S)
        if not m:
            break
        versions[n] = [s for _, s in literals_of(m.group(1))]
    with open(os.path.join(outdir, 'schema.sql'), 'w', encoding='utf-8', newline='\n') as f:
        for n in sorted(versions):
            f.write(f'-- version {n}\n')
            for s in versions[n]:
                f.write(s.strip() + '\n-- @@\n')

    # ---- everything else ----
    sql_start = re.compile(r'^\s*(SELECT|INSERT|UPDATE|DELETE|WITH|REPLACE|PRAGMA)\b', re.I)
    queries = []
    for root, _, files in os.walk(src):
        for name in files:
            if not name.endswith('.cpp'):
                continue
            path = os.path.join(root, name)
            if path.endswith(os.path.join('core', 'Database.cpp')):
                continue
            text = open(path, encoding='utf-8', errors='replace').read()
            for pos, s in literals_of(text):
                if sql_start.match(s):
                    q = re.sub(r'%L?\d+', '1', s).strip()
                    queries.append((os.path.relpath(path, src).replace('\\', '/'), q))
    seen = set()
    with open(os.path.join(outdir, 'queries.sql'), 'w', encoding='utf-8', newline='\n') as f:
        for rel, q in queries:
            if q in seen:
                continue
            seen.add(q)
            f.write(f'-- from {rel}\n{q}\n-- @@\n')
    print(f'{sum(len(v) for v in versions.values())} migration statements in {len(versions)} versions, '
          f'{len(seen)} distinct query literals')


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
