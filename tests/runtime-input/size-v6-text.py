# What v6's keyboard, focus and text editing (stages 4 and 5) come to in
# libmain.so, by piece, from the symbol table of the unstripped build, and the
# largest of their symbols.
#
#   python tests/runtime-input/size-v6-text.py [path/to/libmain.so]
#
# A floor, as size-v6.py's numbers are: -flto and --icf=all inline much of this
# into the generated screen, so the stripped size before and after is the honest
# number.
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SDK  = os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk')

GROUPS = [
    ('TextInput and TextEdit (dil_textinput.cpp)', r'dil::TextInput|dil::TextEdit'),
    ('TextBuffer (dil_textbuffer.cpp)', r'dil::TextBuffer'),
    ('validators and patterns (dil_validator.cpp)',
     r'dil::(Int|Double|RegularExpression)?Validator|dil::RegexProgram|dil::regex_state'),
    ('font interface (dil_font.cpp)', r'dil::font::'),
    ('UTF-8 and the clipboard', r'dil::utf(8|32)_of|clipboard'),
    ('overlay (dil_input.cpp)', r'dil::overlay::|OverlayLayer'),
    ('input method bridge and its dex',
     r'dil::ime_|dil::anon::(ime_|native_|java_string|utf8_string)|ImeBridge|kInputDex|load_bridge'),
    ('focus, Keys, KeyNavigation, Shortcut (dil_focus.cpp)',
     r'dil::focus::|dil::KeysAttached|dil::KeyNavigationAttached|dil::Shortcut|dil::FocusScope|'
     r'dil::Item::(set_focus|has_focus|active_focus|force_active_focus)|focus_forget'),
    ('Android key holding', r'dil::android::(hold_key|finish_keys|release_keys)'),
]


def main(argv):
    so = argv[0] if argv else os.path.join(ROOT, 'build', 'arm64-v8a', 'libmain.so')
    ndk = sorted(os.listdir(os.path.join(SDK, 'ndk')))[-1]
    nm = os.path.join(SDK, 'ndk', ndk, 'toolchains', 'llvm', 'prebuilt', 'windows-x86_64', 'bin',
                      'llvm-nm.exe')
    out = subprocess.run([nm, '-C', '--print-size', '--size-sort', so],
                         capture_output=True, text=True, errors='replace').stdout

    totals = {g[0]: 0 for g in GROUPS}
    named = []
    for line in out.splitlines():
        parts = line.split(None, 3)
        if len(parts) < 4 or parts[2].lower() not in ('t', 'w', 'd', 'b', 'r', 'v'):
            continue
        try:
            size = int(parts[1], 16)
        except ValueError:
            continue
        # Match the name, not the parameters, so ime_send(dil::TextInput&) is not a TextInput's.
        name = parts[3].replace('(anonymous namespace)', 'anon').split('(')[0]
        for label, pat in GROUPS:
            if re.search(pat, name):
                totals[label] += size
                named.append((size, parts[3]))
                break

    for label, _ in GROUPS:
        print('%-54s %7d bytes' % (label, totals[label]))
    print('%-54s %7d bytes' % ('named stage 4 and 5 symbols', sum(totals.values())))
    print()
    for size, name in sorted(named, reverse=True)[:20]:
        print('%7d  %s' % (size, name[:110]))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
