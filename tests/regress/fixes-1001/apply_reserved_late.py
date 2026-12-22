# One of the 2026-10-01 edits, kept as it was applied: the reserved-name pass
# tells a property declared on the element a repeated block makes (a member of
# the copy, beside its i_ and o_) from one declared on any other child, and the
# spelling rules run first of all, on what the file itself wrote.
import os
root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
path = os.path.join(root, "dil", "compiler", "dil_sema.cpp")
s = open(path, encoding="utf-8", newline="").read()
nl = "\r\n" if "\r\n" in s else "\n"
def once(old, new):
    global s
    old, new = old.replace("\n", nl), new.replace("\n", nl)
    assert s.count(old) == 1, (old[:70], s.count(old))
    s = s.replace(old, new)

once('''        file_ = &f;
        native_elements(f);
''', '''        file_ = &f;
        check_written_names(f);   // before sema makes any name of its own
        native_elements(f);
''')
once('''        if (kind != 'p' && kind != 'b' && kind != 'i')
            return nullptr;''', '''        if (kind != 'p' && kind != 'b' && kind != 'c' && kind != 'i')
            return nullptr;''')
once('''    // `kind`: 'p' a component's property (a getter and a member of the
    // generated component), 'b' a block's property (the same, of a copy's
    // class), 'i' an id (an accessor of a container or an instance), or
    // anything else (a type, a field, a value: a C++ name of its own).''',
     '''    // `kind`: 'p' a component's property (a getter and a member of the
    // generated component), 'b' a block's property (the same, of a copy's
    // class), 'c' one declared on any other child element, 'i' an id (an
    // accessor of a container or an instance), or anything else (a type, a
    // field, a value: a C++ name of its own).''')
once('''        // What a base component wrote was checked in its own file.
        std::function<void(const Element&)> walk = [&](const Element& e) {
            if (!e.id.empty() && !e.made_id && !e.from_base)
                reserved(e.loc, e.id, "an id", 'i');
            for (const PropDecl& p : e.block_props)
                if (!e.from_base)
                    reserved(p.loc, p.name, "a property", 'b');
            for (const ElementPtr& ch : e.children)
                if (ch)
                    walk(*ch);
        };''', '''        // What a base component wrote was checked in its own file.
        // `block`: inside a repeated block, where a property is a member of
        // the copy's class.
        std::function<void(const Element&, bool)> walk = [&](const Element& e, bool block) {
            if (!e.id.empty() && !e.made_id && !e.from_base)
                reserved(e.loc, e.id, "an id", 'i');
            for (const PropDecl& p : e.block_props)
                if (!e.from_base)
                    reserved(p.loc, p.name, "a property", block ? 'b' : 'c');
            for (const ElementPtr& ch : e.children)
                if (ch)
                    walk(*ch, block || e.repeat);
        };''')
once('''            if (c.root)
                walk(*c.root);
            reserved_beside(c);''', '''            if (c.root)
                walk(*c.root, false);
            reserved_beside(c);''')
open(path, "w", encoding="utf-8", newline="").write(s)
print("applied")
