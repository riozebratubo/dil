# DIL v4 stage 2 probe: the C++ the patched dilc will emit for native bodies,
# derived by hand from the device build's generated screen (which already has
# stage 1's shapes), so they are type-checked before dilc is rebuilt:
#   - #line directives before and after every pasted body, file-scope included
#   - a native function with reads(...): const, `self` and the elements const
#   - a native function with no reads: not const, writes through self
#   - a native handler: `self`, `c` and the elements by id
#   - the element references themselves, one of them named `root`, which is
#     also the name of dil::Component's member function
#
# The #line after a body is computed the way dil_emit.cpp computes it: from the
# line the directive itself lands on.
#
# Kept per the project's artifacts policy. Writes nothing outside
# tests/lang-logic-types/probe2/.
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
os.chdir(ROOT)

GEN = 'build/arm64-v8a/gen'
OUT = 'tests/lang-logic-types/probe2'
os.makedirs(OUT, exist_ok=True)

DIL = 'ui/main_screen.dil'
CPP = 'tests/lang-logic-types/probe2/main_screen.dil.cpp'
RESTORE = '#line @RESTORE@ "' + CPP + '"'


def swap(s, old, new, tag):
    assert s.count(old) == 1, f'{tag} (found {s.count(old)})'
    return s.replace(old, new)


def write(name, text):
    with open(os.path.join(OUT, name), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    print('wrote', os.path.join(OUT, name))


def dil_line(pattern):
    for i, line in enumerate(open('ui/main_screen.dil', encoding='utf-8')):
        if re.search(pattern, line):
            return i + 1
    raise AssertionError(pattern)


IDS = [('dil::VerticalLayout', 'root', 'n_root_'), ('dil::Rectangle', 'band', 'n_band_'),
       ('dil::Text', 'label', 'n_label_'), ('dil::GridLayout', 'grid', 'n_grid_'),
       ('dil::ScrollView', 'list', 'n_list_')]


def refs(self_, const):
    return ''.join(f'    [[maybe_unused]] {const}{t}& {name} = {self_}{var};\n'
                   for t, name, var in IDS)


# ---- header -----------------------------------------------------------------------
h = open(f'{GEN}/main_screen.dil.h', encoding='utf-8').read()
h = swap(h, '    std::string fn_meter(int p_n) const;\n',
         '    std::string fn_meter(int p_n) const;\n'
         '    int fn_titleHash(const dil::Ctx& c) const;\n'
         '    void fn_poke(const dil::Ctx& c, int amount);\n',
         'native function declarations')
h = swap(h, '    static void h3_(void* self);\n',
         '    static void h3_(void* self);\n'
         '    static void h9_(void* self);\n',
         'native handler declaration')

# ---- source -----------------------------------------------------------------------
cpp = open(f'{GEN}/main_screen.dil.cpp', encoding='utf-8').read()

m = re.search(r'\n// ---- native \{ \} from (.*?) ----\n(.*?)\n// ---- end native ----\n', cpp, re.S)
assert m, 'file-scope native block'
body = m.group(2)
cpp = cpp[:m.start()] + (
    f'\n// ---- native {{ }} from {m.group(1)} ----\n'
    f'#line {dil_line(r"^native \{")} "{DIL}"\n'
    f'{body}\n'
    f'{RESTORE}\n'
    '// ---- end native ----\n') + cpp[m.end():]

hash_line = dil_line(r'function titleHash\(\) -> int reads\(title\) native \{')
cpp = swap(cpp,
    '    return [&]() -> std::string { std::string s_; dil::append(s_, l0_s); dil::append(s_, "]"); return s_; }();\n'
    '}\n',
    '    return [&]() -> std::string { std::string s_; dil::append(s_, l0_s); dil::append(s_, "]"); return s_; }();\n'
    '}\n'
    '\n'
    'int MainScreen::fn_titleHash(const dil::Ctx& c) const\n'
    '{\n'
    '    (void)c;\n'
    '    [[maybe_unused]] const MainScreen& self = *this;\n' + refs('', 'const ') +
    f'#line {hash_line} "{DIL}"\n'
    '\n'
    '        uint32_t h = 2166136261u;   // FNV-1a\n'
    '        for (char ch : self.title())\n'
    '        {\n'
    '            h ^= (uint8_t)ch;\n'
    '            h *= 16777619u;\n'
    '        }\n'
    '        return (int)(h & 0x7fffffffu);\n'
    '    \n' + RESTORE + '\n'
    '}\n'
    '\n'
    'void MainScreen::fn_poke(const dil::Ctx& c, [[maybe_unused]] int amount)\n'
    '{\n'
    '    (void)c;\n'
    '    [[maybe_unused]] MainScreen& self = *this;\n' + refs('', '') +
    f'#line {hash_line + 12} "{DIL}"\n'
    ' self.set_taps(self.taps() + amount); band.radius = 4.0f * c.scale; \n' + RESTORE + '\n'
    '}\n',
    'native functions')

handler_line = dil_line(r'onClicked: native \{')
cpp = swap(cpp,
    '    self.n_list_.set_offset((0.0f) * c.scale);\n'
    '}\n',
    '    self.n_list_.set_offset((0.0f) * c.scale);\n'
    '}\n'
    '\n'
    'void MainScreen::h9_(void* self_)\n'
    '{\n'
    '    MainScreen& self = *static_cast<MainScreen*>(self_);\n'
    '    const dil::Ctx& c = *self.ctx_;   // handlers only run inside build()\n'
    '    (void)c;\n' + refs('self.', '') +
    f'#line {handler_line} "{DIL}"\n'
    '\n'
    '                    self.set_taps(0);\n'
    '                    list.set_offset(0.0f);\n'
    '                    self.fn_poke(c, 2);\n'
    '                    self.emit_tapped(self.fn_titleHash(c));\n'
    '                \n' + RESTORE + '\n'
    '}\n',
    'native handler')

# Resolve every restoring #line to the line after the directive, as the emitter does.
lines = cpp.split('\n')
for i, line in enumerate(lines):
    if line == RESTORE:
        lines[i] = RESTORE.replace('@RESTORE@', str(i + 2))
cpp = '\n'.join(lines)
assert '@RESTORE@' not in cpp

write('main_screen.dil.h', h)
write('main_screen.dil.cpp', cpp)
print('native block at .dil line', dil_line(r'^native \{'), '| titleHash at', hash_line,
      '| native handler at', handler_line)
