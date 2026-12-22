"""The colour matrix replaces Brightness, Contrast and
Colorize. Their shaders leave every backend -- the GL bodies, the HLSL entry
points and fxc entries, the SPIR-V/MSL built-ins -- and the backends' effect
switches. The runtime draws those three kinds through the ColorMatrix variant
(dil_effects.cpp)."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[3]


def edit(rel, fn):
    p = ROOT / rel
    s = p.read_bytes().decode('utf-8')
    t = fn(s)
    if t == s:
        print('unchanged', rel)
        return
    p.write_bytes(t.encode('utf-8'))
    print('patched', rel)


def cut_block(s, start, end_marker):
    """Removes from the line holding `start` up to (not including) the line
    holding `end_marker`."""
    i = s.find(start)
    if i < 0:
        return s
    i = s.rfind('\n', 0, i) + 1
    j = s.find(end_marker, i)
    assert j > 0, end_marker
    j = s.rfind('\n', 0, j) + 1
    return s[:i] + s[j:]


def drop_lines(s, needles):
    out = []
    for line in s.splitlines(keepends=True):
        if any(n in line for n in needles):
            continue
        out.append(line)
    return ''.join(out)


# dilc's built-ins (SPIR-V and MSL for Vulkan and Metal).
def builtins(s):
    s = cut_block(s, 'const char* const kColorize =', '// A ShaderEffect that draws its layer as it is')
    return drop_lines(s, ['"ColorizeFrag"', '"BrightnessFrag"', '"ContrastFrag"'])


edit('dil/compiler/dil_builtin_shaders.cpp', builtins)


def gl(s):
    s = cut_block(s, '// One hue, keeping each pixel\'s lightness and its alpha. `uAmount` mixes',
                  '// What a ShaderEffect\'s own source is wrapped in.')
    return drop_lines(s, ['case EffectKind::Colorize:   body', 'case EffectKind::Brightness: body',
                          'case EffectKind::Contrast:   body'])


edit('dil/render/dil_gl.cpp', gl)


def hlsl(s):
    return cut_block(s, '// One hue, keeping each pixel\'s lightness and its alpha.',
                     '//-- shader variants')


edit('dil/render/dil_d3d11.hlsl', hlsl)


def d3d(s):
    return drop_lines(s, ['#include "kPsColorize.h"', '#include "kPsBrightness.h"', '#include "kPsContrast.h"',
                          'case EffectKind::Colorize:   i = 3', 'case EffectKind::Brightness: i = 4',
                          'case EffectKind::Contrast:   i = 5'])


edit('dil/render/dil_d3d11.cpp', d3d)


def vk(s):
    return drop_lines(s, ['sp::kColorizeFrag', 'sp::kBrightnessFrag', 'sp::kContrastFrag'])


edit('dil/render/dil_vulkan.cpp', vk)


def mtl(s):
    return drop_lines(s, ['ms::kMslColorizeFrag', 'ms::kMslBrightnessFrag', 'ms::kMslContrastFrag'])


edit('dil/render/dil_metal.mm', mtl)


def cmake(s):
    s = re.sub(r'"ps_shadow:ps_4_0:kPsShadow" "ps_colorize:ps_4_0:kPsColorize"\r?\n[ \t]*'
               r'"ps_brightness:ps_4_0:kPsBrightness" "ps_contrast:ps_4_0:kPsContrast"',
               '"ps_shadow:ps_4_0:kPsShadow"', s)
    return s


edit('dil/CMakeLists.txt', cmake)
edit('dil/preview/CMakeLists.txt', cmake)
print('ok')
