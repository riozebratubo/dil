import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

edit('dil/compiler/dil_sema.cpp',
'''        char family = 'h';
        bool stretch_ok = true;
        if (a.name == "verticalItemAlignment")
        {
            family = 'v';
            stretch_ok = false;
        }
        else if (a.name == "horizontalItemAlignment")
        {
            stretch_ok = false;
        }''',
'''        char family = 'h';
        bool stretch_ok = true;
        if (a.name == "verticalItemAlignment" || a.name == "verticalAlignment")
        {
            family = 'v';
            // Where the content sits in the box it was given. Nothing is
            // stretched to fit: an Image has fillMode for that, and a line of
            // text is the height it is.
            stretch_ok = false;
        }
        else if (a.name == "horizontalItemAlignment" || a.name == "horizontalAlignment")
        {
            stretch_ok = false;
        }''')

print('ok')
