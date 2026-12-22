"""svg_probes.py -- dilc review 2026-10-19, tooling area: dil_svg.cpp.

1. Writes the hand-made edge cases into tests/regress/compiler-1019/tooling/svg/
   (kept; regenerated each run).
2. Runs every .svg in the repository (build/ and .git/ aside) and every hand
   case through `dilc --compile-icons` ONE AT A TIME (a one-line manifest per
   file), so each file's verdict is its own, with a timeout per file.
3. For every hand case that compiled, syntax-checks the generated
   dil_icons.cpp with the NDK clang (the same recipe as run-probe.ps1) and
   reports constants clang refuses (inf/nan written as C++).

    python tests/regress/compiler-1019/tooling/svg_probes.py [--no-clang]

Outputs under build/compiler-1019/tooling/svg/.
"""
import glob
import os
import subprocess
import sys
import time

ROOT = r'.'
DILC = os.environ.get('DILC_EXE') or os.path.join(ROOT, 'build', 'fix1019-tooling', 'dilc.exe')
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CASES = os.path.join(HERE, 'svg')
OUT = os.path.join(ROOT, 'build', 'fix1019-tooling', 'probes', 'svg')

HAND = {}

HAND['arcs.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">
  <!-- all four flag combinations, glued flags, relative arc, zero radius, rotated, radii too small -->
  <path d="M10 10 A10 10 0 0 0 30 10 A10 10 0 0 1 50 10 A10 10 0 1 0 70 10 A10 10 0 1 1 90 10" fill="none" stroke="#000"/>
  <path d="M10 40 a5 5 0 0110 10 a5,5,0,1,1,10,10" fill="none" stroke="red"/>
  <path d="M10 70 A0 0 0 0 0 30 70 A1 1 0 0 0 50 70 A4 4 30 0 1 60 80" fill="none" stroke="blue"/>
  <path d="M70 70 A4 4 0 0 1 70 70 L80 80" fill="none" stroke="green"/>
  <path d="M 80 40 a 10 10 0 0 1 1.5 3" fill="none" stroke="black"/>
</svg>
'''

HAND['transforms.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
  <g transform="translate(10,10)">
    <g transform="scale(2)rotate(45, 5, 5)">
      <rect x="0" y="0" width="10" height="5" transform="skewX(10) matrix(1 0 0 1 2 2)"/>
    </g>
    <g transform="translate(1e1) scale(.5.5)">
      <circle cx="0" cy="0" r="4" fill="#0f0"/>
    </g>
    <g transform="translate(-1-2)rotate(90)">
      <line x1="0" y1="0" x2="10" y2="0" stroke="#000" stroke-width="2"/>
    </g>
  </g>
</svg>
'''

HAND['style.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="#123456">
  <g opacity="0.5">
    <path d="M0 0h10v10H0z" fill="#000" style="fill:#fff; fill-opacity: 50%; stroke: currentColor; stroke-width:2px"/>
    <path d="M0 0h10v10H0z" style="fill:none;display:none"/>
    <g visibility="hidden"><path d="M0 0h10v10H0z"/></g>
    <path d="M12 0h10v10H12z" fill="rgb(10%, 50%, 100%)" fill-rule="evenodd" stroke="rgba(0,0,0,.5)" stroke-linejoin="miter-clip" stroke-linecap="round"/>
    <path d="M12 12h10v10H12z" fill="#f0f8" stroke="#11223344" stroke-miterlimit="0.5"/>
    <path d="M0 12h10v10H0z" fill="transparent" stroke="GREY" stroke-width="0"/>
    <path d="M0 12h10v10H0z" fill="darkgray"/>
  </g>
</svg>
'''

HAND['style_tail.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">
  <path d="M0 0h10v10H0z" style="fill:#fff !important;;stroke:#000;"/>
  <path d="M0 0h10v10H0z" style="fill:#fff/*c*/"/>
</svg>
'''

HAND['entities.svg'] = '''<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE svg PUBLIC "-//W3C//DTD SVG 1.1//EN" "http://www.w3.org/Graphics/SVG/1.1/DTD/svg11.dtd" [
  <!ENTITY ns_svg "http://www.w3.org/2000/svg">
]>
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" xml:space="preserve">
  <title>a &amp; b &#169; &#x31;</title>
  <desc><![CDATA[ <path d="M0 0"/> ]]></desc>
  <path d="M&#x31;0 10 L20 20" stroke="#000" fill="none" data-note="&lt;&gt;&quot;&apos;"/>
</svg>
'''

HAND['illustrator_entities.svg'] = '''<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE svg PUBLIC "-//W3C//DTD SVG 1.0//EN" "http://www.w3.org/TR/2001/REC-SVG-20010904/DTD/svg10.dtd" [
  <!ENTITY ns_svg "http://www.w3.org/2000/svg">
  <!ENTITY ns_xlink "http://www.w3.org/1999/xlink">
]>
<svg xmlns="&ns_svg;" xmlns:xlink="&ns_xlink;" width="24" height="24" viewBox="0 0 24 24">
  <path d="M0 0h10v10H0z"/>
</svg>
'''

HAND['viewbox_offset.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="10 20 100 50" width="50%" height="100%">
  <rect x="10" y="20" width="100" height="50" fill="#abc"/>
</svg>
'''

HAND['units.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" width="24px" height="1.5e1">
  <rect x="1in" y="0" width="2pt" height="3mm" stroke-width="2pt" stroke="#000"/>
  <circle cx="5" cy="5" r="1cm"/>
</svg>
'''

HAND['units_em.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" width="2em" height="2em" viewBox="0 0 10 10">
  <rect width="10" height="10"/>
</svg>
'''

HAND['deep.svg'] = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10">' + '<g>' * 70 +
                    '<rect width="1" height="1"/>' + '</g>' * 70 + '</svg>\n')

HAND['inf.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10">
  <path d="M1e999 0 L0 0 L0 10 z"/>
</svg>
'''

HAND['nan.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10">
  <g transform="translate(1e999) translate(-1e999)">
    <path d="M0 0 L5 0 L0 5 z"/>
  </g>
</svg>
'''

HAND['bigwidth.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10">
  <path d="M0 0 L5 0 L0 5 z" fill="none" stroke="#000" stroke-width="1e999"/>
</svg>
'''

HAND['markers.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">
  <defs>
    <marker id="a" viewBox="0 0 10 10" refX="5" refY="5" markerWidth="6" markerHeight="6" orient="auto">
      <path d="M0 0L10 5L0 10z"/>
    </marker>
    <linearGradient id="g"><stop offset="0" stop-color="#000"/></linearGradient>
  </defs>
  <path d="M2 12 L20 12" stroke="#000" fill="none" marker-end="url(#a)"/>
  <path d="M2 18 L20 18" stroke="#000" fill="none" style="marker-end:url(#a);paint-order:stroke;stroke-dashoffset:2"/>
</svg>
'''

HAND['gradient_fill.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">
  <defs><linearGradient id="g"><stop offset="0" stop-color="#000"/></linearGradient></defs>
  <rect width="24" height="24" fill="url(#g)"/>
</svg>
'''

HAND['use.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" viewBox="0 0 24 24">
  <defs><path id="p" d="M0 0h10v10H0z"/></defs>
  <use xlink:href="#p" x="2"/>
</svg>
'''

HAND['polyline.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">
  <polyline points="0,0 10,0
     10,10" fill="none" stroke="#000"/>
  <polygon points="0 20 10 20 5 24"/>
</svg>
'''

HAND['polyline_odd.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">
  <polyline points="0,0 10,0 10" fill="none" stroke="#000"/>
</svg>
'''

HAND['rect_rx.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">
  <rect x="0" y="0" width="20" height="10" rx="3"/>
  <rect x="30" y="0" width="20" height="10" ry="3"/>
  <rect x="60" y="0" width="20" height="10" rx="50" ry="50"/>
  <rect x="0" y="30" width="-5" height="10"/>
  <rect x="0" y="50" width="20" height="10" rx="0" ry="4"/>
</svg>
'''

HAND['rect_rx_pct.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">
  <rect x="0" y="0" width="20" height="10" rx="50%"/>
</svg>
'''

HAND['implicit_cmds.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">
  <path d="M0 0 10 10 20 20" fill="none" stroke="#000"/>
  <path d="m0 30 10 10 10 10" fill="none" stroke="#000"/>
  <path d="M0 60 L10 70 Z m5 5 l1 1 H20 v-5 h-5 V70 S30 60 40 70 s10 10 20 0 Q70 50 80 70 T90 60 t5 5 c1 1 2 2 3 3" fill="none" stroke="#000"/>
  <path d="M50 50 L60 60 M70 70 L80 80" fill="none" stroke="#000"/>
</svg>
'''

HAND['after_close_number.svg'] = '''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">
  <path d="M0 0 L10 10 Z 5 5" fill="none" stroke="#000"/>
</svg>
'''

HAND['empty_root.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"/>\n'
HAND['two_roots.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><rect width="1" height="1"/></svg><svg/>\n'
HAND['text_only.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><text x="1" y="1">hi</text></svg>\n'
HAND['unquoted.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox=0 0 24 24><rect width="1" height="1"/></svg>\n'
HAND['prefixed_root.svg'] = '<svg:svg xmlns:svg="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><svg:rect width="1" height="1"/></svg:svg>\n'
HAND['foreign_root.svg'] = '<x:svg xmlns:x="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><x:rect width="1" height="1"/></x:svg>\n'
HAND['root_transform.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" transform="scale(2)"><rect width="1" height="1"/></svg>\n'
HAND['zero_viewbox.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 0 24"><rect width="1" height="1"/></svg>\n'
HAND['no_size.svg'] = '<svg xmlns="http://www.w3.org/2000/svg"><rect width="1" height="1"/></svg>\n'
HAND['nested_svg.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><svg viewBox="0 0 1 1"><rect width="1" height="1"/></svg></svg>\n'
HAND['bom.svg'] = '\ufeff<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><rect width="1" height="1"/></svg>\n'
HAND['crlf.svg'] = '<svg xmlns="http://www.w3.org/2000/svg"\r\n viewBox="0 0 24 24">\r\n<path d="M0 0\r\nL1 1"\r\n stroke="#000"/>\r\n</svg>\r\n'
HAND['amp_bare.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><rect width="1" height="1" data-x="a & b"/></svg>\n'
HAND['stroke_only_line.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><line x1="0" y1="0" x2="5" y2="5"/></svg>\n'
HAND['fill_none_root.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none"><path d="M0 0h5v5z"/></svg>\n'
HAND['hsl.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path d="M0 0h5v5z" fill="hsl(10,50%,50%)"/></svg>\n'
HAND['numbers.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path d="M.5.5L1E1 1e-1 +2-3 4.e1 5" fill="none" stroke="#000"/></svg>\n'
HAND['number_bad_exp.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path d="M1e 5 L2 2" fill="none" stroke="#000"/></svg>\n'
HAND['attr_dup.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><rect width="1" height="1" fill="#f00" fill="#0f0"/></svg>\n'
HAND['huge.svg'] = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1000 1000"><path d="M0 0' +
                    ''.join(' L%d %d' % (i % 1000, (i * 7) % 1000) for i in range(300000)) + 'z"/></svg>\n')
HAND['many_paths.svg'] = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1000 1000">' +
                          ''.join('<path d="M%d %d h1v1h-1z"/>' % (i % 1000, i // 1000) for i in range(50000)) + '</svg>\n')
HAND['dup_name_a.svg'] = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><rect width="1" height="1"/></svg>\n'


def write_hand_cases():
    os.makedirs(CASES, exist_ok=True)
    for name, text in HAND.items():
        with open(os.path.join(CASES, name), 'w', encoding='utf-8', newline='') as f:
            f.write(text)


def repo_svgs():
    out = []
    for d, dirs, names in os.walk(ROOT):
        dirs[:] = [x for x in dirs if x not in ('build', '.git', 'node_modules', '_deps')]
        for n in names:
            if n.lower().endswith('.svg'):
                out.append(os.path.join(d, n))
    return sorted(out)


def ndk_clang():
    sdk = os.environ.get('ANDROID_SDK_ROOT') or os.environ.get('ANDROID_HOME') or \
        os.path.join(os.environ.get('LOCALAPPDATA', ''), 'Android', 'Sdk')
    ndks = sorted(glob.glob(os.path.join(sdk, 'ndk', '*')))
    if not ndks:
        return None
    return os.path.join(ndks[-1], 'toolchains', 'llvm', 'prebuilt', 'windows-x86_64', 'bin', 'clang++.exe')


def compile_one(svg, outdir, name='icons/x.svg'):
    os.makedirs(outdir, exist_ok=True)
    manifest = os.path.join(outdir, 'one.icons')
    with open(manifest, 'w', encoding='utf-8', newline='') as f:
        f.write('%s\t%s\n' % (name, svg))
    t0 = time.time()
    try:
        p = subprocess.run([DILC, '--compile-icons', manifest, '-o', outdir], capture_output=True, timeout=120)
        rc, err = p.returncode, (p.stdout + p.stderr).decode('utf-8', 'replace').strip()
    except subprocess.TimeoutExpired:
        rc, err = 124, 'TIMEOUT'
    return rc, err, time.time() - t0


def main():
    write_hand_cases()
    os.makedirs(OUT, exist_ok=True)
    clang = None if '--no-clang' in sys.argv else ndk_clang()

    print('== hand cases')
    for name in sorted(HAND):
        svg = os.path.join(CASES, name)
        outdir = os.path.join(OUT, 'hand', name.replace('.svg', ''))
        rc, err, dt = compile_one(svg, outdir)
        line = '%-26s rc=%d %5.2fs  %s' % (name, rc, dt, err.replace('\n', ' | ')[:220])
        if rc == 0 and clang:
            cpp = os.path.join(outdir, 'dil_icons.cpp')
            c = subprocess.run([clang, '--target=aarch64-linux-android24', '-fsyntax-only', '-std=c++17',
                                '-fno-exceptions', '-fno-rtti', '-Wall', '-Wextra', '-I' + ROOT, cpp],
                               capture_output=True)
            if c.returncode != 0:
                msg = c.stderr.decode('utf-8', 'replace').strip().splitlines()
                line += '  CLANG FAIL: ' + ' | '.join(m for m in msg if 'error' in m)[:300]
            else:
                line += '  clang ok'
        print(line)
        sys.stdout.flush()

    # Two manifest entries with one name.
    outdir = os.path.join(OUT, 'hand', 'dup_name')
    os.makedirs(outdir, exist_ok=True)
    manifest = os.path.join(outdir, 'two.icons')
    with open(manifest, 'w', encoding='utf-8', newline='') as f:
        f.write('icons/same.svg\t%s\nicons/same.svg\t%s\n' % (os.path.join(CASES, 'dup_name_a.svg'),
                                                               os.path.join(CASES, 'arcs.svg')))
    p = subprocess.run([DILC, '--compile-icons', manifest, '-o', outdir], capture_output=True)
    print('%-26s rc=%d  %s' % ('(two entries, one name)', p.returncode,
                               (p.stdout + p.stderr).decode('utf-8', 'replace').strip().replace('\n', ' | ')))
    if p.returncode == 0:
        text = open(os.path.join(outdir, 'dil_icons.cpp')).read()
        print('    kVec entries named "icons/same.svg": %d' % text.count('"icons/same.svg"'))

    print()
    print('== repository SVGs')
    ok = fail = 0
    by_msg = {}
    slow = []
    for svg in repo_svgs():
        rel = os.path.relpath(svg, ROOT)
        outdir = os.path.join(OUT, 'repo')
        rc, err, dt = compile_one(svg, outdir)
        if dt > 1.0:
            slow.append((dt, rel))
        if rc == 0:
            ok += 1
            continue
        fail += 1
        key = err.split(': error: ')[-1][:90] if ': error: ' in err else err[:90]
        by_msg.setdefault(key, []).append(rel)
    print('%d compiled, %d refused' % (ok, fail))
    for key, files in sorted(by_msg.items(), key=lambda kv: -len(kv[1])):
        print('  %3d  %s' % (len(files), key))
        for f in files[:4]:
            print('         %s' % f)
    if slow:
        print('slow (>1 s):', slow)


if __name__ == '__main__':
    main()
