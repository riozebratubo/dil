"""Live native-heap report from a heapprofd Perfetto trace, without trace_processor.

Usage:
  python -I heapprofd_report.py trace.pftrace --lib libmain.so=<unstripped libmain.so>
         [--symbolizer <llvm-symbolizer.exe>] [--top 40] [--depth 14]

Live bytes per callstack = self_allocated - self_freed of the last dump.
Frames in a library given with --lib are symbolized offline (heapprofd only has
names for libraries that ship symbols). Prints:
  1. totals,
  2. live bytes by library of the allocating frame,
  3. live bytes by the first "interesting" frame (skips allocator/libc++ glue),
  4. the top callstacks in full.
"""
import argparse, os, subprocess, sys
from collections import defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pftrace_probe import fields  # noqa: E402


def packed_or_repeated(acc, wt, v):
    if wt == 2:                     # packed varints
        i = 0
        while i < len(v):
            r = s = 0
            while True:
                c = v[i]; i += 1
                r |= (c & 0x7F) << s; s += 7
                if c < 0x80:
                    break
            acc.append(r)
    else:
        acc.append(v)


def load(path):
    strings = {}          # iid -> str (function names, build ids, mapping paths share kinds by field)
    fnames, paths, buildids = {}, {}, {}
    mappings = {}         # iid -> dict
    frames = {}           # iid -> (fname_id, mapping_id, rel_pc)
    stacks = {}           # iid -> [frame ids]
    dumps = []            # (timestamp, pid, heap_name, {callstack: (alloc, freed, nalloc, nfree)})
    data = open(path, 'rb').read()
    for f, _, pkt in fields(data):
        if f != 1:
            continue
        for pf, _, pv in fields(pkt):
            if pf == 12:                                  # InternedData
                for sf, _, sv in fields(pv):
                    if sf in (5, 16, 17):                 # function_names, build_ids, mapping_paths
                        iid = s = None
                        for a, _, b in fields(sv):
                            if a == 1: iid = b
                            elif a == 2: s = b
                        {5: fnames, 16: buildids, 17: paths}[sf][iid] = s or b''
                    elif sf == 19:                        # Mapping
                        m = {'paths': []}
                        for a, wt, b in fields(sv):
                            if a == 1: m['iid'] = b
                            elif a == 2: m['build_id'] = b
                            elif a == 4: m['start'] = b
                            elif a == 5: m['end'] = b
                            elif a == 6: m['load_bias'] = b
                            elif a == 7: packed_or_repeated(m['paths'], wt, b)
                        mappings[m['iid']] = m
                    elif sf == 6:                         # Frame
                        iid = fn = mp = pc = 0
                        for a, _, b in fields(sv):
                            if a == 1: iid = b
                            elif a == 2: fn = b
                            elif a == 3: mp = b
                            elif a == 4: pc = b
                        frames[iid] = (fn, mp, pc)
                    elif sf == 7:                         # Callstack
                        iid = 0; ids = []
                        for a, wt, b in fields(sv):
                            if a == 1: iid = b
                            elif a == 2: packed_or_repeated(ids, wt, b)
                        stacks[iid] = ids
            elif pf == 37:                                # ProfilePacket
                for sf, _, sv in fields(pv):
                    if sf != 5:                           # process_dumps
                        continue
                    pid = ts = 0; heap = b''; samples = {}
                    for a, _, b in fields(sv):
                        if a == 1: pid = b
                        elif a == 9: ts = b
                        elif a == 11: heap = b
                        elif a == 2:
                            cs = al = fr = na = nf = 0
                            for c, _, d in fields(b):
                                if c == 1: cs = d
                                elif c == 2: al = d
                                elif c == 3: fr = d
                                elif c == 5: na = d
                                elif c == 6: nf = d
                            samples[cs] = (al, fr, na, nf)
                    dumps.append((ts, pid, heap, samples))
    return fnames, paths, buildids, mappings, frames, stacks, dumps


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('trace')
    ap.add_argument('--lib', action='append', default=[], help='name=unstripped path')
    ap.add_argument('--symbolizer', default=os.path.expandvars(
        r'%LOCALAPPDATA%\Android\Sdk\ndk\27.0.12077973\toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-symbolizer.exe'))
    ap.add_argument('--top', type=int, default=40)
    ap.add_argument('--depth', type=int, default=14)
    args = ap.parse_args()

    fnames, paths, buildids, mappings, frames, stacks, dumps = load(args.trace)
    if not dumps:
        sys.exit('no process_dumps in trace')
    last_ts = max(d[0] for d in dumps)
    live = defaultdict(lambda: [0, 0])                    # callstack -> [bytes, count]
    tot_alloc = tot_freed = 0
    for ts, pid, heap, samples in dumps:
        if ts != last_ts:
            continue
        for cs, (al, fr, na, nf) in samples.items():
            live[cs][0] += al - fr; live[cs][1] += na - nf
            tot_alloc += al; tot_freed += fr
    print('dumps: %d (using ts %d, %d callstacks)' % (len(dumps), last_ts, len(live)))
    print('allocated over the run: %.1f MB, freed: %.1f MB, LIVE: %.1f MB\n'
          % (tot_alloc / 1e6, tot_freed / 1e6, (tot_alloc - tot_freed) / 1e6))

    def mpath(mid):
        m = mappings.get(mid)
        if not m: return '?'
        return '/'.join(paths.get(p, b'?').decode(errors='replace') for p in m['paths'])

    # offline symbolization for --lib libraries
    libs = dict(x.split('=', 1) for x in args.lib)
    want = defaultdict(set)
    for fid, (fn, mp, pc) in frames.items():
        base = os.path.basename(mpath(mp))
        if base in libs:
            want[base].add(pc)
    sym = {}
    for base, pcs in want.items():
        pcs = sorted(pcs)
        inp = '\n'.join(hex(p) for p in pcs) + '\n'
        out = subprocess.run([args.symbolizer, '--obj=' + libs[base], '--functions=short',
                              '--demangle', '--relative-address' if False else '--no-inlines'],
                             input=inp, capture_output=True, text=True).stdout
        blocks = [b for b in out.split('\n\n') if b.strip()]
        for p, b in zip(pcs, blocks):
            ls = b.strip().split('\n')
            loc = ls[1].replace('\\', '/') if len(ls) > 1 else ''
            loc = loc.replace(os.getcwd().replace('\\', '/') + '/', '')   # relative to where it runs
            sym[(base, p)] = '%s  [%s]' % (ls[0], loc)

    def fname(fid):
        fn, mp, pc = frames[fid]
        base = os.path.basename(mpath(mp))
        if (base, pc) in sym:
            return base, sym[(base, pc)]
        n = fnames.get(fn, b'').decode(errors='replace') if fn else ''
        return base, (n or '0x%x' % pc)

    GLUE = ('malloc', 'calloc', 'realloc', 'operator new', 'posix_memalign', 'memalign',
            'aligned_alloc', 'std::__ndk1::', 'std::__1::', '__libc_', 'heapprofd', 'je_',
            'strdup', 'allocate', '__allocate', 'construct', 'void* std::', 'dil::vec<',
            'dil::Vec<', 'dil::str', 'dil::Str', 'StrBuf', 'emplace_back', 'push_back')

    def is_glue(nm):
        # unsymbolized thunks, libc++ headers (NDK sysroot) and allocator wrappers
        return nm.startswith('??') or 'sysroot/' in nm or any(g in nm for g in GLUE)

    # frame order: detect which end of the stack is the allocator
    sample_cs = max(live, key=lambda c: live[c][0])
    ids = stacks.get(sample_cs, [])
    leaf_first = bool(ids) and any(k in fname(ids[0])[1] for k in ('malloc', 'new', 'alloc'))

    def ordered(cs):
        ids = stacks.get(cs, [])
        return ids if leaf_first else list(reversed(ids))  # leaf first

    by_lib = defaultdict(int); by_site = defaultdict(int); by_dil = defaultdict(int)
    for cs, (b, n) in live.items():
        if b <= 0: continue
        fr = [fname(i) for i in ordered(cs)]
        # allocating library = first frame outside libc/heapprofd/libc++
        lib = '?'; site = '?'
        for base, nm in fr:
            if base in ('libc.so', 'libheapprofd_client_api.so', 'libc++.so'):
                continue
            if lib == '?': lib = base
            if not is_glue(nm):
                site = '%s: %s' % (base, nm); break
        by_lib[lib] += b; by_site[site] += b
        for base, nm in fr:                  # first frame in DIL's own sources (dil/...)
            if base == 'libmain.so' and '[dil/' in nm and not is_glue(nm):
                by_dil[nm] += b; break

    def table(title, d, n):
        print(title)
        for k, v in sorted(d.items(), key=lambda kv: -kv[1])[:n]:
            print('  %9.2f MB  %s' % (v / 1e6, k))
        print()

    table('== live bytes by allocating library ==', by_lib, 20)
    table('== live bytes by first non-glue frame ==', by_site, args.top)
    table('== live bytes by first dil:: frame (libmain only) ==', by_dil, args.top)

    print('== top callstacks (leaf first) ==')
    for cs in sorted(live, key=lambda c: -live[c][0])[:args.top]:
        b, n = live[cs]
        print('--- %.2f MB in %d allocations' % (b / 1e6, n))
        for base, nm in [fname(i) for i in ordered(cs)][:args.depth]:
            print('    %-28s %s' % (base, nm[:220]))
        print()


if __name__ == '__main__':
    main()
