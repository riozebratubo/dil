import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

edit('dil/compiler/dil_sema.cpp',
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
        }''',
'''        char family = 'h';
        bool stretch_ok = true;
        // Where an element's own content sits in the box it was given, as
        // against where a layout puts the element itself.
        const bool content = a.name == "verticalAlignment" || a.name == "horizontalAlignment";
        if (a.name == "verticalItemAlignment" || a.name == "verticalAlignment")
        {
            family = 'v';
            stretch_ok = false;
        }
        else if (a.name == "horizontalItemAlignment" || a.name == "horizontalAlignment")
        {
            stretch_ok = false;
        }''')

edit('dil/compiler/dil_sema.cpp',
'''        a.literal = enum_word(v, family);
        if (a.literal == "stretch" && !stretch_ok)
        {
            d_.error(v.loc, is_positioner(e.parent ? parent_kind(*e.parent) : std::string())
                ? "a positioner keeps each child at its own size, so '" + a.name +
                  "' takes start, center or end"
                : "'" + a.name + "' takes start, center or end");
            return;
        }''',
'''        a.literal = enum_word(v, family);
        if (a.literal == "stretch" && !stretch_ok)
        {
            d_.error(v.loc, content
                ? "'" + a.name + "' says where the content sits in the box, and takes start, "
                  "center or end; what fills the box is " +
                  (kind_of(e) == "Text" ? std::string("the text itself")
                                        : std::string("'fillMode'"))
                : is_positioner(e.parent ? parent_kind(*e.parent) : std::string())
                ? "a positioner keeps each child at its own size, so '" + a.name +
                  "' takes start, center or end"
                : "'" + a.name + "' takes start, center or end");
            return;
        }''')

print('ok')
