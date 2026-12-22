"""v10 stage 2: grouped properties on a component.

    Button : Item {
        property string icon.source: ""
        property color  icon.color: "#00000000"
    }
    Button { icon.source: "a.png"; icon { color: "red" } }

One flat property underneath -- `icon_source`, so C++ has set_icon_source() --
with the dotted spelling kept for DIL."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patchlib import Patch

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')
C = os.path.join(ROOT, 'dil', 'compiler')

p = Patch(os.path.join(C, 'dil_ast.h'))
p.rep(r'''struct PropDecl
{
    Loc         loc;
    std::string name;''', r'''struct PropDecl
{
    Loc         loc;
    std::string name;
    // v10: `property string icon.source` is written with a dot in DIL and is
    // one flat property underneath, whose name is this one with '_' for the
    // dot. Empty unless the property is written as part of a group.
    std::string dotted;''')
p.save()

p = Patch(os.path.join(C, 'dil_parser.cpp'))
p.rep(r'''        p.name = expect_ident("a property name");

        if (accept_punct(":"))''', r'''        p.name = expect_ident("a property name");

        // v10: `property string icon.source`, a property of a group.
        if (is_punct(".") && peek(1).kind == Tok::Ident)
        {
            next();
            p.dotted = p.name + "." + next().text;
            p.name   = p.dotted;
            for (char& ch : p.name)
                if (ch == '.')
                    ch = '_';
        }

        if (accept_punct(":"))''')
p.save()

p = Patch(os.path.join(C, 'dil_sema.cpp'))
p.rep(r'''    for (const PropDecl& p : e.instance_of->props)
        if (p.name == name)
            return &p;
    return nullptr;
}''', r'''    for (const PropDecl& p : e.instance_of->props)
        if (p.name == name || (!p.dotted.empty() && p.dotted == name))
            return &p;
    return nullptr;
}''')
p.rep(r'''    static PropDecl* find_prop(Component& c, const std::string& n)
    {
        for (PropDecl& p : c.props)
            if (p.name == n)
                return &p;
        return nullptr;
    }''', r'''    static PropDecl* find_prop(Component& c, const std::string& n)
    {
        for (PropDecl& p : c.props)
            if (p.name == n || (!p.dotted.empty() && p.dotted == n))
                return &p;
        return nullptr;
    }''')
p.rep(r'''            PropDecl& p = env.comp->props[i];
            if (p.name != name)
                continue;''', r'''            PropDecl& p = env.comp->props[i];
            if (p.name != name && !(!p.dotted.empty() && p.dotted == name))
                continue;''')
p.save()
print('ok')
