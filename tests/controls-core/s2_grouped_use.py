"""v10 stage 2: reading and writing a grouped property with its dot, inside the
component that declares it (`icon.source`, `font.pixelSize`)."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patchlib import Patch

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')
C = os.path.join(ROOT, 'dil', 'compiler')
p = Patch(os.path.join(C, 'dil_sema.cpp'))

# Reading: `icon.source` where `icon` is no element.
p.rep(r'''        else if (!(target = find_id(*env.info, q, env.elem)))
        {
            // Not an element, so a value: a component property's field, say.
            return value_member(e, env);
        }''', r'''        else if (!(target = find_id(*env.info, q, env.elem)))
        {
            // v10: a grouped property of this component, as in icon.source.
            if (component_prop(e, env, q + "." + e.text))
                return e.type;
            // Not an element, so a value: a component property's field, say.
            return value_member(e, env);
        }''')

# Writing: `icon.source = x` in a handler of the component that declares it.
p.rep(r'''        else if (t.kind == ExprKind::Member && t.a[0]->kind == ExprKind::Ident)
        {
            name = t.text;
            const std::string& q  = t.a[0]->text;
            Element*           on = nullptr;
''', r'''        else if (t.kind == ExprKind::Member && t.a[0]->kind == ExprKind::Ident)
        {
            name = t.text;
            const std::string& q  = t.a[0]->text;
            Element*           on = nullptr;

            // v10: a grouped property this component declares.
            if (!is_local_or_param(env, q) && !find_id(*env.info, q, env.elem))
                if (PropDecl* gp = find_prop(*env.comp, q + "." + name))
                {
                    s.tgt  = Target::Prop;
                    s.prop = gp;
                    assigned_.push_back({ &s, gp });
                    wrote(env, "assigns '" + q + "." + name + "'");
                    const Type got = check(*s.value, env, gp->type);
                    reject_percent(*s.value);
                    require_assignable(got, gp->type, s.value->loc, "'" + q + "." + name + "'");
                    return;
                }
''')

# ...and it is not a path into a struct.
p.rep(r'''        const std::string& q = base.text;
        return !(q == "parent" || is_component_name(env, q) || find_id(*env.info, q, env.elem) ||
                 find_global(q));''', r'''        const std::string& q = base.text;
        if (env.comp && !find_prop(*env.comp, q) && find_prop(*env.comp, q + "." + t.text))
            return false;   // v10: a grouped property, not a path into a value
        return !(q == "parent" || is_component_name(env, q) || find_id(*env.info, q, env.elem) ||
                 find_global(q));''')
p.save()
print('ok')
