"""v10 stage 3: `overlay: true` on an element.

Its parent neither places it nor paints it: it is a member of the component
like any other, and a dil::Popup gives it a rectangle in the frame's own
coordinates and draws it over everything else. That is what a combo box's list
is, and from stage 4 a menu, a dialog and a drawer."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patchlib import Patch

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')
C = os.path.join(ROOT, 'dil', 'compiler')

p = Patch(os.path.join(C, 'dil_ast.h'))
p.rep(r'''    // v10: `background: Rectangle { }` written on an instance: the slot of the''',
      r'''    // v10: `overlay: true`: the element is drawn above the whole screen by a
    // dil::Popup rather than placed by its parent. It is still a member of the
    // component, and everything it holds is recomputed as usual.
    bool overlay = false;

    // v10: `background: Rectangle { }` written on an instance: the slot of the''')
p.save()

p = Patch(os.path.join(C, 'dil_sema.cpp'))
# The flag itself: read in the element pass, before its properties are checked.
p.rep(r'''        check_root_names(c);
        check_slots(c, info);''', r'''        check_root_names(c);
        check_slots(c, info);

        // v10: `overlay: true`, which takes the element out of its parent's
        // layout. Written literally, so what is in the overlay is known here
        // rather than only while it runs.
        for (Element* e : info.elements)
            for (size_t i = 0; i < e->props.size();)
            {
                Assignment& a = e->props[i];
                if (a.name != "overlay")
                {
                    ++i;
                    continue;
                }
                if (!a.value || a.value->kind != ExprKind::BoolLit)
                {
                    d_.error(a.loc, "'overlay' says whether an element is drawn above the screen, "
                                    "and is written true or false");
                    ++i;
                    continue;
                }
                if (!e->parent)
                {
                    d_.error(a.loc, "a component's root cannot be in the overlay; the element "
                                    "inside it that is drawn there says so");
                    ++i;
                    continue;
                }
                e->overlay = a.value->bval;
                e->props.erase(e->props.begin() + (long)i);
            }''')
p.save()

p = Patch(os.path.join(C, 'dil_emit.cpp'))
p.rep(r'''    // How a child is put into its parent: an instance's go to its default
    // property's container or, since v10, into a slot.
    static std::string child_add(const Element& parent, const Element& ch)
    {''', r'''    // Whether a child is added to its parent at all: one in the overlay is
    // drawn by a dil::Popup instead, wherever on the screen that puts it.
    static bool placed_by_parent(const Element& ch)
    {
        return !ch.overlay;
    }

    // How a child is put into its parent: an instance's go to its default
    // property's container or, since v10, into a slot.
    static std::string child_add(const Element& parent, const Element& ch)
    {''')
p.s = p.s.replace(
    'if (!ch->pseudo && !ch->is_handler && ch->attached_as.empty() && !ch->repeat)\n'
    '                    o << "    " << e->var << child_add(*e, *ch) << element_item(*ch, "") << ");\\n";',
    'if (!ch->pseudo && !ch->is_handler && ch->attached_as.empty() && !ch->repeat &&\n'
    '                    placed_by_parent(*ch))\n'
    '                    o << "    " << e->var << child_add(*e, *ch) << element_item(*ch, "") << ");\\n";')
p.save()
print('ok')
