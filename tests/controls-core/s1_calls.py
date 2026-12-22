"""v10 stage 1: `Theme.dark = x` reaches the global write (it was taken for a
path), header:/footer: on an instance with such slots are slot values, and a
handler calls an instance's functions: `toggle.toggle()`, `popup.open()`."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patchlib import Patch

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')
C = os.path.join(ROOT, 'dil', 'compiler')

p = Patch(os.path.join(C, 'dil_ast.h'))
p.rep(r'''    HandleMethod,  // on a handle, object: ref_what 'd' destroy(), 'f' a function (func)
''', r'''    HandleMethod,  // on a handle, object: ref_what 'd' destroy(), 'f' a function (func)
    InstanceMethod, // v10: a function of a component held here: ref_elem, func; only ever
                    // called by a statement
''')
p.save()

p = Patch(os.path.join(C, 'dil_sema.cpp'))
p.rep(r'''    static bool is_path_target(const Expr& t, Env& env)
    {
        if (t.kind == ExprKind::Index)
            return true;
        if (t.kind != ExprKind::Member)
            return false;
        const Expr& base = *t.a[0];
        if (base.kind != ExprKind::Ident || is_local_or_param(env, base.text))
            return true;
        const std::string& q = base.text;
        return !(q == "parent" || is_component_name(env, q) || find_id(*env.info, q, env.elem));
    }''', r'''    bool is_path_target(const Expr& t, Env& env) const
    {
        if (t.kind == ExprKind::Index)
            return true;
        if (t.kind != ExprKind::Member)
            return false;
        const Expr& base = *t.a[0];
        if (base.kind != ExprKind::Ident || is_local_or_param(env, base.text))
            return true;
        const std::string& q = base.text;
        return !(q == "parent" || is_component_name(env, q) || find_id(*env.info, q, env.elem) ||
                 find_global(q));
    }''')

p.rep(r'''        const bool timer = !on.instance_of && on.kind == "Timer";
        const bool known = e.text == "start" || e.text == "stop" || e.text == "restart";
''', r'''        // v10: a function the instance's component declares.
        if (on.instance_of)
            for (const FuncDecl& fn : on.instance_of->funcs)
                if (fn.name == e.text)
                {
                    if (in_binding(env))
                    {
                        d_.error(e.loc, "a binding cannot call '" + e.qual + "." + e.text +
                                        "', a function of " + on.instance_of->name +
                                        "; call it from a handler");
                        check_args(e, env, nullptr);
                        return e.type = Type::Unknown;
                    }
                    if (!sees_block_element(env, on))
                    {
                        d_.error(e.loc, "'" + e.qual + "' is inside a repeated block, and there is "
                                        "one of it per copy; call it from inside that block");
                        check_args(e, env, nullptr);
                        return e.type = Type::Unknown;
                    }
                    e.callee   = Callee::InstanceMethod;
                    e.ref_elem = &on;
                    e.func     = &fn;
                    check_args(e, env, &fn.params);
                    wrote(env, "calls '" + e.qual + "." + fn.name + "'");
                    return e.type = fn.ret;
                }

        const bool timer = !on.instance_of && on.kind == "Timer";
        const bool known = e.text == "start" || e.text == "stop" || e.text == "restart";
''')

p.rep(r'''        const auto it = components_.find(e.kind);
        const Component* of = it != components_.end() ? it->second : nullptr;
        if (!of || of->slots.empty())
            return;
''', r'''        const auto it = components_.find(e.kind);
        const Component* of = it != components_.end() ? it->second : nullptr;
        if (!of || of->slots.empty())
            return;

        // `header: Rectangle { }` is parsed as a ListView's; on an instance
        // with a slot of that name it is the slot's.
        for (ElementPtr& ch : e.children)
            if (ch && !ch->attached_as.empty() && of->find_slot(ch->attached_as))
            {
                ch->slot_name = ch->attached_as;
                ch->attached_as.clear();
            }
''')
p.save()

p = Patch(os.path.join(C, 'dil_emit.cpp'))
p.rep(r'''        // v9: row i of a model; the ListModel's other methods are statements.
        if (e.callee == Callee::ModelMethod)''', r'''        // v10: a function of a component held here.
        if (e.callee == Callee::InstanceMethod && e.ref_elem && e.func)
        {
            std::string with = args;
            if (e.func->uses_ctx)
                with = with.empty() ? std::string("c") : "c, " + with;
            return k.of(e.ref_elem) + e.ref_elem->var + ".fn_" + e.text + "(" + with + ")";
        }

        // v9: row i of a model; the ListModel's other methods are statements.
        if (e.callee == Callee::ModelMethod)''')
p.save()
print('ok')
