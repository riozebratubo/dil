"""v9 stage 5, slice C: a PathView's properties behind its own are an item's --
width, height, anchors -- so its own table is looked at first and the common
ones in their usual place."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

s = Patch('dil/compiler/dil_sema.cpp')
s.rep('''    if (kind == "PathView")
    {
        if (const PropSpec* p = look(kPathView, name)) return p;
        if (const PropSpec* p = look(kFree, name)) return p;
        return look(kPanel, name);
    }
    if (kind == "Path")''', '''    if (kind == "PathView")
        if (const PropSpec* p = look(kPathView, name))
            return p;
    if (kind == "Path")''')
s.rep('''    if (kind == "Flickable")
    {
        if (const PropSpec* p = look(kFlickable, name)) return p;''', '''    if (kind == "PathView")
    {
        if (const PropSpec* p = look(kFree, name)) return p;
        return look(kPanel, name);
    }
    if (kind == "Flickable")
    {
        if (const PropSpec* p = look(kFlickable, name)) return p;''')
s.save()
print('ok')
