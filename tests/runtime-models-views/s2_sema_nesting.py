"""v9 stage 2: blocks inside blocks, and what outside a block can see of it."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

p = Patch('dil/compiler/dil_sema.cpp')
p.rep(r'''        if (e->repeat)
        {
            if (rep)
            {
                d_.error(e->loc, "a repeated block cannot hold another one yet; models "
                                 "and nested views arrive with v9");
                return;
            }
            if (parent && parent->instance_of)''', r'''        if (e->repeat)
        {
            if (parent && parent->instance_of)''')

# An element in a block is only there inside a copy of it.
p.rep(r'''    bool read_element(Expr& e, Element& el, const std::string& name, Env& env)
    {
        Slot* const s = env.slot;
''', r'''    bool read_element(Expr& e, Element& el, const std::string& name, Env& env)
    {
        Slot* const s = env.slot;

        // v9: an element inside a repeated block exists once per copy, so it
        // can only be named from inside that block.
        if (!sees_block_element(env, el))
        {
            d_.error(e.loc, "'" + element_name(el) + "' is inside a repeated block, and there is "
                            "one of it per copy; it can only be read from inside that block");
            e.type = Type::Unknown;
            return true;
        }
''')
p.rep(r'''    // The element a qualifier names, or null: an id, `parent`, or the component
    // itself by its name or its root's id.''', r'''    // Whether code running at `env` can name `el`: anything not in a block, and
    // what is in a block around the code.
    static bool sees_block_element(const Env& env, const Element& el)
    {
        if (!el.owning_repeat)
            return true;
        for (const Element* r = env.elem ? env.elem->owning_repeat : nullptr; r; r = r->owning_repeat)
            if (r == el.owning_repeat)
                return true;
        return false;
    }

    // The element a qualifier names, or null: an id, `parent`, or the component
    // itself by its name or its root's id.''')

# statements that write an element, or call its methods
p.rep(r'''        s.elem = el;

        // A property of a component held here: its own setter dirties whatever
        // inside it depends on the value, so there is nothing to break.''', r'''        s.elem = el;
        if (!sees_block_element(env, *el))
        {
            d_.error(t.loc, "'" + element_name(*el) + "' is inside a repeated block, and there is "
                            "one of it per copy; it can only be changed from inside that block");
            return;
        }

        // A property of a component held here: its own setter dirties whatever
        // inside it depends on the value, so there is nothing to break.''')
p.rep(r'''    Type element_method(Expr& e, Element& on, Env& env)
    {
        if (on.kind == "ListModel")''', r'''    Type element_method(Expr& e, Element& on, Env& env)
    {
        if (!sees_block_element(env, on))
        {
            d_.error(e.loc, "'" + element_name(on) + "' is inside a repeated block, and there is "
                            "one of it per copy; its methods can only be called from inside that block");
            check_args(e, env, nullptr);
            return e.type = Type::Unknown;
        }
        if (on.kind == "ListModel")''')
p.save()

r = Patch('dil/compiler/dil_sema.cpp')
# a ListModel is a member of the component: not one per copy
r.rep(r'''            else if (e->kind == "ListModel" || e->kind == "ListElement")
            {
                if (!e->parent)
                    d_.error(e->loc, "a component cannot be a " + e->kind + "; write one inside it");''', r'''            else if (e->kind == "ListModel" || e->kind == "ListElement")
            {
                if (!e->parent)
                    d_.error(e->loc, "a component cannot be a " + e->kind + "; write one inside it");
                if (e->kind == "ListModel" && e->owning_repeat)
                    d_.error(e->loc, "a ListModel inside a repeated block would be one per copy; "
                                     "write it outside the block");''')
r.save()
print('ok')
