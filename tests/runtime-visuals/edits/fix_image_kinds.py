import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

# BorderImage and AnimatedImage are items, so they take everything an item
# takes -- width, Layout.*, anchors -- before their own.
edit('dil/compiler/dil_sema.cpp',
'''    // Nor is a validator.
    if (kind == "BorderImage")                return look(kBorderImage, name);
    if (kind == "AnimatedImage")              return look(kAnimatedImage, name);
    if (kind == "FontLoader")                 return look(kFontLoader, name);''',
'''    // Nor is a validator.
    if (kind == "FontLoader")                 return look(kFontLoader, name);''')

edit('dil/compiler/dil_sema.cpp',
'    if (kind == "Image")      return look(kImage, name);',
'    if (kind == "Image")         return look(kImage, name);\n'
'    if (kind == "BorderImage")   return look(kBorderImage, name);\n'
'    if (kind == "AnimatedImage") return look(kAnimatedImage, name);')

# A provider URL is not a file, so dilc has nothing to read or embed: the
# runtime asks the provider for it when the screen runs.
edit('dil/compiler/dil_sema.cpp',
'''        if (path.find("..") != std::string::npos || path[0] == '/' ||
            (path.size() > 1 && path[1] == ':'))''',
'''        // `image://name/id` is a C++ provider's, not a file's: there is
        // nothing to read at build time and nothing to pack.
        if (path.compare(0, 8, "image://") == 0)
            return;

        if (path.find("..") != std::string::npos || path[0] == '/' ||
            (path.size() > 1 && path[1] == ':'))''')

print('image kinds fixed')
