"""v10 stage 1: the emit half of s1_slots.py (which stopped there: two of its
replacements produce the same text, which patchlib takes for a re-run)."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patchlib import Patch

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')
C = os.path.join(ROOT, 'dil', 'compiler')

# ---------------------------------------------------------------- emit
p = Patch(os.path.join(C, 'dil_emit.cpp'))
p.rep(r'''        if (c.default_container)
            o << "\n    // Where children written inside an instance of this component go:\n"
                 "    // its `default property`, " << c.default_container->id << ".\n"
                 "    void dil_add_content_(dil::Item* it) { " << c.default_container->var
              << ".add(it); }\n";
''', r'''        if (c.default_container)
            o << "\n    // Where children written inside an instance of this component go:\n"
                 "    // its `default property`, " << c.default_container->id << ".\n"
                 "    void dil_add_content_(dil::Item* it) { " << c.default_container->var
              << ".add(it); }\n";

        // v10: an instance's own element for a slot takes the place of what the
        // holder has.
        for (const SlotDecl& s : c.slots)
            if (s.holder_elem)
                o << "    // slot " << s.name << ", held by " << s.holder << "\n"
                     "    void dil_slot_" << s.name << "_(dil::Item* it) { " << s.holder_elem->var
                  << ".children.clear(); " << s.holder_elem->var << ".add(it); }\n";
''')
p.rep(r'''            // Children written inside an instance go to whatever container its
            // `default property` names; everything else is an ordinary child.
            const char* add = e->instance_of ? ".dil_add_content_(&" : ".add(&";
            for (const ElementPtr& ch : e->children)
                if (!ch->pseudo && !ch->is_handler && ch->attached_as.empty() && !ch->repeat)
                    o << "    " << e->var << add << element_item(*ch, "") << ");\n";''',
      r'''            // Children written inside an instance go to whatever container its
            // `default property` names; everything else is an ordinary child.
            for (const ElementPtr& ch : e->children)
                if (!ch->pseudo && !ch->is_handler && ch->attached_as.empty() && !ch->repeat)
                    o << "    " << e->var << child_add(*e, *ch) << element_item(*ch, "") << ");\n";''')
_a, _b = (r'''            const char* add = e->instance_of ? ".dil_add_content_(&" : ".add(&";
            for (const ElementPtr& ch : e->children)
                if (!ch->pseudo && !ch->is_handler && ch->attached_as.empty() && !ch->repeat)
                    o << "    " << e->var << add << element_item(*ch, "") << ");\n";''',
      r'''            for (const ElementPtr& ch : e->children)
                if (!ch->pseudo && !ch->is_handler && ch->attached_as.empty() && !ch->repeat)
                    o << "    " << e->var << child_add(*e, *ch) << element_item(*ch, "") << ");\n";''')
assert p.s.count(_a) == 1, 'rep-copy add not found'
p.s = p.s.replace(_a, _b)

p.rep(r'''    void global_decls(std::ostringstream& o) const
    {''', r'''    // How a child is put into its parent: an instance's go to its default
    // property's container or, since v10, into a slot.
    static std::string child_add(const Element& parent, const Element& ch)
    {
        if (!parent.instance_of)
            return ".add(&";
        if (!ch.slot_name.empty())
            return ".dil_slot_" + ch.slot_name + "_(&";
        return ".dil_add_content_(&";
    }

    void global_decls(std::ostringstream& o) const
    {''')
p.save()
print('ok')
