# DIL v4 stage 1: statements, functions that read state, and handler writes, in
# dilc's semantic analysis.
#
# Replaces the old handler checker in dil/compiler/dil_sema.cpp -- which knew two
# statement forms, a callback call and an assignment -- with:
#   - handler(): a statement block, with locals
#   - function(), close_functions(): function bodies, their read sets closed
#     over the call graph, recursion rejected
#   - mark_written(): element properties a handler assigns, so each gets a slot
#   - the statement checker: blocks and scopes, let, if, for over ranges, while,
#     return, break, continue, calls; reachability and definite return;
#     assignment targets resolved innermost first, as reads are
#
# One-off patch script, kept per the project's artifacts policy. The region it
# replaces is found by its first and last lines, checked before writing.
import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PATH = os.path.join(ROOT, 'dil', 'compiler', 'dil_sema.cpp')

START = '    void handler(Component& c, Info& info, Element& el, Handler& h)\n'
END = '    static PropDecl* find_prop(Component& c, const std::string& n)\n'

NEW = r'''    void handler(Component& c, Info& info, Element& el, Handler& h)
    {
        if (h.name != "onClicked")
        {
            d_.error(h.loc, "unknown handler '" + h.name + "'; DIL has onClicked");
            return;
        }

        // Reads in a handler are evaluated when it runs, so they record nothing.
        std::vector<std::pair<std::string, int>> scope;
        Env env;
        env.comp  = &c;
        env.info  = &info;
        env.elem  = &el;
        env.body  = &h.body;
        env.scope = &scope;
        block(h.body.stmts, env);
    }

    //-------------------------------------------------------------------------
    // Functions
    //-------------------------------------------------------------------------
    //
    // A function belongs to the component, not to an element, so `parent` is not
    // in scope in one. It may read anything a binding may; its reads go into its
    // FnInfo rather than into a slot, and a binding that calls it takes them on.
    // A function that writes -- assigns state, or emits a callback -- is for
    // handlers only: a binding that changed state would make the order bindings
    // run in something a screen could observe.

    void function(Component& c, Info& info, int index)
    {
        FuncDecl& fn = c.funcs[(size_t)index];
        fn.param_used.assign(fn.params.size(), 0);

        std::vector<std::pair<std::string, int>> scope;
        Env env;
        env.comp   = &c;
        env.info   = &info;
        env.params = &fn.params;
        env.slot   = &fns_[(size_t)index].reads;
        env.func   = &fn;
        env.fn     = index;
        env.body   = &fn.body;
        env.scope  = &scope;

        const Flow flow = block(fn.body.stmts, env);
        if (fn.ret != Type::Void && fn.ret != Type::Unknown && flow != Flow::Exit)
            d_.error(fn.loc, "'" + fn.name + "' does not return a " + type_name(fn.ret) +
                             " on every path; end it with a return");
    }

    // Closes every function's reads and writes over the calls it makes, and
    // rejects recursion, through which neither would have an end.
    void close_functions(Component& c)
    {
        std::vector<char> state(c.funcs.size(), 0);   // 0 untouched, 1 on the path, 2 done
        std::vector<int>  path;
        for (size_t i = 0; i < c.funcs.size(); ++i)
            if (!state[i])
                close_function(c, (int)i, state, path);

        for (size_t i = 0; i < c.funcs.size(); ++i)
        {
            FuncDecl&     fn = c.funcs[i];
            const FnInfo& f  = fns_[i];
            fn.writes = !f.all_writes.empty();
            // Slot 0 is the display scale, which every length and every piece of
            // geometry reads; generated code reaches it through the context.
            fn.uses_ctx = fn.writes ||
                          std::find(f.all.deps.begin(), f.all.deps.end(), 0) != f.all.deps.end();
        }
    }

    void close_function(Component& c, int i, std::vector<char>& state, std::vector<int>& path)
    {
        state[(size_t)i] = 1;
        path.push_back(i);

        FnInfo& f    = fns_[(size_t)i];
        f.all        = f.reads;
        f.all_writes = f.writes;

        for (int k : f.calls)
        {
            if (state[(size_t)k] == 1)
            {
                size_t from = 0;
                while (path[from] != k)
                    ++from;
                std::string chain;
                for (size_t p = from; p < path.size(); ++p)
                    chain += c.funcs[(size_t)path[p]].name + " -> ";
                chain += c.funcs[(size_t)k].name;
                d_.error(c.funcs[(size_t)i].loc, "recursion: " + chain + "; a function cannot "
                                                  "call itself, directly or through another");
                continue;
            }
            if (state[(size_t)k] == 0)
                close_function(c, k, state, path);

            const FnInfo& g = fns_[(size_t)k];
            merge(f.all, g.all);
            if (f.all_writes.empty() && !g.all_writes.empty())
                f.all_writes = "calls '" + c.funcs[(size_t)k].name + "', which " + g.all_writes;
        }
        dedupe(f.all);

        path.pop_back();
        state[(size_t)i] = 2;
    }

    static void merge(Slot& into, const Slot& from)
    {
        into.deps.insert(into.deps.end(), from.deps.begin(), from.deps.end());
        into.geo_reads.insert(into.geo_reads.end(), from.geo_reads.begin(), from.geo_reads.end());
        into.prop_reads.insert(into.prop_reads.end(), from.prop_reads.begin(), from.prop_reads.end());
        into.implicit_reads.insert(into.implicit_reads.end(), from.implicit_reads.begin(),
                                   from.implicit_reads.end());
    }

    // Keeps a closed read set from growing with every path to a function that
    // is called from many places. Order does not matter: build_graph() sorts
    // what these become.
    static void dedupe(Slot& s)
    {
        std::sort(s.deps.begin(), s.deps.end());
        s.deps.erase(std::unique(s.deps.begin(), s.deps.end()), s.deps.end());

        auto geo_less = [](const GeoRead& a, const GeoRead& b) {
            if (a.elem != b.elem)
                return std::less<const Element*>()(a.elem, b.elem);
            return a.what < b.what;
        };
        auto geo_same = [](const GeoRead& a, const GeoRead& b) {
            return a.elem == b.elem && a.what == b.what;
        };
        std::sort(s.geo_reads.begin(), s.geo_reads.end(), geo_less);
        s.geo_reads.erase(std::unique(s.geo_reads.begin(), s.geo_reads.end(), geo_same),
                          s.geo_reads.end());

        std::sort(s.prop_reads.begin(), s.prop_reads.end());
        s.prop_reads.erase(std::unique(s.prop_reads.begin(), s.prop_reads.end()),
                           s.prop_reads.end());

        std::sort(s.implicit_reads.begin(), s.implicit_reads.end());
        s.implicit_reads.erase(std::unique(s.implicit_reads.begin(), s.implicit_reads.end()),
                               s.implicit_reads.end());
    }

    // Marks every element property a handler or function assigns. One the .dil
    // never sets gets an assignment with no value, so that it has a slot for
    // whatever reads it to depend on. This runs before any element binding is
    // checked, which is what makes growing `props` safe: nothing points into it.
    void mark_written()
    {
        for (const Written& w : written_)
        {
            Assignment* a = nullptr;
            for (Assignment& x : w.elem->props)
                if (x.name == w.spec->name)
                {
                    a = &x;
                    break;
                }
            if (!a)
            {
                Assignment added;
                added.loc  = w.stmt->loc;
                added.name = w.spec->name;
                w.elem->props.push_back(std::move(added));
                a = &w.elem->props.back();
            }
            a->written = true;
        }
    }

    //-------------------------------------------------------------------------
    // Statements
    //-------------------------------------------------------------------------

    // Where control goes after a statement: on to the next one; out of the
    // function (a return, or a loop that nothing breaks out of); or to the end
    // or the top of the enclosing loop.
    enum class Flow { Next, Exit, Jump };

    Flow block(Block& b, Env& env)
    {
        const size_t mark = env.scope->size();
        Flow         flow = Flow::Next;
        for (StmtPtr& s : b)
        {
            if (flow != Flow::Next)
            {
                d_.error(s->loc, "unreachable: nothing after a return, break or continue "
                                 "in the same block runs");
                break;
            }
            flow = stmt(*s, env);
        }
        env.scope->resize(mark);
        return flow;
    }

    Flow stmt(Stmt& s, Env& env)
    {
        switch (s.kind)
        {
        case StmtKind::Block:
            return block(s.body, env);

        case StmtKind::Let:
            let(s, env);
            return Flow::Next;

        case StmtKind::Assign:
            assign(s, env);
            return Flow::Next;

        case StmtKind::Expr:
            if (!s.value)
                return Flow::Next;   // a parse error, already reported
            if (s.value->kind != ExprKind::Call)
            {
                d_.error(s.loc, "this does nothing on its own; a statement assigns, calls, "
                                "declares with let, or is an if, for, while, return, break "
                                "or continue");
                return Flow::Next;
            }
            call(*s.value, env);
            reject_percent(*s.value);
            return Flow::Next;

        case StmtKind::If:
        {
            condition(*s.value, env, "if");
            const Flow a = block(s.body, env);
            if (s.else_body.empty())
                return Flow::Next;
            const Flow b = block(s.else_body, env);
            if (a == Flow::Next || b == Flow::Next)
                return Flow::Next;
            return (a == Flow::Exit && b == Flow::Exit) ? Flow::Exit : Flow::Jump;
        }

        case StmtKind::While:
        {
            condition(*s.value, env, "while");
            ++env.loops;
            block(s.body, env);
            --env.loops;
            // `while true` that nothing breaks out of never falls through: what
            // follows it is unreachable, and a function needs no return after it.
            const bool forever = s.value->kind == ExprKind::BoolLit && s.value->bval;
            return (forever && !breaks_out(s.body)) ? Flow::Exit : Flow::Next;
        }

        case StmtKind::For:
            for_range(s, env);
            return Flow::Next;

        case StmtKind::Return:
            ret(s, env);
            return Flow::Exit;

        case StmtKind::Break:
        case StmtKind::Continue:
            if (env.loops == 0)
                d_.error(s.loc, std::string("'") +
                                (s.kind == StmtKind::Break ? "break" : "continue") +
                                "' is only allowed inside a for or while loop");
            return Flow::Jump;
        }
        return Flow::Next;
    }

    // A `break` that leaves this loop, rather than one nested inside it.
    static bool breaks_out(const Block& b)
    {
        for (const StmtPtr& s : b)
        {
            if (s->kind == StmtKind::Break)
                return true;
            if (s->kind == StmtKind::Block && breaks_out(s->body))
                return true;
            if (s->kind == StmtKind::If && (breaks_out(s->body) || breaks_out(s->else_body)))
                return true;
        }
        return false;
    }

    void condition(Expr& e, Env& env, const char* what)
    {
        const Type t = check(e, env, Type::Bool);
        if (t != Type::Bool && t != Type::Unknown)
            d_.error(e.loc, std::string("the condition of '") + what + "' must be a bool, not " +
                            type_name(t));
        reject_percent(e);
    }

    void let(Stmt& s, Env& env)
    {
        Type t = s.decl;
        if (s.value)
        {
            const Type got = check(*s.value, env, s.decl);
            reject_percent(*s.value);
            if (s.decl != Type::Unknown)
                require_assignable(got, s.decl, s.value->loc, "'" + s.name + "'");
            else
                t = got;
        }
        declare(s, env, t, false);
    }

    // After the initialiser is checked, so `let x = x + 1` reads an outer x.
    static void declare(Stmt& s, Env& env, Type t, bool readonly)
    {
        Local l;
        l.name     = s.name;
        l.type     = t;
        l.readonly = readonly;
        s.local    = (int)env.body->locals.size();
        env.body->locals.push_back(std::move(l));
        env.scope->push_back({ s.name, s.local });
    }

    void for_range(Stmt& s, Env& env)
    {
        if (!s.end)
        {
            d_.error(s.loc, "only a range can be iterated, as in for i in 0..n; "
                            "iterating a list arrives with list<T>");
            check(*s.value, env, Type::Unknown);
        }
        else
        {
            for (Expr* e : { s.value.get(), s.end.get() })
            {
                const Type t = check(*e, env, Type::Int);
                reject_percent(*e);
                if (t != Type::Int && t != Type::Unknown)
                    d_.error(e->loc, "a range runs over ints, not " + std::string(type_name(t)));
            }
        }

        const size_t mark = env.scope->size();
        declare(s, env, Type::Int, true);
        ++env.loops;
        block(s.body, env);
        --env.loops;
        env.scope->resize(mark);
    }

    void ret(Stmt& s, Env& env)
    {
        if (!env.func)
        {
            if (s.value)
                d_.error(s.loc, "a handler cannot return a value");
            return;
        }
        const FuncDecl& fn = *env.func;
        if (fn.ret == Type::Void)
        {
            if (s.value)
                d_.error(s.loc, "'" + fn.name + "' returns nothing; declare it with "
                                "-> <type> to return a value");
            return;
        }
        if (!s.value)
        {
            d_.error(s.loc, "'" + fn.name + "' must return a " + type_name(fn.ret));
            return;
        }
        const Type got = check(*s.value, env, fn.ret);
        reject_percent(*s.value);
        require_assignable(got, fn.ret, s.value->loc, "'" + fn.name + "'");
    }

    // Records the first thing a function writes, for the error a binding that
    // calls it gets.
    void wrote(Env& env, const std::string& what)
    {
        if (env.fn >= 0 && fns_[(size_t)env.fn].writes.empty())
            fns_[(size_t)env.fn].writes = what;
    }

    static bool writable(const Element& el, const std::string& n)
    {
        if (el.kind == "ScrollView" && n == "offset")
            return true;
        const PropSpec* spec = find_spec(el.kind, n);
        return spec && spec->sink != Sink::AlignEnum && spec->sink != Sink::AxisEnum;
    }

    // `name` can be read on `on` but not written.
    void unwritable(Loc loc, const Element& on, const std::string& name, const std::string& full)
    {
        if (find_spec(on.kind, name))
            d_.error(loc, "'" + full + "' only takes a literal, written on the element itself");
        else
            d_.error(loc, "'" + full + "' is worked out by layout and cannot be assigned");
    }

    // An assignment, in a handler or a function. The target resolves innermost
    // first, as a read does: a local, then the element the handler is on, then
    // the component, whose properties and root element share one namespace.
    void assign(Stmt& s, Env& env)
    {
        if (!s.target || !s.value)
            return;

        Expr&          t    = *s.target;
        Element* const root = env.comp->root.get();
        PropDecl*      prop = nullptr;
        Element*       el   = nullptr;
        std::string    name;

        if (t.kind == ExprKind::Ident)
        {
            name = t.text;
            for (size_t i = env.scope->size(); i-- > 0;)
            {
                if ((*env.scope)[i].first != name)
                    continue;
                const int idx = (*env.scope)[i].second;
                Local&    l   = env.body->locals[(size_t)idx];
                if (l.readonly)
                {
                    d_.error(t.loc, "'" + name + "' is a loop variable and cannot be assigned");
                    return;
                }
                l.used  = true;
                s.tgt   = Target::Local;
                s.local = idx;
                const Type got = check(*s.value, env, l.type);
                reject_percent(*s.value);
                require_assignable(got, l.type, s.value->loc, "'" + name + "'");
                return;
            }
            if (env.params)
                for (const Param& p : *env.params)
                    if (p.name == name)
                    {
                        d_.error(t.loc, "'" + name + "' is a parameter and cannot be assigned; "
                                        "copy it into a let");
                        return;
                    }

            if (env.elem && writable(*env.elem, name))
                el = env.elem;
            else if (!(prop = find_prop(*env.comp, name)) && writable(*root, name))
                el = root;

            if (!prop && !el)
            {
                if (env.elem && readable_name(*env.elem, name))
                    unwritable(t.loc, *env.elem, name, name);
                else if (readable_name(*root, name))
                    unwritable(t.loc, *root, name, name);
                else
                    d_.error(t.loc, "unknown name '" + name + "'");
                return;
            }
        }
        else if (t.kind == ExprKind::Member && t.a[0]->kind == ExprKind::Ident)
        {
            name = t.text;
            const std::string& q  = t.a[0]->text;
            Element*           on = nullptr;

            if (q == "parent")
            {
                if (!env.elem)
                {
                    d_.error(t.a[0]->loc, "'parent' is not in scope in a function, which "
                                          "belongs to the component; name the element by its id");
                    return;
                }
                if (!env.elem->parent)
                {
                    d_.error(t.a[0]->loc, "the root element has no parent in DIL");
                    return;
                }
                on = env.elem->parent;
            }
            else if (q == env.comp->name || (!root->id.empty() && q == root->id))
            {
                on = root;
            }
            else if (!(on = find_id(*env.info, q)))
            {
                d_.error(t.a[0]->loc, "no element with id '" + q + "'");
                return;
            }

            if (on == root)
                prop = find_prop(*env.comp, name);
            if (!prop && writable(*on, name))
                el = on;

            if (!prop && !el)
            {
                if (readable_name(*on, name))
                    unwritable(t.loc, *on, name, q + "." + name);
                else
                    d_.error(t.loc, "'" + q + "' (" + on->kind + ") has no property '" + name + "'");
                return;
            }
        }
        else
        {
            d_.error(t.loc, "only a name or <id>.<property> can be assigned");
            return;
        }

        if (prop)
        {
            if (!prop->bind_native.empty())
            {
                d_.error(t.loc, "'" + name + "' is bound to C++ and cannot be assigned here");
                return;
            }
            s.tgt  = Target::Prop;
            s.prop = prop;
            assigned_.push_back({ &s, prop });
            wrote(env, "assigns '" + name + "'");
            const Type got = check(*s.value, env, prop->type);
            reject_percent(*s.value);
            require_assignable(got, prop->type, s.value->loc, "'" + name + "'");
            return;
        }

        s.elem = el;

        if (el->kind == "ScrollView" && name == "offset")
        {
            s.tgt = Target::Scroll;
            wrote(env, "scrolls '" + element_name(*el) + "'");
            Env len    = env;
            len.length = true;
            const Type got = check(*s.value, len, Type::Real);
            require_assignable(got, Type::Real, s.value->loc, "'offset'");
            reject_percent(*s.value);
            return;
        }

        const PropSpec* spec = find_spec(el->kind, name);
        s.tgt  = Target::ElemProp;
        s.spec = spec;
        written_.push_back({ &s, el, spec });
        wrote(env, "assigns '" + element_name(*el) + "." + name + "'");

        Expr& v = *s.value;

        if (spec->sink == Sink::Size)
        {
            if (v.kind == ExprKind::Ident && (v.text == "content" || v.text == "fill"))
            {
                v.ref = Ref::Keyword;
                return;
            }
            Env len    = env;
            len.length = true;
            const Type got = check(v, len, Type::Real);
            require_assignable(got, Type::Real, v.loc, "'" + name + "'");
            affine(v);   // reports a percentage used other than linearly
            return;
        }

        Env sub    = env;
        sub.length = spec->length;
        const Type got = check(v, sub, spec->type);
        require_assignable(got, spec->type, v.loc, "'" + name + "'");
        reject_percent(v);
    }

'''

with open(PATH, encoding='utf-8', newline='') as f:
    src = f.read()
crlf = '\r\n' in src
src = src.replace('\r\n', '\n')

assert src.count(START) == 1, f'start marker found {src.count(START)} times'
assert src.count(END) == 1, f'end marker found {src.count(END)} times'
i = src.index(START)
j = src.index(END)
assert i < j
assert 'StmtKind::Emit' in src[i:j], 'the region is not the old handler checker'

src = src[:i] + NEW + src[j:]
if crlf:
    src = src.replace('\n', '\r\n')
with open(PATH, 'w', encoding='utf-8', newline='') as f:
    f.write(src)
print('patched', os.path.relpath(PATH, ROOT))
