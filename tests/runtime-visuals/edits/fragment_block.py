import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

L = 'dil/compiler/dil_lexer.cpp'
P = 'dil/compiler/dil_parser.cpp'

edit(L,
'''                // `native { ... }` swallows its body whole: it is C++, not DIL.
                if (out.back().text == "native")''',
'''                // `native { ... }` swallows its body whole: it is C++, not DIL.
                // `fragment { ... }` does the same for a ShaderEffect's GLSL,
                // which is full of braces that would otherwise be read as
                // string interpolation.
                if (out.back().text == "native" || out.back().text == "fragment")''')

print('ok')
