# tests/runtime-visuals/async-test.ps1 is the one suite that takes the runtime by
# globbing the directory rather than by naming what it needs, so stage 4's new
# translation unit joined it uninvited -- and dil_request.cpp names dil::net,
# which this test links none of. Excluded by name, beside the two that were
# already there.
import io
import sys

p = 'tests/runtime-visuals/async-test.ps1'
s = io.open(p, encoding='utf-8').read()

old = """# Every runtime translation unit: the screens are generated, so what they reach
# is not a list anyone can keep up to date by hand.
$runtime = Get-ChildItem (Join-Path $root 'dil\\runtime') -Filter '*.cpp' |
    Where-Object { $_.Name -notin @('dil_input_dex_none.cpp', 'dil_reflect.cpp') } |"""
new = """# Every runtime translation unit: the screens are generated, so what they reach
# is not a list anyone can keep up to date by hand. Three are left out --
# dil_request.cpp (v14's Request element) names dil::net, and a test with no
# Request in it links none of that.
$runtime = Get-ChildItem (Join-Path $root 'dil\\runtime') -Filter '*.cpp' |
    Where-Object { $_.Name -notin @('dil_input_dex_none.cpp', 'dil_reflect.cpp',
                                    'dil_request.cpp') } |"""
assert old in s, 'the runtime glob moved'
s = s.replace(old, new, 1)

io.open(p, 'w', encoding='utf-8').write(s)
sys.stdout.write('patched ' + p + '\n')
