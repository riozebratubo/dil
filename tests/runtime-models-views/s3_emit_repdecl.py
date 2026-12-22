"""v9 stage 3, B3: the classes of copies are declared at the top of their
component, publicly, so a property or function can be a handle to an inline
Component's copies before those classes are defined."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''        bool any = false;
        for (const Element* rep : info.repeats)
            if (!rep->children.empty())
            {
                if (!any)
                    o << "\n    // Declared first: a copy points at the copy it is inside.\n";
                any = true;
                o << "    class " << rep_cls(*rep) << ";\n";
            }
''', r'''        if (info.repeats.empty())
            return;
        // Public, as their declarations at the top of the class are: a handle
        // to a copy of an inline Component names its class.
        o << "\npublic:\n";
''')
e.rep(r'''        o << "\nclass " << c.name << " final : public dil::Component\n{\npublic:\n"
          << "    " << c.name << "();\n";''', r'''        o << "\nclass " << c.name << " final : public dil::Component\n{\npublic:\n";
        // The copies' classes, declared first: a copy points at the copy it is
        // inside, and a handle can name one.
        bool any_rep = false;
        for (const Element* rep : info.repeats)
            if (!rep->children.empty())
            {
                o << "    class " << rep_cls(*rep) << ";\n";
                any_rep = true;
            }
        if (any_rep)
            o << "\n";
        o << "    " << c.name << "();\n";''')
e.rep(r'''        repeat_classes(o, info);
''', r'''        repeat_classes(o, info);
        if (!info.repeats.empty())
            o << "\nprivate:\n";
''')
e.save()
print('ok')
