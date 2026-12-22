#!/usr/bin/env python3
"""The target architecture's libcurl and everything it needs at run time, from Debian 11, unpacked (no root) into
build/curl-runtime-<arch>/ -- for running the aarch64 net suites under qemu-user, whose sysroot (make-sysroot.py) holds
only headers and libc: libcurl is dlopen()ed, so it is not there. Packages the sysroot already has (libc and friends)
are skipped.

    fetch-curl-runtime.py aarch64|x86_64
"""
import os
import re
import subprocess
import sys

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.abspath(os.path.join(here, '..', '..', '..'))
src = open(os.path.join(root, 'tools', 'linux', 'make-sysroot.py')).read()
src = src.rsplit('\nmain()', 1)[0]          # the helpers (load_index, get_deb, ...), without running main()
ns = {'__file__': os.path.join(root, 'tools', 'linux', 'make-sysroot.py'), '__name__': 'mk'}
exec(compile(src, 'make-sysroot.py', 'exec'), ns)

arch = sys.argv[1] if len(sys.argv) > 1 else 'aarch64'
debarch = ns['DEBARCH'][arch]
dest = os.path.join(root, 'build', 'curl-runtime-' + arch)
sysroot = os.path.join(root, 'build', 'sysroot-' + arch)
have = set()
pk = os.path.join(sysroot, 'PACKAGES')
if os.path.exists(pk):
    have = {l.split()[0] for l in open(pk)}

idx = ns['load_index'](debarch)
provides = {}
for n, f in idx.items():
    for p in f.get('Provides', '').split(','):
        p = re.sub(r'\s*[(\[].*', '', p).strip()
        if p:
            provides.setdefault(p, n)

chosen, todo = {}, ['libcurl4']
while todo:
    n = todo.pop()
    n = n if n in idx else provides.get(n, n)
    if n in chosen or n not in idx or n in have:
        continue
    chosen[n] = idx[n]
    for alts in ns['deps_of'](idx[n]):
        for alt in alts:
            real = alt if alt in idx else provides.get(alt)
            if real:
                todo.append(real)
                break

os.makedirs(dest, exist_ok=True)
for n in sorted(chosen):
    f = chosen[n]
    local = os.path.join(ns['CACHE'], os.path.basename(f['Filename']))
    ns['get_deb'](f, local)
    subprocess.check_call(['dpkg', '-x', local, dest])
print(len(chosen), 'packages ->', dest, file=sys.stderr)
