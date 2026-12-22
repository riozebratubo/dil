#!/usr/bin/env python3
"""The `dilc --dump-qry` decisions the qry-*-dtest.ps1 scripts check before building: for each
"query<TAB>has|none<TAB>text<TAB>is_regex" the dump's section of that query must (not) say the text; a query
of '' means the whole dump. Usage: dtest_dumpcheck.py <dilc> <dilc args...> -- <check>..."""
import re
import subprocess
import sys

dilc = sys.argv[1]
i = sys.argv.index('--')
args, checks = sys.argv[2:i], sys.argv[i + 1:]
r = subprocess.run([dilc] + args, capture_output=True, text=True)
dump = (r.stdout + r.stderr).replace('\r\n', '\n')
bad = 0
for c in checks:
    q, kind, text, rx = c.split('\t')
    if q:
        m = re.search(r'(?ms)^query [\w.]*\b%s\b.*?^\}' % re.escape(q), dump)
        if not m:
            print('FAIL dump: no query %s in the dump' % q)
            bad += 1
            continue
        sec = m.group(0)
    else:
        sec = dump
    found = (re.search(text, sec) is not None) if rx == '1' else (text in sec)
    if kind == 'has' and not found:
        print("FAIL dump: %s should say '%s'" % (q or 'the dump', text))
        bad += 1
    if kind == 'none' and found:
        print("FAIL dump: %s should not say '%s'" % (q or 'the dump', text))
        bad += 1
if bad:
    print('%d decision(s) in --dump-qry are not what the .qry is meant to show' % bad)
    sys.exit(1)
print('dump: %d statements as expected' % len(checks))
