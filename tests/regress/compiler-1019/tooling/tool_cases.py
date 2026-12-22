"""tool_cases.py -- the 2026-10-19 dilc review's tooling FIX round: one check per
finding (T-1 .. T-24, but T-21, which is the reqnav area's) and per improvement
that is not a .dil case (those are cases/tool_*.dil, run by cases.ps1, and
tests/tooling-format-lint/lint-cases/review1019.dil, run by lint-cases.py).

    python tests/regress/compiler-1019/tooling/tool_cases.py [--dilc <exe>]

Inputs: tooling/cases/ (the review's probes) and fixtures this script writes
under build/fix1019-tooling/tool-cases/. Every check prints PASS/FAIL and what
dilc said when it failed; the exit code is the number of failures.
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import zlib

ROOT = r'.'
HERE = os.path.dirname(os.path.abspath(__file__))
CASES = os.path.join(HERE, 'cases')
DILC = os.path.join(ROOT, 'build', 'fix1019-tooling', 'dilc.exe')
if '--dilc' in sys.argv:
    DILC = sys.argv[sys.argv.index('--dilc') + 1]
OUT = os.path.join(ROOT, 'build', 'fix1019-tooling', 'tool-cases')
CTL = ['--controls', os.path.join(ROOT, 'dil', 'controls'), '--style', 'material']

failed = 0
passed = 0


def run(*args, cwd=None):
    p = subprocess.run([DILC] + [str(a) for a in args], capture_output=True, cwd=cwd)
    return p.returncode, (p.stdout + p.stderr).decode('utf-8', 'replace')


def check(name, ok, detail=''):
    global failed, passed
    if ok:
        passed += 1
        print('PASS  ' + name)
    else:
        failed += 1
        print('FAIL  ' + name)
        for line in detail.strip().splitlines()[:12]:
            print('      ' + line)


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)


def read(path):
    with open(path, encoding='utf-8') as f:
        return f.read()


def fresh(sub):
    d = os.path.join(OUT, sub)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    return d


def catalog(po, *extra):
    d = fresh('cat_' + os.path.basename(po).replace('.', '_'))
    rc, log = run('--compile-catalog', po, '-o', d, *extra)
    stem = os.path.splitext(os.path.basename(po))[0]
    cpp = os.path.join(d, stem + '.catalog.cpp')
    return rc, log, (read(cpp) if os.path.exists(cpp) else '')


# ---- T-1 fuzzy -------------------------------------------------------------
rc, log, cpp = catalog(os.path.join(CASES, 'cat_fuzzy.po'))
check('T-1 a #, fuzzy entry is left out', rc == 0 and 'Abrir?' not in cpp and '"Fechar"' in cpp
      and '1 fuzzy left out' in log, log + cpp)
rc, log, cpp = catalog(os.path.join(CASES, 'cat_fuzzy.po'), '--use-fuzzy')
check('T-1 --use-fuzzy keeps it', rc == 0 and 'Abrir?' in cpp, log + cpp)
rc, log = run(os.path.join(CASES, 'cli_ok.dil'), '--check', '--use-fuzzy', *CTL)
check('T-1 --use-fuzzy without --compile-catalog is refused', rc == 2 and 'goes with --compile-catalog' in log, log)

# ---- T-6 entries without blank lines ----------------------------------------
rc, log, cpp = catalog(os.path.join(CASES, 'cat_noblank.po'))
check('T-6 entries with no blank line between them all compile',
      rc == 0 and '"A", "a"' in cpp and '"B", "b"' in cpp and '"menu", "C", "c"' in cpp, log + cpp)
po = os.path.join(OUT, 'noblank_fuzzy.po')
write(po, 'msgid ""\nmsgstr ""\n"Plural-Forms: nplurals=2; plural=(n != 1);\\n"\n'
          'msgid "A"\nmsgstr "a"\n#, fuzzy\nmsgid "B"\nmsgstr "b"\nmsgid "C"\nmsgstr "c"\n')
rc, log, cpp = catalog(po)
check('T-6 a fuzzy flag between unseparated entries marks only the next one',
      rc == 0 and '"A", "a"' in cpp and '"b"' not in cpp and '"C", "c"' in cpp, log + cpp)

# ---- T-7 plural families ------------------------------------------------------
families = {
    'cs': ('nplurals=3; plural=(n==1) ? 0 : (n>=2 && n<=4) ? 1 : 2;', 'Czech/Slovak', 'czech'),
    'sk': ('nplurals=3; plural=(n==1) ? 0 : (n>=2 && n<=4) ? 1 : 2;', 'Czech/Slovak', 'czech'),
    'pl': ('nplurals=3; plural=(n==1 ? 0 : n%10>=2 && n%10<=4 && (n%100<10 || n%100>=20) ? 1 : 2);',
           'Polish', 'polish'),
    'ro': ('nplurals=3; plural=(n==1 ? 0 : (n==0 || (n%100 > 0 && n%100 < 20)) ? 1 : 2);', 'Romanian',
           'romanian'),
    'lt': ('nplurals=3; plural=(n%10==1 && n%100!=11 ? 0 : n%10>=2 && (n%100<10 || n%100>=20) ? 1 : 2);',
           'Lithuanian', 'lithuanian'),
    'lv': ('nplurals=3; plural=(n%10==1 && n%100!=11 ? 0 : n != 0 ? 1 : 2);', 'Latvian', 'latvian'),
    'sl': ('nplurals=4; plural=(n%100==1 ? 0 : n%100==2 ? 1 : n%100==3 || n%100==4 ? 2 : 3);', 'Slovenian',
           'slovenian'),
    'is': ('nplurals=2; plural=(n%10!=1 || n%100==11);', 'Icelandic', 'icelandic'),
    'ga': ('nplurals=5; plural=n==1 ? 0 : n==2 ? 1 : n<7 ? 2 : n<11 ? 3 : 4;', 'Irish', 'irish'),
    'ar': ('nplurals=6; plural=(n==0 ? 0 : n==1 ? 1 : n==2 ? 2 : n%100>=3 && n%100<=10 ? 3 : n%100>=11 ? 4 : 5);',
           'Arabic', 'arabic'),
    'ru': ('nplurals=3; plural=(n%10==1 && n%100!=11 ? 0 : n%10>=2 && n%10<=4 && (n%100<10 || n%100>=20) ? 1 : 2);',
           'Slavic', None),
    'uk': ('nplurals=3; plural=n%10==1 && n%100!=11 ? 0 : n%10>=2 && n%10<=4 && (n%100<12 || n%100>14) ? 1 : 2;',
           'Slavic', None),
    'fr': ('nplurals=2; plural=(n > 1);', 'ZeroOneOther', None),
    'de': ('nplurals=2; plural=(n != 1);', 'OneOther', None),
    'ja': ('nplurals=1; plural=0;', 'None', None),
}
clang = None
sdk = os.environ.get('ANDROID_SDK_ROOT') or os.environ.get('ANDROID_HOME') or \
    os.path.join(os.environ.get('LOCALAPPDATA', ''), 'Android', 'Sdk')
ndk_dir = os.path.join(sdk, 'ndk')
if os.path.isdir(ndk_dir):
    v = sorted(os.listdir(ndk_dir))
    if v:
        clang = os.path.join(ndk_dir, v[-1], 'toolchains', 'llvm', 'prebuilt', 'windows-x86_64', 'bin', 'clang++.exe')
for lang, (header, label, fn) in families.items():
    po = os.path.join(OUT, 'plurals', lang + '.po')
    write(po, 'msgid ""\nmsgstr ""\n"Content-Type: text/plain; charset=UTF-8\\n"\n"Plural-Forms: %s\\n"\n\n'
              'msgid "%%n file(s)"\nmsgid_plural "%%n file(s)"\nmsgstr[0] "a %%n"\nmsgstr[1] "b %%n"\n'
              'msgstr[2] "c %%n"\n' % header.replace('"', '\\"'))
    rc, log, cpp = catalog(po)
    ok = rc == 0 and ('(%s)' % label) in log and 'warning' not in log
    if fn:
        ok = ok and ('&dil::i18n::plural::' + fn) in cpp and 'dil_plural_rules.h' in cpp
    else:
        ok = ok and 'dil_plural_rules.h' not in cpp and ('PluralRule::' + label) in cpp
    if ok and clang and os.path.exists(clang):
        cppf = os.path.join(OUT, 'cat_' + lang + '_po', lang + '.catalog.cpp')
        p = subprocess.run([clang, '--target=aarch64-linux-android24', '-fsyntax-only', '-std=c++17',
                            '-fno-exceptions', '-fno-rtti', '-Wall', '-Wextra', '-I' + ROOT, cppf],
                           capture_output=True)
        diag = (p.stdout + p.stderr).decode('utf-8', 'replace').strip()
        ok = p.returncode == 0 and diag == ''
        log += diag
    check('T-7 %s (%s) is recognised from its expression' % (lang, label), ok, log + cpp)
po = os.path.join(OUT, 'plurals', 'xx.po')
write(po, 'msgid ""\nmsgstr ""\n"Plural-Forms: nplurals=3; plural=(n==1 ? 0 : n==2 ? 1 : 2);\\n"\n\n'
          'msgid "Hi"\nmsgstr "Oi"\n')
rc, log, cpp = catalog(po)
check('T-7 an expression dilc does not know is warned about', rc == 0 and 'warning' in log and
      'is not a plural family dilc knows' in log, log)
po = os.path.join(OUT, 'plurals', 'yy.po')
write(po, 'msgid ""\nmsgstr ""\n"Plural-Forms: nplurals=2; plural=(n==1) ? 0 : (n>=2 && n<=4) ? 1 : 2;\\n"\n\n'
          'msgid "Hi"\nmsgstr "Oi"\n')
rc, log, cpp = catalog(po)
check('T-7 a known rule under the wrong nplurals is warned about', rc == 0 and 'which has 3 forms' in log, log)
rc, log, cpp = catalog(os.path.join(CASES, 'cat_cs.po'))
check('T-7 the review\'s cat_cs.po is Czech, not Slavic', rc == 0 and 'Czech/Slovak' in log and
      'plural::czech' in cpp, log)

# ---- T-13 escapes and duplicates ---------------------------------------------
po = os.path.join(OUT, 'escapes.po')
write(po, 'msgid ""\nmsgstr ""\n"Plural-Forms: nplurals=2; plural=(n != 1);\\n"\n\n'
          'msgid "CR"\nmsgstr "a\\rb"\n\nmsgid "Hex"\nmsgstr "\\x41\\101\\a"\n\nmsgid "Q"\nmsgstr "\\\'x\\?"\n')
rc, log, cpp = catalog(po)
check('T-13 \\r, \\x41, octal \\101 and \\a are C escapes', rc == 0 and '"a\\rb"' in cpp and
      ('"AA\\a"' in cpp or '"AA\\x07"' in cpp or '"AA\\007"' in cpp) and '"\'x?"' in cpp, log + cpp)
rc, log, cpp = catalog(os.path.join(CASES, 'cat_escapes.po'))
check('T-13 a msgid given twice is refused', rc == 1 and 'msgid "Dup"' in log and 'already translated at line' in log,
      log)

# ---- non-.po inputs ---------------------------------------------------------------
rc, log, cpp = catalog(os.path.join(CASES, 'cli_ok.dil'))
check('a .dil given to --compile-catalog is refused', rc == 2 and 'is not one' in log, log)
pot = os.path.join(OUT, 'app.pot')
write(pot, 'msgid ""\nmsgstr ""\n')
rc, log, cpp = catalog(pot)
check('a .pot given to --compile-catalog is refused', rc == 2 and 'is the template' in log, log)

# ---- .pot: header, coverage, references ------------------------------------------
d = fresh('pot')
rc, log = run('--extract-strings', os.path.join(d, 's.pot'), os.path.join(CASES, 'pot_strings.dil'), *CTL)
text = read(os.path.join(d, 's.pot')) if os.path.exists(os.path.join(d, 's.pot')) else ''
check('.pot header has MIME-Version and Content-Transfer-Encoding',
      'MIME-Version: 1.0' in text and 'Content-Transfer-Encoding: 8bit' in text, log + text)
missing = [s for s in ('InState', 'RepeatLitA', 'RepeatLitB', 'GlobalStr') if 'msgid "%s"' % s not in text]
check('T-9 dTr in a state, a repeat\'s list literal and a global default are extracted', rc == 0 and not missing,
      'missing: %s\n%s' % (missing, log))
rc, log = run('--extract-strings', os.path.join(d, 'le.pot'), os.path.join(CASES, 'pot_listelement.dil'), *CTL)
text = read(os.path.join(d, 'le.pot')) if os.path.exists(os.path.join(d, 'le.pot')) else ''
missing = [s for s in ('LeInlineA', 'LeInlineB', 'LeComponent') if 'msgid "%s"' % s not in text]
check('dTr in a ListElement (inline ListModel, and one in a Component) is extracted', rc == 0 and not missing and
      re.search(r'#: .*pot_listelement\.dil:7\nmsgid "LeInlineA"', text) is not None,
      'missing: %s\n%s\n%s' % (missing, log, text))
rc, log = run('--extract-strings', os.path.join(d, 'd.pot'), os.path.join(CASES, 'pot_derived.dil'), *CTL)
text = read(os.path.join(d, 'd.pot')) if os.path.exists(os.path.join(d, 'd.pot')) else ''
check('T-12 an inherited string names the base\'s file',
      rc == 0 and re.search(r'#: .*shared\.dil:4\nmsgid "SharedTitle"', text) and
      re.search(r'#: .*pot_derived\.dil:6\nmsgid "DerivedOwn"', text), log + text)
rc, log = run('--extract-strings', os.path.join(d, 'c.pot'), os.path.join(CASES, 'cli_ok.dil'), '--check', *CTL)
check('T-23 --extract-strings --check writes nothing', rc == 0 and not os.path.exists(os.path.join(d, 'c.pot')), log)
po = os.path.join(OUT, 'tab.dil')
write(po, 'ToolTab : Item {\n    Text { text: dTr("a\\tb") }\n}\n')
rc, log = run('--extract-strings', os.path.join(d, 't.pot'), po, *CTL)
text = read(os.path.join(d, 't.pot')) if os.path.exists(os.path.join(d, 't.pot')) else ''
check('.pot escapes a TAB as \\t', rc == 0 and 'msgid "a\\tb"' in text, log + text)

# ---- T-10 icon names ----------------------------------------------------------------
svgdir = os.path.join(HERE, '..', 'cases', 'lib', 'tool_svg')
man = os.path.join(OUT, 'dup.icons')
write(man, 'icons/same.svg\t%s\nicons/same.svg\t%s\n' % (os.path.join(svgdir, 'dup_a.svg'),
                                                        os.path.join(svgdir, 'dup_b.svg')))
rc, log = run('--compile-icons', man, '-o', fresh('icons1'))
check('T-10 two icons of one name are refused', rc == 1 and "two icons are named 'icons/same.svg'" in log, log)
write(man, 'icons/same.svg\t%s\nicons/same.svg\t%s\n' % (os.path.join(svgdir, 'dup_a.svg'),
                                                        os.path.join(svgdir, 'dup_a.svg')))
rc, log = run('--compile-icons', man, '-o', fresh('icons2'))
check('T-10 one file listed twice is one icon', rc == 0 and '1 icons' in log, log)

# ---- T-15 / T-22 dil_pack ---------------------------------------------------------
rc, log = run('--pack-assets', os.path.join(OUT, 'no-such-dir'), os.path.join(OUT, 'x.pak'))
check('T-15 --pack-assets over a missing directory fails', rc == 1 and 'is not a directory' in log and
      not os.path.exists(os.path.join(OUT, 'x.pak')), log)


def png(w, h, path):
    raw = b''.join(b'\x00' + bytes([255, 0, 0, 128]) * w for _ in range(h))

    def chunk(t, data):
        return struct.pack('>I', len(data)) + t + data + struct.pack('>I', zlib.crc32(t + data) & 0xffffffff)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) +
                chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


big = os.path.join(OUT, 'big.png')
png(300, 300, big)
ico = os.path.join(OUT, 'big.ico')
rc, log = run('--png-to-ico', big, ico)
ok = rc == 0 and os.path.exists(ico)
if ok:
    b = open(ico, 'rb').read()
    inner_w = struct.unpack('>I', b[22 + 16:22 + 20])[0]
    ok = b[6] == 0 and b[7] == 0 and inner_w == 256
    log += ' inner PNG width %d' % inner_w
check('T-22 a 300 px PNG becomes a 256 px .ico entry', ok, log)
small = os.path.join(OUT, 'small.png')
png(64, 64, small)
rc, log = run('--png-to-ico', small, os.path.join(OUT, 'small.ico'))
check('T-22 a 64 px PNG is carried as it is', rc == 0 and open(os.path.join(OUT, 'small.ico'), 'rb').read()[22:] ==
      open(small, 'rb').read(), log)
rc, log = run('--png-to-icons', big, fresh('hicolor'))
check('box_scale shared: --png-to-icons still writes the hicolor set',
      rc == 0 and os.path.exists(os.path.join(OUT, 'hicolor', '256x256', 'apps', 'icon.png')) and
      not os.path.exists(os.path.join(OUT, 'hicolor', '384x384')), log)

# ---- T-16 --with twice ----------------------------------------------------------------
qry = os.path.join(OUT, 'f.qry')
shutil.copyfile(os.path.join(ROOT, 'tools', 'dil-tooling', 'format-cases', 'query.in.qry'), qry)
other = os.path.join(OUT, 'h.qry')
write(other, 'database other {\n    version 1\n    table t {\n        id: int primary key\n    }\n}\n')
rc1, log1 = run(qry, '--check', '--with', other)
rc2, log2 = run(qry, '--check', '--with', other, '--with', other)
check('T-16 --with the same file twice reads it once', rc1 == rc2 and 'other, other' not in log2,
      'once: %s\ntwice: %s' % (log1, log2))

# ---- T-17 --style / --controls / --module ------------------------------------------
rc, log = run(os.path.join(CASES, 'cli_ok.dil'), '--check', '--controls', os.path.join(ROOT, 'dil', 'controls'),
              '--style', 'nosuchstyle')
check('T-17 --style that does not exist is said as such', rc == 2 and "no style 'nosuchstyle'" in log and
      'material' in log and "unknown name 'Theme'" not in log, log)
rc, log = run(os.path.join(CASES, 'cli_ok.dil'), '--check', '--controls', os.path.join(OUT, 'nosuchcontrols'))
check('T-17 --controls that does not exist is said as such', rc == 2 and 'is not a directory' in log, log)
rc, log = run(os.path.join(CASES, 'cli_ok.dil'), '--check', *CTL, '--module', 'nosuchmodule')
check('T-17 --module that does not exist is warned about', rc == 0 and '--module nosuchmodule' in log, log)

# ---- T-20 .dillint ---------------------------------------------------------------------
for sub, cfg, want in (
        ('dl1', '{ "rules": { "font-size-dp": "on" } }', "rule 'font-size-dp': 'on' is not a level"),
        ('dl2', 'this is not json "font-size-dp" "off"', 'not read past'),
        ('dl3', '{ "rules": { "nosuch-rule": "off" } }', "unknown rule 'nosuch-rule'")):
    d = fresh(sub)
    shutil.copyfile(os.path.join(CASES, 'lint_misc.dil'), os.path.join(d, 'm.dil'))
    write(os.path.join(d, '.dillint'), cfg + '\n')
    rc, log = run('--lint', os.path.join(d, 'm.dil'), *CTL, '--accessibility')
    check('T-20 .dillint %s: %s' % (sub, want), want in log, log)
d = fresh('dl4')
shutil.copyfile(os.path.join(CASES, 'lint_misc.dil'), os.path.join(d, 'm.dil'))
write(os.path.join(d, '.dillint'), '{ "extends": "x", "rules": { "font-size-dp": "error" } }\n')
rc, log = run('--lint', os.path.join(d, 'm.dil'), *CTL, '--accessibility')
check('T-20 a valid .dillint still escalates a rule to an error', rc == 1 and 'error:' in log and '[font-size-dp]' in log,
      log)

# ---- T-3 / T-4 / T-18 / T-19 on the review's own probes ---------------------------
rc, log = run('--lint', os.path.join(CASES, 'lint_drag.dil'), *CTL)
check('T-3 drag.target gives no self-assign', 'self-assign' not in log, log)
rc, log = run('--lint', os.path.join(CASES, 'lint_base_func.dil'), *CTL)
check('T-4 a base control\'s functions are not reported here', 'unused-function' not in log and
      'unused-signal' not in log and ':307:' not in log and ':505:' not in log, log)
rc, log = run('--lint', os.path.join(CASES, 'lint_misc.dil'), *CTL, '--accessibility')
check('T-18 a reason after -- is not read as rules', 'unknown-suppression' not in log, log)
check('T-19 disable-next-line before Column does not silence its child', re.search(r':20:\d+: .*font-size-dp', log)
      is not None and not re.search(r':11:\d+: .*font-size-dp', log), log)

# ---- T-14 non-ASCII paths --------------------------------------------------------------
for name in ('caf\u00e9', '\u65e5\u672c'):
    d = fresh(name)
    f = os.path.join(d, 'one.dil')
    write(f, 'UniOne : Item {\n    property int a: 1\n    Text { text: "{a}" }\n}\n')
    rc1, log1 = run('--lint', f, *CTL)
    rc2, log2 = run('--format', '--check', f)
    rc3, log3 = run('--format', '--write', f)
    rc4, log4 = run(f, '-o', os.path.join(d, 'out'), *CTL)
    check('T-14 --lint, --format and a compile on %s' % name.encode('unicode_escape').decode(),
          rc1 == 0 and rc2 == 0 and rc3 == 0 and rc4 == 0 and
          os.path.exists(os.path.join(d, 'out', 'one.dil.h')), '\n'.join((log1, log2, log3, log4)))
bat = read(os.path.join(ROOT, 'build', 'dilc-host', 'build.bat'))
check('T-14 build\\dilc-host\\build.bat embeds dilc.manifest', '/MANIFESTINPUT:' in bat and 'dilc.manifest' in bat)

# ---- T-23 flag interactions -------------------------------------------------------------
d = fresh('reg')
rc, log = run('--registry', os.path.join(d, 'reg.cpp'), os.path.join(CASES, 'cli_ok.dil'), '--check')
check('T-23 --registry --check writes nothing', rc == 0 and not os.path.exists(os.path.join(d, 'reg.cpp')), log)
rc, log = run(os.path.join(CASES, 'cli_ok.dil'), '--check', *CTL, '--sqlite', 'android')
check('T-23 --sqlite on a .dil without --queries is refused', rc == 2 and '--sqlite is for a .qry' in log, log)
rc, log = run(os.path.join(CASES, 'cli_ok.dil'), '--check', *CTL, '--links', 'myapp:')
check('T-23 --links on a .dil is refused', rc == 2 and '--links is for a .nav' in log, log)
rc, log = run(os.path.join(CASES, 'cli_ok.dil'), '--check', *CTL, '--image-formats', ',,webp,,bogus,')
check('T-23 --image-formats bogus is refused', rc == 2 and "not 'bogus'" in log, log)
rc, log = run(os.path.join(CASES, 'cli_ok.dil'), '--check', *CTL, '--image-formats', 'webp,avif,heic')
check('T-23 --image-formats webp,avif,heic is fine', rc == 0, log)
rc, log = run('--version', '--check')
check('T-23 --version with another argument prints the version', rc == 0 and log.startswith('dilc '), log)
rc, log = run(os.path.join(CASES, 'cli_ok.dil'), '--check', '', *CTL)
check('T-23 an empty argument is not an input', rc == 2 and 'an empty argument is not a file' in log, log)
rc, log = run('--format', '--bogus', qry)
check('T-23 --format --bogus is refused', rc == 2 and 'unknown option --bogus' in log, log)

# ---- T-24 the .dil.h/.dil.cpp pair ---------------------------------------------------------
d = fresh('wfail')
os.makedirs(os.path.join(d, 'cli_ok.dil.cpp'))
rc, log = run(os.path.join(CASES, 'cli_ok.dil'), '-o', d, *CTL)
check('T-24 a .dil.cpp that cannot be written leaves no new .dil.h', rc == 1 and
      not os.path.exists(os.path.join(d, 'cli_ok.dil.h')) and
      not any(n.endswith('.dilc-tmp') for n in os.listdir(d)), log + ' ' + str(os.listdir(d)))
d = fresh('pair_ok')
rc, log = run(os.path.join(CASES, 'cli_ok.dil'), '-o', d, *CTL)
m1 = os.path.getmtime(os.path.join(d, 'cli_ok.dil.h'))
rc2, log2 = run(os.path.join(CASES, 'cli_ok.dil'), '-o', d, *CTL)
check('T-24 an identical rerun leaves the pair alone', rc == 0 and rc2 == 0 and
      os.path.getmtime(os.path.join(d, 'cli_ok.dil.h')) == m1 and 'cli_ok.dil.cpp' in os.listdir(d) and
      not any(n.endswith('.dilc-tmp') for n in os.listdir(d)), log + log2)

# ---- --lint a/app.dil b/app.dil -o ----------------------------------------------------------
d = fresh('stem')
rc, log = run('--lint', os.path.join(CASES, 'one', 'app.dil'), os.path.join(CASES, 'two', 'app.dil'), '-o', d, *CTL)
check('two --lint inputs of one stem under -o are refused', rc == 2 and 'would both be written as app.dil.h' in log, log)
rc, log = run('--lint', os.path.join(CASES, 'one', 'app.dil'), os.path.join(CASES, 'two', 'app.dil'), *CTL)
check('...and are fine without -o', rc == 0, log)

print()
print('%d passed, %d failed' % (passed, failed))
sys.exit(failed)
