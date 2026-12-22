# DIL v4 stage 1 probe: the C++ the patched dilc will emit for the new demo,
# derived by hand from what the preview's dilc emitted last time, so that the
# new shapes are type-checked before dilc is rebuilt:
#   - functions with statement bodies, `p_` parameters and `l<n>_` locals
#   - a function that takes the frame context because it writes, and is not const
#   - if/else, for over a range, while, break, continue, return, `%`, Math
#   - handlers calling functions and emitting
#   - element writes: a replaced binding (broken_ bits, and flush() skipping it),
#     a written constant, width:/height: and length writes
#
# Slot numbers and masks are the old screen's. The probe is for the shapes: the
# slot a toggled constant colour would get borrows S_taps's index.
#
# Kept per the project's artifacts policy. Writes nothing outside
# tests/lang-logic-types/probe/.
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
os.chdir(ROOT)

GEN = 'build/arm64-v8a/dil-preview/build/gen'
OUT = 'tests/lang-logic-types/probe'
os.makedirs(OUT, exist_ok=True)


def swap(s, old, new, tag):
    assert s.count(old) == 1, f'{tag} (found {s.count(old)})'
    return s.replace(old, new)


def write(name, text):
    with open(os.path.join(OUT, name), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    print('wrote', os.path.join(OUT, name))


# ---- header -----------------------------------------------------------------------
h = open(f'{GEN}/main_screen.dil.h', encoding='utf-8').read()
words = re.search(r'dil::Bits<(\d+)> dirty_;', h).group(1)

h = swap(h, '    dil::Color fn_readable(bool on) const;\n',
         '    dil::Color fn_readable(bool p_on) const;\n'
         '    std::string fn_plural(int p_n) const;\n'
         '    std::string fn_status() const;\n'
         '    void fn_bump(const dil::Ctx& c);\n'
         '    std::string fn_meter(int p_n) const;\n'
         '    int fn_forever() const;\n'
         '    int fn_scan(int p_n) const;\n'
         '    void fn_shapes(const dil::Ctx& c);\n',
         'function declarations')

h = swap(h, '    static void h1_(void* self);\n',
         '    static void h1_(void* self);\n'
         '    static void h2_(void* self);\n'
         '    static void h3_(void* self);\n',
         'handler declarations')

ctx = '    const dil::Ctx* ctx_          = nullptr;   // set during build(), for handlers\n'
h = swap(h, ctx, ctx + f'    dil::Bits<{words}> broken_;   // bindings a handler has replaced\n',
         'broken bits')

# ---- source -----------------------------------------------------------------------
cpp = open(f'{GEN}/main_screen.dil.cpp', encoding='utf-8').read()
band = re.search(r'\b(B\d+_n_band_color) = \d+,', cpp).group(1)
flat = re.search(r'    (n\d+_)\.color = dil::Color\(0xFF342A2Au\);\n', cpp).group(1)
G = 'MainScreen_g'

cpp = swap(cpp,
    'dil::Color MainScreen::fn_readable(bool on) const\n'
    '{\n'
    '    return (on ? dil::Color(0xFFF7F2F2u) : dil::Color(0xFF998E8Eu));\n'
    '}\n',
    'dil::Color MainScreen::fn_readable(bool p_on) const\n'
    '{\n'
    '    return (p_on ? dil::Color(0xFFF7F2F2u) : dil::Color(0xFF998E8Eu));\n'
    '}\n'
    '\n'
    'std::string MainScreen::fn_plural(int p_n) const\n'
    '{\n'
    '    if (p_n == 0)\n'
    '    {\n'
    '        return "no taps";\n'
    '    }\n'
    '    else\n'
    '    {\n'
    '        if (p_n == 1)\n'
    '        {\n'
    '            return "1 tap";\n'
    '        }\n'
    '    }\n'
    '    return [&]() -> std::string { std::string s_; dil::append(s_, p_n); dil::append(s_, " taps"); return s_; }();\n'
    '}\n'
    '\n'
    'std::string MainScreen::fn_status() const\n'
    '{\n'
    '    return [&]() -> std::string { std::string s_; dil::append(s_, fn_plural(taps_)); dil::append(s_, "  |  "); dil::append(s_, fps_); dil::append(s_, " fps"); return s_; }();\n'
    '}\n'
    '\n'
    'void MainScreen::fn_bump(const dil::Ctx& c)\n'
    '{\n'
    '    (void)c;\n'
    '    set_taps(dil::mod((int)((taps_ + 1)), (int)(10)));\n'
    '}\n'
    '\n'
    'std::string MainScreen::fn_meter(int p_n) const\n'
    '{\n'
    '    std::string l0_s = "[";\n'
    '    for (int l1_i = 0, e1_ = 10; l1_i < e1_; ++l1_i)\n'
    '    {\n'
    '        if (l1_i < p_n)\n'
    '        {\n'
    '            l0_s = [&]() -> std::string { std::string s_; dil::append(s_, l0_s); dil::append(s_, "#"); return s_; }();\n'
    '            continue;\n'
    '        }\n'
    '        l0_s = [&]() -> std::string { std::string s_; dil::append(s_, l0_s); dil::append(s_, "."); return s_; }();\n'
    '    }\n'
    '    return [&]() -> std::string { std::string s_; dil::append(s_, l0_s); dil::append(s_, "]"); return s_; }();\n'
    '}\n'
    '\n'
    'int MainScreen::fn_forever() const\n'
    '{\n'
    '    int l0_k = 0;\n'
    '    while (true)\n'
    '    {\n'
    '        l0_k = (l0_k + 1);\n'
    '        if (l0_k == 5)\n'
    '        {\n'
    '            return l0_k;\n'
    '        }\n'
    '    }\n'
    '}\n'
    '\n'
    'int MainScreen::fn_scan(int p_n) const\n'
    '{\n'
    '    int l0_found = (-1);\n'
    '    for (int l1_i = 0, e1_ = p_n; l1_i < e1_; ++l1_i)\n'
    '    {\n'
    '        if (dil::mod((int)(l1_i), (int)(7)) == 6)\n'
    '        {\n'
    '            l0_found = l1_i;\n'
    '            break;\n'
    '        }\n'
    '    }\n'
    '    return l0_found;\n'
    '}\n'
    '\n'
    'void MainScreen::fn_shapes(const dil::Ctx& c)\n'
    '{\n'
    '    (void)c;\n'
    '    [[maybe_unused]] float l0_r = ((float)(taps_) / (float)(2));\n'
    '    int l1_k = 0;\n'
    '    while (l1_k < 10)\n'
    '    {\n'
    '        l1_k = (l1_k + 1);\n'
    '        if (l1_k == 5)\n'
    '        {\n'
    '            break;\n'
    '        }\n'
    '    }\n'
    '    n_band_.w_mode = dil::SizeMode::Affine;\n'
    '    n_band_.w_frac = (0.5f) - ((0.0f - 20.0f));\n'
    '    n_band_.w_off = ((0.0f - 20.0f)) * c.scale;\n'
    f'    broken_.set({G}::{band});\n'
    f'    dirty_.or_mask({G}::kMasks[{G}::{band}]);\n'
    '    n_band_.radius = (4.0f) * c.scale;\n'
    '    n_band_.h_mode = dil::SizeMode::Content;\n'
    '    n_list_.set_offset((0.0f) * c.scale);\n'
    '    set_taps(dil::floor_i((float)(((float)(taps_) / (float)(2)))));\n'
    '    emit_tapped(dil::mod((int)(taps_), (int)(7)));\n'
    '    [[maybe_unused]] std::string l2_m = [&]() -> std::string { std::string s_; dil::append(s_, fn_meter(taps_)); dil::append(s_, "   tap the square"); return s_; }();\n'
    '    [[maybe_unused]] float l3_q = dil::mod((float)(1.5f), (float)(taps_));\n'
    '    [[maybe_unused]] int l4_z = dil::round_i((float)(-2.5f)) + dil::ceil_i((float)(0.5f)) + dil::trunc_i((float)(1.5f)) + fn_forever() + fn_scan(20);\n'
    '}\n',
    'functions')

handler_head = ('    MainScreen& self = *static_cast<MainScreen*>(self_);\n'
                '    const dil::Ctx& c = *self.ctx_;   // handlers only run inside build()\n'
                '    (void)c;\n')

cpp = swap(cpp,
    '    self.set_taps((self.taps_ + 1));\n'
    '    self.emit_tapped(self.taps_);\n'
    '}\n',
    '    self.fn_bump(c);\n'
    '    self.emit_tapped(self.taps_);\n'
    '}\n'
    '\n'
    'void MainScreen::h2_(void* self_)\n'
    '{\n' + handler_head +
    '    self.n_band_.color = dil::Color(0xFF30A0E0u);\n'
    f'    self.broken_.set({G}::{band});\n'
    f'    self.dirty_.or_mask({G}::kMasks[{G}::{band}]);\n'
    '}\n'
    '\n'
    'void MainScreen::h3_(void* self_)\n'
    '{\n' + handler_head +
    f'    self.{flat}.color = ((self.{flat}.color == dil::Color(0xFF342A2Au)) ? dil::Color(0xFF5A4A4Au) : dil::Color(0xFF342A2Au));\n'
    f'    self.dirty_.or_mask({G}::kMasks[{G}::S_taps]);\n'
    '}\n',
    'handlers')

cpp = swap(cpp,
    f'        if (dirty_.test({G}::{band}))\n',
    f'        if (dirty_.test({G}::{band}) && !broken_.test({G}::{band}))\n',
    'flush skips a replaced binding')

cpp = swap(cpp,
    'n_label_.text = [&]() -> std::string { std::string s_; dil::append(s_, taps_); '
    'dil::append(s_, " taps  |  "); dil::append(s_, fps_); dil::append(s_, " fps"); return s_; }();\n',
    'n_label_.text = fn_status();\n',
    'label calls status()')

cpp = swap(cpp,
    'dil::append(s_, (n_grid_.frame.w / c.scale));',
    'dil::append(s_, dil::round_i((float)((n_grid_.frame.w / c.scale))));',
    'Math.round in the grid text')

write('main_screen.dil.h', h)
write('main_screen.dil.cpp', cpp)
print('band colour slot:', band, '| constant-colour cell:', flat)
