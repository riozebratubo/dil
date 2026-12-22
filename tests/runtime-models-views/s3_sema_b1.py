"""v9 stage 3, slice B1 sema: handle types, Type.create(), reads, writes and calls
through a handle, `as`, and a container's created count and children."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

s = Patch('dil/compiler/dil_sema.cpp')

# ---- types -------------------------------------------------------------------
s.rep(r'''        d_.error(loc, "unknown type '" + t.name + "'");
        t = Type::Unknown;
    }

    static bool holds_model(const Type& t)''', r'''        // v9: a component's name, or Item, is the type of a handle to one.
        if (t.name == "Item")
        {
            t = handle_type("Item", nullptr);
            return;
        }
        if (const Component* hc = handle_component(t.name))
        {
            t = handle_type(hc->name, hc);
            return;
        }
        d_.error(loc, "unknown type '" + t.name + "'");
        t = Type::Unknown;
    }

    static bool holds_model(const Type& t)''')

s.rep(r'''    std::set<std::string>                    all_components_;   // including ones declared later
''', r'''    std::set<std::string>                    all_components_;   // including ones declared later
    const Component*                         current_comp_ = nullptr;   // the one being checked

    // v9 stage 3: the component a handle type names -- one already checked, or
    // the one being checked -- or null.
    const Component* handle_component(const std::string& n) const
    {
        const auto it = components_.find(n);
        if (it != components_.end())
            return it->second;
        if (current_comp_ && current_comp_->name == n)
            return current_comp_;
        return nullptr;
    }

    static Type handle_type(const std::string& name, const Component* comp)
    {
        Type t(TypeKind::Handle);
        t.name = name;
        t.comp = comp;
        return t;
    }
''')

s.rep(r'''        d_.mute(c.imported);
''', r'''        d_.mute(c.imported);
        current_comp_ = &c;
''')

# ---- the created slots, after the model revisions -----------------------------
s.rep(r'''            e->list_rev_slot = s.index;
            info.slots.push_back(std::move(s));
        }
''', r'''            e->list_rev_slot = s.index;
            info.slots.push_back(std::move(s));
        }

        // v9 stage 3: what DIL creates into each container, and a source slot
        // for each container whose count or children something reads.
        creations(c, info);
''')

# ---- interpolation -------------------------------------------------------------
s.rep(r'''                    else if (t.kind == TypeKind::List)
                        d_.error(p.expr->loc, "a list cannot be interpolated; interpolate its length "
                                              "or an element, as in {xs.length}");''', r'''                    else if (t.kind == TypeKind::List)
                        d_.error(p.expr->loc, "a list cannot be interpolated; interpolate its length "
                                              "or an element, as in {xs.length}");
                    else if (t.kind == TypeKind::Handle)
                        d_.error(p.expr->loc, "a handle cannot be interpolated; interpolate one of "
                                              "its properties, or whether it is valid");''')

# ---- calls ---------------------------------------------------------------------
s.rep(r'''        if (e.object && !component_qualified)
            return method(e, env);''', r'''        // v9: `Card.create(board, { ... })`.
        if (e.object && e.object->kind == ExprKind::Ident && e.text == "create" &&
            !is_local_or_param(env, e.qual) && !(env.info && find_id(*env.info, e.qual, env.elem)) &&
            !(component_qualified && find_func(*env.comp, "create")))
            if (const Component* made = handle_component(e.qual))
                return create_call(e, env, *made);
        if (e.object && !component_qualified)
            return method(e, env);''')
s.rep(r'''        const Type lt = check(*e.object, sub, Type::Unknown);
''', r'''        const Type lt = check(*e.object, sub, Type::Unknown);

        // v9: through a handle.
        if (lt.kind == TypeKind::Handle)
            return handle_method(e, env, lt);
''')

# ---- members -------------------------------------------------------------------
s.rep(r'''        const Type bt = check(base, sub, Type::Unknown);
        if (bt.kind == TypeKind::Unknown)
            return e.type = Type::Unknown;
''', r'''        const Type bt = check(base, sub, Type::Unknown);
        if (bt.kind == TypeKind::Unknown)
            return e.type = Type::Unknown;
        if (bt.kind == TypeKind::Handle)
            return handle_read(e, env, bt);
''')
s.rep(r'''        // The root element and the component share one namespace.
        if (target == root && component_prop(e, env, e.text))
            return e.type;
        if (read_element(e, *target, e.text, env))
            return e.type;
''', r'''        // The root element and the component share one namespace.
        if (target == root && component_prop(e, env, e.text))
            return e.type;

        // v9: what was created into a container.
        if ((e.text == "count" || e.text == "children") && can_create_into(*target) &&
            !find_spec(kind_of(*target), e.text))
            return created_read(e, env, *target);

        if (read_element(e, *target, e.text, env))
            return e.type;
''')

# ---- binary, comparison, assignability ---------------------------------------------
s.rep(r'''    Type binary(Expr& e, Env& env, Type want)
    {
        const std::string& op = e.op;
''', r'''    Type binary(Expr& e, Env& env, Type want)
    {
        const std::string& op = e.op;

        if (op == "as")
            return as_cast(e, env);
''')
s.rep(r'''    static bool compatible(Type a, Type b)
    {
        if (a == b) return true;''', r'''    static bool compatible(Type a, Type b)
    {
        if (a == b) return true;
        // Any handle compares with an Item one: the same instance or not.
        if (a.kind == TypeKind::Handle && b.kind == TypeKind::Handle)
            return !a.comp || !b.comp;''')
s.rep(r'''        if (a == b) return a;
        if (type_is_number(a) && type_is_number(b)) return Type::Real;''', r'''        if (a == b) return a;
        if (type_is_number(a) && type_is_number(b)) return Type::Real;
        if (a.kind == TypeKind::Handle && b.kind == TypeKind::Handle)
            return handle_type("Item", nullptr);''')
s.rep(r'''    void require_assignable(Type got, Type want, Loc loc, const std::string& what)
    {
        if (got == Type::Unknown || want == Type::Unknown || got == want)
            return;''', r'''    void require_assignable(Type got, Type want, Loc loc, const std::string& what)
    {
        if (got == Type::Unknown || want == Type::Unknown || got == want)
            return;
        // A typed handle is an Item one; the other way takes `as`.
        if (got.kind == TypeKind::Handle && want.kind == TypeKind::Handle && !want.comp)
            return;
        if (got.kind == TypeKind::Handle && want.kind == TypeKind::Handle)
        {
            d_.error(loc, what + " expects " + type_name(want) + ", got " + type_name(got) +
                          (got.comp ? std::string() : "; cast it, as in h as " + want.name));
            return;
        }''')

# ---- assignment -----------------------------------------------------------------
s.rep(r'''    void assign(Stmt& s, Env& env)
    {
        if (!s.target || !s.value)
            return;
''', r'''    void assign(Stmt& s, Env& env)
    {
        if (!s.target || !s.value)
            return;

        // v9: `card.title = ...` and `card.parent = board`, through a handle.
        if (s.target->kind == ExprKind::Member &&
            peek_type(*s.target->a[0], env).kind == TypeKind::Handle)
        {
            handle_write(s, env);
            return;
        }
''')

# ---- slot names -----------------------------------------------------------------
s.rep(r'''        if (s.is_model_rev) return "the rows of " + (s.prop ? s.prop->name : element_name(*s.elem));''', r'''        if (s.is_model_rev) return "the rows of " + (s.prop ? s.prop->name : element_name(*s.elem));
        if (s.is_created) return "what was created into " + element_name(*s.elem);''')

# ---- the checks themselves, before the builtins --------------------------------------
s.rep(r'''    void check_args(Expr& e, Env& env, const std::vector<Param>* params)
    {''', r'''    //-------------------------------------------------------------------------
    // v9 stage 3: handles, and what is created while running
    //-------------------------------------------------------------------------
    //
    // A handle names an instance created while running. Statements create
    // through Type.create(), read and write its properties, call its functions
    // and destroy it; bindings cannot read through one, since nothing would say
    // when what it names changes, and read a container's count and children
    // instead, which are source slots polled once a frame.

    // What `create` can put children into: a container written in the .dil.
    static bool can_create_into(const Element& e)
    {
        return !e.instance_of && !e.repeat && !e.pseudo && e.kind != "Loader" &&
               is_container(e.kind);
    }

    Element* container_named(const std::string& n, Env& env)
    {
        if (!env.comp || !env.info)
            return nullptr;
        Element* const root = env.comp->root.get();
        if (root && (n == env.comp->name || (!root->id.empty() && n == root->id)))
            return root;
        return find_id(*env.info, n, env.elem);
    }

    // What a container's children are, as handles: the one component DIL
    // creates into it, or Item when that is none or more than one.
    Type created_elem_type(const Element& box) const
    {
        const Component* one = (box.created_mixed || box.created_type.empty())
                             ? nullptr : handle_component(box.created_type);
        return one ? handle_type(one->name, one) : handle_type("Item", nullptr);
    }

    // Before anything is checked: every container DIL creates into, what it
    // creates there, and a slot for each one whose count or children are read.
    // Written against the tree, so it knows what a children read's type is
    // before the statements that create are checked.
    void creations(Component& c, Info& info)
    {
        Element* const root = c.root.get();
        auto named = [&](const std::string& n, const Element* from) -> Element* {
            if (root && (n == c.name || (!root->id.empty() && n == root->id)))
                return root;
            return find_id(info, n, from);
        };
        std::vector<Element*> read;

        std::function<void(Expr&, const Element*)> expr = [&](Expr& x, const Element* from) {
            if (x.kind == ExprKind::Call && x.text == "create" && x.object &&
                x.object->kind == ExprKind::Ident && !x.a.empty() && x.a[0]->kind == ExprKind::Ident)
                if (const Component* made = handle_component(x.qual))
                    if (Element* box = named(x.a[0]->text, from))
                        if (can_create_into(*box))
                        {
                            box->create_target = true;
                            if (box->created_type.empty() && !box->created_mixed)
                                box->created_type = made->name;
                            else if (box->created_type != made->name)
                            {
                                box->created_mixed = true;
                                box->created_type.clear();
                            }
                        }
            if (x.kind == ExprKind::Member && (x.text == "count" || x.text == "children") &&
                !x.a.empty() && x.a[0]->kind == ExprKind::Ident)
                if (Element* box = named(x.a[0]->text, from))
                    if (can_create_into(*box) && !find_spec(kind_of(*box), x.text))
                    {
                        box->create_target = true;
                        if (std::find(read.begin(), read.end(), box) == read.end())
                            read.push_back(box);
                    }
            if (x.object)
                expr(*x.object, from);
            for (ExprPtr& a : x.a)
                if (a)
                    expr(*a, from);
            for (InterpPart& p : x.parts)
                if (p.expr)
                    expr(*p.expr, from);
        };
        std::function<void(Block&, const Element*)> block = [&](Block& b, const Element* from) {
            for (StmtPtr& st : b)
            {
                if (!st)
                    continue;
                if (st->kind == StmtKind::Assign && st->target && st->target->kind == ExprKind::Member &&
                    st->target->text == "parent" && st->value && st->value->kind == ExprKind::Ident)
                    if (Element* box = named(st->value->text, from))
                        if (can_create_into(*box))
                            box->create_target = true;
                for (Expr* x : { st->target.get(), st->value.get(), st->end.get() })
                    if (x)
                        expr(*x, from);
                block(st->body, from);
                block(st->else_body, from);
            }
        };
        std::function<void(Element&)> elem = [&](Element& e) {
            for (Assignment& a : e.props)
                if (a.value)
                    expr(*a.value, &e);
            for (Handler& h : e.handlers)
                block(h.body.stmts, &e);
            for (PropDecl& p : e.block_props)
                if (p.init)
                    expr(*p.init, &e);
            for (Expr* x : { e.repeat_from.get(), e.repeat_to.get(), e.repeat_model.get(),
                             e.repeat_cond.get(), e.repeat_active.get() })
                if (x)
                    expr(*x, &e);
            for (StateDecl& st : e.states)
            {
                if (st.when)
                    expr(*st.when, &e);
                for (StateChange& ch : st.changes)
                    if (ch.value)
                        expr(*ch.value, &e);
            }
            for (ElementPtr& ch : e.children)
                if (ch)
                    elem(*ch);
        };

        for (PropDecl& p : c.props)
            if (p.init)
                expr(*p.init, nullptr);
        for (FuncDecl& f : c.funcs)
            block(f.body.stmts, nullptr);
        if (root)
            elem(*root);

        for (Element* box : read)
        {
            Slot sl;
            sl.index        = (int)info.slots.size();
            sl.is_created   = true;
            sl.elem         = box;
            box->created_slot = sl.index;
            info.slots.push_back(std::move(sl));
        }
    }

    // A binding: something recording reads that is not a function's body.
    static bool in_binding(const Env& env)
    {
        return env.slot && env.fn < 0;
    }

    // `Card.create(board)`, `Card.create(board, { title: "x" })`, and either
    // with an index after it.
    Type create_call(Expr& e, Env& env, const Component& made)
    {
        const Type ht = handle_type(made.name, &made);
        e.callee = Callee::Create;
        const std::string what = made.name + ".create";
        if (in_binding(env))
        {
            d_.error(e.loc, "a binding cannot create; call " + what + "() from a handler");
            return e.type = Type::Unknown;
        }
        if (e.a.empty() || e.a.size() > 3)
        {
            d_.error(e.loc, "'" + what + "' takes a container, then { properties } and an index "
                            "if wanted, as in " + what + "(board, { }, 0)");
            return e.type = Type::Unknown;
        }

        Expr& ce = *e.a[0];
        Element* box = (ce.kind == ExprKind::Ident && !is_local_or_param(env, ce.text))
                     ? container_named(ce.text, env) : nullptr;
        if (!box)
            d_.error(ce.loc, "the first argument of '" + what + "' is a container, named by its id");
        else if (!can_create_into(*box))
            d_.error(ce.loc, "'" + element_name(*box) + "' (" + written_kind(*box) + ") cannot hold "
                             "created children; create into an Item, a Rectangle, a layout, a "
                             "positioner or a Flickable");
        else if (!sees_block_element(env, *box))
            d_.error(ce.loc, "'" + element_name(*box) + "' is inside a repeated block, and there is one "
                             "of it per copy; create into it from inside that block");
        else
        {
            e.ref_elem         = box;
            box->create_target = true;
        }

        Env sub    = env;
        sub.length = false;
        size_t next = 1;
        std::set<std::string> given;
        if (e.a.size() > 1 && e.a[1]->kind == ExprKind::StructLit)
        {
            Expr& lit = *e.a[1];
            if (!lit.text.empty())
                d_.error(lit.loc, "the properties of '" + what + "' are written without a type, "
                                  "as in { title: \"x\" }");
            for (size_t i = 0; i < lit.a.size() && i < lit.fields.size(); ++i)
            {
                const std::string& n = lit.fields[i];
                const PropDecl*    p = nullptr;
                for (const PropDecl& q : made.props)
                    if (q.name == n)
                        p = &q;
                if (!p)
                {
                    d_.error(lit.a[i]->loc, "'" + made.name + "' has no property '" + n + "'");
                    continue;
                }
                if (!given.insert(n).second)
                    d_.error(lit.a[i]->loc, "'" + n + "' is given twice");
                if (p->readonly)
                    d_.error(lit.a[i]->loc, "'" + n + "' is readonly: " + made.name + " decides it");
                else if (p->derived)
                    d_.error(lit.a[i]->loc, "'" + n + "' is computed inside " + made.name + ", so it "
                                            "cannot be given a value");
                else if (!p->bind_native.empty())
                    d_.error(lit.a[i]->loc, "'" + n + "' is bound to C++ inside " + made.name);
                const Type got = check(*lit.a[i], sub, p->type);
                reject_percent(*lit.a[i]);
                require_assignable(got, p->type, lit.a[i]->loc, "'" + n + "'");
            }
            next = 2;
        }
        for (const PropDecl& p : made.props)
            if (p.required && !given.count(p.name))
                d_.error(e.loc, "'" + what + "' has to give '" + p.name + "', which " + made.name +
                                " requires");
        if (e.a.size() > next)
        {
            const Type got = check(*e.a[next], sub, Type::Int);
            reject_percent(*e.a[next]);
            require_assignable(got, Type::Int, e.a[next]->loc, "the index of '" + what + "'");
            ++next;
        }
        if (e.a.size() > next)
            d_.error(e.a[next]->loc, "'" + what + "' takes a container, then { properties } and an "
                                     "index; this is one argument too many");

        wrote(env, "creates a " + made.name);
        return e.type = ht;
    }

    // `h.destroy()`, and a function through a handle.
    Type handle_method(Expr& e, Env& env, const Type& ht)
    {
        if (in_binding(env))
        {
            d_.error(e.loc, "a binding cannot call through a handle; call '" + e.text +
                            "' from a handler");
            check_args(e, env, nullptr);
            return e.type = Type::Unknown;
        }
        e.callee = Callee::HandleMethod;
        if (e.text == "destroy")
        {
            e.ref_what = 'd';
            const std::vector<Param> none;
            check_args(e, env, &none);
            wrote(env, "destroys through a handle");
            return e.type = Type::Void;
        }
        if (!ht.comp)
        {
            d_.error(e.loc, "an Item handle has destroy(); cast it to call '" + e.text +
                            "', as in (h as Card)." + e.text + "()");
            check_args(e, env, nullptr);
            return e.type = Type::Unknown;
        }
        for (const FuncDecl& fn : ht.comp->funcs)
            if (fn.name == e.text)
            {
                e.ref_what = 'f';
                e.func     = &fn;
                check_args(e, env, &fn.params);
                wrote(env, "calls '" + fn.name + "' through a handle");
                return e.type = fn.ret;
            }
        d_.error(e.loc, "'" + ht.comp->name + "' has no function '" + e.text + "'");
        check_args(e, env, nullptr);
        return e.type = Type::Unknown;
    }

    // `h.valid`, and a property through a handle.
    Type handle_read(Expr& e, Env& env, const Type& ht)
    {
        if (in_binding(env))
        {
            d_.error(e.loc, "a binding cannot read through a handle: nothing would say when what it "
                            "names changes. Read it in a handler, or bind to a container's count "
                            "or children");
            return e.type = Type::Unknown;
        }
        e.ref = Ref::Handle;
        if (e.text == "valid")
        {
            e.ref_what = 'v';
            wrote(env, "reads through a handle");
            return e.type = Type::Bool;
        }
        if (!ht.comp)
        {
            d_.error(e.loc, "an Item handle has valid; cast it to read '" + e.text + "', as in "
                            "(h as Card)." + e.text);
            return e.type = Type::Unknown;
        }
        for (const PropDecl& p : ht.comp->props)
            if (p.name == e.text && !p.is_default)
            {
                e.ref_what    = 'p';
                e.handle_prop = &p;
                wrote(env, "reads '" + p.name + "' through a handle");
                return e.type = p.type;
            }
        d_.error(e.loc, "'" + ht.comp->name + "' has no property '" + e.text + "'");
        return e.type = Type::Unknown;
    }

    // `h as Card`, and `h as Item`.
    Type as_cast(Expr& e, Env& env)
    {
        Env sub    = env;
        sub.length = false;
        const Type from = check(*e.a[0], sub, Type::Unknown);
        const std::string& n = e.a[1]->text;
        Type to;
        if (n == "Item")
            to = handle_type("Item", nullptr);
        else if (const Component* hc = handle_component(n))
            to = handle_type(hc->name, hc);
        else
        {
            d_.error(e.a[1]->loc, "'as' casts a handle to a component's type or to Item; '" + n +
                                  "' is neither");
            return e.type = Type::Unknown;
        }
        if (from.kind != TypeKind::Handle && from.kind != TypeKind::Unknown)
            d_.error(e.loc, "'as' casts a handle, not a " + type_name(from));
        e.a[1]->type = to;
        return e.type = to;
    }

    // `board.count` and `board.children`.
    Type created_read(Expr& e, Env& env, Element& box)
    {
        if (!sees_block_element(env, box))
        {
            d_.error(e.loc, "'" + element_name(box) + "' is inside a repeated block, and there is one "
                            "of it per copy; it can only be read from inside that block");
            return e.type = Type::Unknown;
        }
        e.ref      = Ref::Created;
        e.ref_elem = &box;
        e.ref_what = e.text == "count" ? 'n' : 'c';
        box.create_target = true;
        if (env.slot)
        {
            if (box.created_slot >= 0)
                env.slot->deps.push_back(box.created_slot);
            else
                d_.error(e.loc, "dilc did not see this read of '" + e.text + "' before checking; "
                                "read it in a handler");
        }
        if (e.ref_what == 'n')
            return e.type = Type::Int;
        return e.type = Type::list_of(created_elem_type(box));
    }

    // The type of an expression as far as it can be told without checking it:
    // enough to see that an assignment writes through a handle.
    Type peek_type(const Expr& x, Env& env)
    {
        switch (x.kind)
        {
        case ExprKind::Ident:
            if (env.scope)
                for (size_t i = env.scope->size(); i-- > 0;)
                    if ((*env.scope)[i].first == x.text)
                        return env.body->locals[(size_t)(*env.scope)[i].second].type;
            if (env.params)
                for (const Param& p : *env.params)
                    if (p.name == x.text)
                        return p.type;
            if (env.info && find_id(*env.info, x.text, env.elem))
                return Type::Unknown;
            if (env.comp)
                if (const PropDecl* p = find_prop(*env.comp, x.text))
                    return p->type;
            return Type::Unknown;

        case ExprKind::Index:
        {
            const Type t = peek_type(*x.a[0], env);
            return (t.kind == TypeKind::List && t.elem) ? *t.elem : Type::Unknown;
        }

        case ExprKind::Member:
        {
            if (x.text == "children" && x.a[0]->kind == ExprKind::Ident &&
                !is_local_or_param(env, x.a[0]->text))
                if (Element* box = container_named(x.a[0]->text, env))
                    if (can_create_into(*box))
                        return Type::list_of(created_elem_type(*box));
            const Type t = peek_type(*x.a[0], env);
            if (t.kind == TypeKind::Struct && t.st)
                if (const FieldDecl* f = find_field(*t.st, x.text))
                    return f->type;
            if (t.kind == TypeKind::Handle && t.comp)
                for (const PropDecl& p : t.comp->props)
                    if (p.name == x.text)
                        return p.type;
            return Type::Unknown;
        }

        case ExprKind::Binary:
            if (x.op == "as" && x.a.size() == 2)
            {
                if (x.a[1]->text == "Item")
                    return handle_type("Item", nullptr);
                if (const Component* hc = handle_component(x.a[1]->text))
                    return handle_type(hc->name, hc);
            }
            return Type::Unknown;

        default:
            return Type::Unknown;
        }
    }

    // `card.title = v`, and `card.parent = board`.
    void handle_write(Stmt& s, Env& env)
    {
        Expr& t    = *s.target;
        Env   sub  = env;
        sub.length = false;
        const Type ht = check(*t.a[0], sub, Type::Unknown);
        if (ht.kind != TypeKind::Handle)
            return;

        if (t.text == "parent")
        {
            Element* box = (s.value->kind == ExprKind::Ident && !is_local_or_param(env, s.value->text))
                         ? container_named(s.value->text, env) : nullptr;
            if (!box)
            {
                d_.error(s.value->loc, "an instance's parent is a container named by its id, as in "
                                       "card.parent = board");
                return;
            }
            if (!can_create_into(*box))
            {
                d_.error(s.value->loc, "'" + element_name(*box) + "' (" + written_kind(*box) +
                                       ") cannot hold created children");
                return;
            }
            if (!sees_block_element(env, *box))
            {
                d_.error(s.value->loc, "'" + element_name(*box) + "' is inside a repeated block, and "
                                       "there is one of it per copy; move into it from inside that "
                                       "block");
                return;
            }
            box->create_target = true;
            s.tgt  = Target::HandleParent;
            s.elem = box;
            wrote(env, "moves an instance into '" + element_name(*box) + "'");
            return;
        }
        if (t.text == "valid")
        {
            d_.error(t.loc, "'valid' says whether a handle names an instance, and cannot be "
                            "assigned; destroy() the instance instead");
            return;
        }
        if (!ht.comp)
        {
            d_.error(t.loc, "an Item handle cannot be written through; cast it, as in "
                            "(h as Card)." + t.text + " = ...");
            return;
        }
        const PropDecl* p = nullptr;
        for (const PropDecl& q : ht.comp->props)
            if (q.name == t.text && !q.is_default)
                p = &q;
        if (!p)
        {
            d_.error(t.loc, "'" + ht.comp->name + "' has no property '" + t.text + "'");
            return;
        }
        if (p->readonly || p->derived)
        {
            d_.error(t.loc, "'" + t.text + "' is " + (p->derived ? "computed inside " : "readonly in ") +
                            ht.comp->name + ", so it cannot be assigned here");
            return;
        }
        if (!p->bind_native.empty())
        {
            d_.error(t.loc, "'" + t.text + "' is bound to C++ inside " + ht.comp->name +
                            " and cannot be assigned here");
            return;
        }
        s.tgt  = Target::HandleProp;
        s.prop = const_cast<PropDecl*>(p);
        wrote(env, "assigns '" + t.text + "' through a handle");
        const Type got = check(*s.value, sub, p->type);
        reject_percent(*s.value);
        require_assignable(got, p->type, s.value->loc, "'" + t.text + "'");
    }

    void check_args(Expr& e, Env& env, const std::vector<Param>* params)
    {''')
s.save()
print('ok')
