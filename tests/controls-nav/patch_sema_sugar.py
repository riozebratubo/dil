"""Nav.Route.x and Nav.route.push(...) in sema."""
import os

root = os.path.normpath(os.path.join(os.path.dirname(__file__), '..', '..'))
p = os.path.join(root, 'dil/compiler/dil_sema.cpp')
s = open(p, encoding='utf-8').read()


def rep(a, b):
    global s
    if b in s:
        print('already')
        return
    assert s.count(a) == 1, a[:80]
    s = s.replace(a, b, 1)


rep("""    Type member(Expr& e, Env& env)
    {
        Expr& base = *e.a[0];
""", """    Type member(Expr& e, Env& env)
    {
        Expr& base = *e.a[0];

        // Nav.Route.book: a value of the enum a .nav's routes are, which dilc
        // declares as NavRoute.
        if (base.kind == ExprKind::Member && base.text == "Route" && base.a.size() == 1 && base.a[0] &&
            base.a[0]->kind == ExprKind::Ident && !is_local_or_param(env, base.a[0]->text) &&
            (!env.info || !find_id(*env.info, base.a[0]->text, env.elem)))
            if (GlobalDecl* g = find_global(base.a[0]->text); g && g->routes)
            {
                const std::string en = g->name + "Route";
                base.kind = ExprKind::Ident;
                base.text = en;
                base.a.clear();
            }
""")

rep("""    Type method(Expr& e, Env& env)
    {
        popup_in_item(e, env);
""", """    Type method(Expr& e, Env& env)
    {
        popup_in_item(e, env);

        // Nav.book.push(42): the route, on a page of its own even when one is
        // up, which the .nav's global has as book_push.
        if (e.text == "push" && e.object && e.object->kind == ExprKind::Member &&
            e.object->a.size() == 1 && e.object->a[0] && e.object->a[0]->kind == ExprKind::Ident &&
            !is_local_or_param(env, e.object->a[0]->text) &&
            (!env.info || !find_id(*env.info, e.object->a[0]->text, env.elem)))
            if (GlobalDecl* g = find_global(e.object->a[0]->text); g && g->routes)
            {
                e.text      = e.object->text + "_push";
                ExprPtr nav = std::move(e.object->a[0]);
                e.object    = std::move(nav);
                e.qual      = g->name;
            }
""")

open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
