#!/usr/bin/env python3
"""Compiles and links one dtest executable with an object cache shared by every suite.

    dtest_build.py --arch x86_64|aarch64 --out <exe> [--flag F]... [--lib L]... [--sqlite] src...

Every runtime source is compiled by dozens of suites with the same flags, so objects are kept in
build/dtcache/<arch>/<flags hash>/ with a -MMD dependency file and rebuilt only when the source or a header it
named changed. x86_64 builds with this machine's clang against its headers; aarch64 uses the Debian 11 sysroot
(the flags of dil/cmake/linux-clang.cmake) and lld, to run under qemu. On a Mac both are Xcode's clang.
"""
import argparse
import concurrent.futures
import glob
import hashlib
import os
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))


def find_lld():
    for pat in (os.path.expanduser('~/android-ndk-*/android-ndk-*/toolchains/llvm/prebuilt/linux-x86_64/bin/ld.lld'),
                os.path.expanduser('~/Android/Sdk/ndk/*/toolchains/llvm/prebuilt/linux-x86_64/bin/ld.lld')):
        hits = sorted(glob.glob(pat))
        if hits:
            return hits[-1]
    from shutil import which
    return which('ld.lld')


def toolchain(arch):
    if sys.platform == 'darwin':
        # The Mac: Xcode's clang for this machine's architecture, the SDK's headers.
        a = 'arm64' if arch in ('arm64', 'aarch64') else 'x86_64'
        common = ['-arch', a, '-mmacosx-version-min=12.0']
        return ['clang++'] + common, ['clang'] + common, common
    # Both architectures build against the Debian 11 sysroot, as the apps do: the headers of what the Linux
    # layer dlopen()s (curl, Wayland, Vulkan) are only there, and the programs then need what an app needs.
    sysroot = os.path.join(ROOT, 'build', 'sysroot-' + arch)
    gcc = sorted(glob.glob(os.path.join(sysroot, 'usr/lib/gcc/%s-linux-gnu/*' % arch)))[-1]
    common = ['--target=%s-linux-gnu' % arch, '--sysroot=' + sysroot, '--gcc-install-dir=' + gcc]
    link = common + ['-fuse-ld=lld', '--ld-path=' + find_lld(), '-static-libstdc++', '-static-libgcc']
    return ['clang++'] + common, ['clang'] + common, link


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--arch', default=os.uname().machine)
    ap.add_argument('--out', required=True)
    ap.add_argument('--flag', action='append', default=[])
    ap.add_argument('--lib', action='append', default=[])
    ap.add_argument('--sqlite', action='store_true')
    ap.add_argument('--sqlite322', action='store_true', help="Android 9's SQLite 3.22.0 instead")
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    ap.add_argument('src', nargs='*')
    a = ap.parse_args()

    cxx, cc, link = toolchain(a.arch)
    # Tests are not built size-first: exceptions and RTTI stay on (dil_test.cmake's choice).
    cxxflags = ['-std=c++17', '-O1', '-g0', '-w', '-fPIC', '-pthread', '-I' + ROOT] + a.flag
    key = hashlib.sha1((' '.join(cxx + cxxflags)).encode()).hexdigest()[:10]
    cache = os.path.join(ROOT, 'build', 'dtcache', a.arch, key)
    os.makedirs(cache, exist_ok=True)

    jobs = []
    objs = []

    def obj_for(src):
        rel = os.path.relpath(os.path.abspath(src), ROOT).replace('/', '__').replace('..', 'UP')
        return os.path.join(cache, rel + '.o')

    def stale(obj, src):
        if not os.path.exists(obj):
            return True
        t = os.path.getmtime(obj)
        if os.path.getmtime(src) > t:
            return True
        dep = obj[:-2] + '.d'
        if not os.path.exists(dep):
            return True
        txt = open(dep).read().replace('\\\n', ' ')
        parts = txt.split(':', 1)[1].split() if ':' in txt else []
        for p in parts:
            if os.path.exists(p) and os.path.getmtime(p) > t:
                return True
        return False

    srcs = [os.path.abspath(x) for x in a.src]
    for src in srcs:
        src = os.path.abspath(src)
        o = obj_for(src)
        objs.append(o)
        if stale(o, src):
            if src.endswith('.mm'):
                cmd = cxx + cxxflags + ['-fobjc-arc', '-MMD', '-c', src, '-o', o]
            elif src.endswith('.c'):
                cmd = cc + ['-O1', '-g0', '-w', '-fPIC', '-I' + ROOT] + a.flag + ['-MMD', '-c', src, '-o', o]
            else:
                cmd = cxx + cxxflags + ['-MMD', '-c', src, '-o', o]
            jobs.append((src, cmd))

    if a.sqlite:
        sq = os.path.join(ROOT, 'dil/third_party/sqlite/sqlite3.c')
        if not os.path.exists(sq):
            subprocess.check_call(['cmake', '-DDIR=' + os.path.dirname(sq), '-P',
                                   os.path.join(ROOT, 'dil/sql/fetch_sqlite.cmake')])
        defs = []
        for line in open(os.path.join(ROOT, 'dil/sql/sqlite_defines.txt')):
            line = line.split('#')[0].strip()
            if line and line != 'SQLITE_OMIT_DECLTYPE':
                defs.append('-D' + line)
        # The device's list but for the API difference dilc has (dil/compiler/CMakeLists.txt).
        defs.append('-DSQLITE_ENABLE_COLUMN_METADATA')
        o = os.path.join(ROOT, 'build', 'dtcache', a.arch,
                         'sqlite3.' + hashlib.sha1(' '.join(defs).encode()).hexdigest()[:8] + '.o')
        objs.append(o)
        if not os.path.exists(o) or os.path.getmtime(sq) > os.path.getmtime(o):
            jobs.append((sq, cc + ['-O1', '-g0', '-w', '-fPIC'] + defs + ['-I' + os.path.dirname(sq), '-c', sq, '-o', o]))

    if a.sqlite322:
        # The pinned 3.22.0 and its -D list, as dil/compiler/CMakeLists.txt and req-build-dilc.ps1 build it.
        sq = os.path.join(ROOT, 'dil/third_party/sqlite-3.22.0/sqlite3.c')
        if not os.path.exists(sq):
            sys.exit('no SQLite 3.22.0 in %s (dil/sql/fetch_sqlite.cmake fetches it)' % os.path.dirname(sq))
        defs = []
        for line in open(os.path.join(ROOT, 'dil/sql/sqlite322_defines.txt')):
            line = line.split('#')[0].strip()
            if line:
                defs.append('-D' + line)
        o = os.path.join(ROOT, 'build', 'dtcache', a.arch,
                         'sqlite322.' + hashlib.sha1(' '.join(defs).encode()).hexdigest()[:8] + '.o')
        objs.append(o)
        if not os.path.exists(o) or os.path.getmtime(sq) > os.path.getmtime(o):
            jobs.append((sq, cc + ['-O1', '-g0', '-w', '-fPIC'] + defs + ['-I' + os.path.dirname(sq), '-c', sq, '-o', o]))

    failed = []

    def run(job):
        src, cmd = job
        return src, subprocess.run(cmd, capture_output=True, text=True)

    if jobs:
        with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
            for src, r in ex.map(run, jobs):
                if r.returncode != 0:
                    failed.append(src)
                    sys.stderr.write('FAILED ' + os.path.relpath(src, ROOT) + '\n' + '\n'.join(
                        l for l in r.stderr.split('\n') if 'error' in l or 'Error' in l)[:3000] + '\n')
    if failed:
        sys.exit(1)

    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    libs = ['-pthread', '-ldl'] if sys.platform != 'darwin' else \
        ['-framework', 'CoreFoundation', '-framework', 'Security', '-framework', 'Foundation', '-framework', 'Network']
    r = subprocess.run(cxx + link + objs + ['-o', a.out] + libs + a.lib, capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(r.stderr[-4000:])
        sys.exit(1)


main()
