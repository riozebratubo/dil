"""v9 stage 3, slice B3: an inline `Component { id: note }` created while running,
as `note.create(board, { ... })`, with `note` its handle type. dilc compiles the
Component once, where it is written, as a block that never has copies of its
own; what create() makes are copies of that block, owned by the container."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

# ---- runtime: a created copy shares its component's slot table -------------------
h = Patch('dil/runtime/dil.h')
h.rep(r'''    // Layout passes its own bindings need; a holder runs at least as many.
    virtual int dil_passes_() const { return 1; }''', r'''    // Layout passes its own bindings need; a holder runs at least as many.
    virtual int dil_passes_() const { return 1; }

    // A copy of a block shares its component's slot table: what went dirty
    // there goes dirty in it. A component has a table of its own and ignores it.
    virtual void dil_share_dirty_(const uint64_t* w) { (void)w; }''')
h.rep(r'''    void attach(const Ctx* c);
    void sync(const Ctx& c);
    bool flush(const Ctx& c, int level);''', r'''    void attach(const Ctx* c);
    void sync(const Ctx& c);
    void share(const uint64_t* dirty);
    bool flush(const Ctx& c, int level);''')
h.save()

c = Patch('dil/runtime/dil_created.cpp')
c.rep(r'''bool Created::flush(const Ctx& c, int level)
{''', r'''void Created::share(const uint64_t* dirty)
{
    for (Entry& e : items_)
        if (!e.dying)
            e.inst->dil_share_dirty_(dirty);
}

bool Created::flush(const Ctx& c, int level)
{''')
c.save()

# ---- AST ----------------------------------------------------------------------------
a = Patch('dil/compiler/dil_ast.h')
a.rep(r'''    const Component*            comp = nullptr;   // Handle: the component; null for Item
''', r'''    const Component*            comp = nullptr;   // Handle: the component; null for Item
    const Element*              tmpl  = nullptr;  // Handle: an inline Component's block, instead
    const Component*            owner = nullptr;  // ...and the component it is written in
''')
a.rep(r'''    int                      tok_begin = -1;
    std::string              from_component;
''', r'''    int                      tok_begin = -1;
    std::string              from_component;

    // v9 stage 3: on the block dilc makes for an inline Component that is
    // created while running, the Component's id. It never has copies of its
    // own: create() makes them, into containers.
    std::string              creatable;
''')
a.save()

# ---- parser ---------------------------------------------------------------------------
p = Patch('dil/compiler/dil_parser.cpp')
p.rep(r'''    case TypeKind::Named:
    case TypeKind::Enum:
    case TypeKind::Handle:
    case TypeKind::Struct: return a.name == b.name;''', r'''    case TypeKind::Handle: return a.name == b.name && a.tmpl == b.tmpl;
    case TypeKind::Named:
    case TypeKind::Enum:
    case TypeKind::Struct: return a.name == b.name;''')
p.rep(r'''    void expand_components(Element& root, int depth,
                           const std::map<std::string, Element*>* around = nullptr)
    {
        std::map<std::string, Element*> comps;
        if (around)
            comps = *around;   // a copy can use a Component written outside it
        collect_components(root, comps);
        if (comps.empty())
            return;''', r'''    // Whether `name.create(` is written anywhere in the file.
    bool created_anywhere(const std::string& name) const
    {
        for (size_t i = 0; i + 3 < t_.size(); ++i)
            if (t_[i].kind == Tok::Ident && t_[i].text == name && t_[i + 1].kind == Tok::Punct &&
                t_[i + 1].text == "." && t_[i + 2].kind == Tok::Ident && t_[i + 2].text == "create" &&
                t_[i + 3].kind == Tok::Punct && t_[i + 3].text == "(")
                return true;
        return false;
    }

    void expand_components(Element& root, int depth,
                           const std::map<std::string, Element*>* around = nullptr)
    {
        std::map<std::string, Element*> comps;
        if (around)
            comps = *around;   // a copy can use a Component written outside it
        collect_components(root, comps);
        if (comps.empty())
            return;

        // v9 stage 3: a Component created while running is compiled once, where
        // it is written, as a block beside it that never has copies of its own.
        if (depth <= 8)
        {
            std::vector<std::pair<Element*, Element*>> made;   // (where, Component)
            std::function<void(Element&)> find = [&](Element& e) {
                for (ElementPtr& ch : e.children)
                {
                    if (!ch)
                        continue;
                    if (ch->kind == "Component")
                    {
                        if (!ch->id.empty() && created_anywhere(ch->id))
                            made.push_back({ &e, ch.get() });
                        continue;   // what is inside a template is the template's
                    }
                    find(*ch);
                }
            };
            find(root);
            for (const auto& m : made)
            {
                Element* content = component_content(*m.second);
                if (!content)
                    continue;
                auto blk              = std::make_unique<Element>();
                blk->loc              = m.second->loc;
                blk->repeat           = true;
                blk->kind             = "for";
                blk->detached         = true;
                blk->creatable        = m.second->id;
                blk->repeat_model_loc = m.second->loc;
                blk->repeat_from      = make(ExprKind::Number, m.second->loc);
                blk->repeat_from->is_int = true;
                blk->repeat_to        = make(ExprKind::Number, m.second->loc);
                blk->repeat_to->is_int   = true;
                ElementPtr copy     = reparse(content->tok_begin);
                copy->from_component = m.second->id;
                expand_components(*copy, depth + 1, &comps);
                blk->children.push_back(std::move(copy));
                m.first->children.push_back(std::move(blk));
            }
        }''')
p.save()

# ---- sema -----------------------------------------------------------------------------
s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''    const Component*                         current_comp_ = nullptr;   // the one being checked
''', r'''    const Component*                         current_comp_ = nullptr;   // the one being checked
    Info*                                    current_info_ = nullptr;

    // v9 stage 3: the block dilc made for an inline Component created while
    // running, as code at `from` sees it -- the innermost first -- or, with
    // `any`, wherever it is.
    Element* creatable_named(const std::string& n, const Element* from, bool any) const
    {
        if (!current_info_)
            return nullptr;
        for (const Element* r = from ? from->owning_repeat : nullptr;; r = r->owning_repeat)
        {
            for (Element* b : current_info_->repeats)
                if (b->creatable == n && b->owning_repeat == r)
                    return b;
            if (!r)
                break;
        }
        if (any)
            for (Element* b : current_info_->repeats)
                if (b->creatable == n)
                    return b;
        return nullptr;
    }

    Type inline_handle(const std::string& n, const Element& blk) const
    {
        Type t(TypeKind::Handle);
        t.name  = n;
        t.tmpl  = &blk;
        t.owner = current_comp_;
        return t;
    }

    // What a handle type's name names, as code at `from` sees it: Item, a
    // component, or an inline Component created while running.
    Type handle_named(const std::string& n, const Element* from) const
    {
        if (n == "Item")
            return handle_type("Item", nullptr);
        if (const Component* hc = handle_component(n))
            return handle_type(hc->name, hc);
        if (const Element* blk = creatable_named(n, from, true))
            return inline_handle(n, *blk);
        return Type::Unknown;
    }

    static bool item_handle(const Type& t)
    {
        return t.kind == TypeKind::Handle && !t.comp && !t.tmpl;
    }

    // The properties a handle reaches: a component's, or those declared on the
    // element an inline Component makes.
    static const std::vector<PropDecl>* handle_props(const Type& t)
    {
        if (t.comp)
            return &t.comp->props;
        if (t.tmpl && !t.tmpl->children.empty())
            return &t.tmpl->children[0]->block_props;
        return nullptr;
    }
''')
s.rep(r'''        d_.mute(c.imported);
        current_comp_ = &c;
''', r'''        d_.mute(c.imported);
        current_comp_ = &c;
        current_info_ = &info;
''')
s.rep(r'''        if (const Component* hc = handle_component(t.name))
        {
            t = handle_type(hc->name, hc);
            return;
        }
        d_.error(loc, "unknown type '" + t.name + "'");''', r'''        if (const Component* hc = handle_component(t.name))
        {
            t = handle_type(hc->name, hc);
            return;
        }
        if (const Element* blk = creatable_named(t.name, nullptr, true))
        {
            t = inline_handle(t.name, *blk);
            return;
        }
        d_.error(loc, "unknown type '" + t.name + "'");''')
# a creatable block's required properties are given by create()
s.rep(r'''        for (Element* e : info.elements)
        {
            if (!e->repeat_owner)
                continue;
            const Element& rep = *e->repeat_owner;
            for (PropDecl& bp : e->block_props)''', r'''        for (Element* e : info.elements)
        {
            if (!e->repeat_owner || !e->repeat_owner->creatable.empty())
                continue;   // create() gives what a created one requires
            const Element& rep = *e->repeat_owner;
            for (PropDecl& bp : e->block_props)''')
s.rep(r'''        if (rep.kind == "Instantiator")
            return "an Instantiator";
        if (rep.kind == "if")
            return rep.branch > 0 ? "an else branch" : "an if block";''', r'''        if (rep.kind == "Instantiator")
            return "an Instantiator";
        if (!rep.creatable.empty())
            return "Component " + rep.creatable;
        if (rep.kind == "if")
            return rep.branch > 0 ? "an else branch" : "an if block";''')
# the call
s.rep(r'''        // v9: `Card.create(board, { ... })`.
        if (e.object && e.object->kind == ExprKind::Ident && e.text == "create" &&
            !is_local_or_param(env, e.qual) && !(env.info && find_id(*env.info, e.qual, env.elem)) &&
            !(component_qualified && find_func(*env.comp, "create")))
            if (const Component* made = handle_component(e.qual))
                return create_call(e, env, *made);''', r'''        // v9: `Card.create(board, { ... })`, and `note.create(board)` for an
        // inline Component.
        if (e.object && e.object->kind == ExprKind::Ident && e.text == "create" &&
            !is_local_or_param(env, e.qual))
        {
            const Element* named = env.info ? find_id(*env.info, e.qual, env.elem) : nullptr;
            if (named && named->kind == "Component")
            {
                if (Element* blk = creatable_named(e.qual, env.elem, true))
                    return create_call(e, env, nullptr, blk);
            }
            else if (!named && !(component_qualified && find_func(*env.comp, "create")))
            {
                if (const Component* made = handle_component(e.qual))
                    return create_call(e, env, made, nullptr);
            }
        }''')
s.rep(r'''    Type create_call(Expr& e, Env& env, const Component& made)
    {
        const Type ht = handle_type(made.name, &made);
        e.callee = Callee::Create;
        const std::string what = made.name + ".create";''', r'''    Type create_call(Expr& e, Env& env, const Component* made, Element* blk)
    {
        const Type ht = made ? handle_type(made->name, made) : inline_handle(e.qual, *blk);
        const std::string type = made ? made->name : e.qual;
        e.callee = Callee::Create;
        const std::string what = type + ".create";''')
s.rep(r'''        else if (!sees_block_element(env, *box))
            d_.error(ce.loc, "'" + element_name(*box) + "' is inside a repeated block, and there is one "
                             "of it per copy; create into it from inside that block");
        else
        {
            e.ref_elem         = box;
            box->create_target = true;
        }''', r'''        else if (!sees_block_element(env, *box))
            d_.error(ce.loc, "'" + element_name(*box) + "' is inside a repeated block, and there is one "
                             "of it per copy; create into it from inside that block");
        else if (blk && !inside_scope(box->owning_repeat, blk->owning_repeat))
            d_.error(ce.loc, "'" + element_name(*box) + "' is outside the block '" + type + "' is written "
                             "in, and what is created into it could outlive what '" + type + "' reads; "
                             "create into a container inside that block");
        else
        {
            e.ref_elem         = box;
            box->create_target = true;
        }
        if (blk && !inside_scope(env.elem ? env.elem->owning_repeat : nullptr, blk->owning_repeat))
            d_.error(e.loc, "'" + type + "' is written inside a repeated block; create it from inside "
                            "that block");
        const std::vector<PropDecl>& props = made ? made->props : blk->children[0]->block_props;''')
s.rep(r'''                const std::string& n = lit.fields[i];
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
                    d_.error(lit.a[i]->loc, "'" + n + "' is bound to C++ inside " + made.name);''', r'''                const std::string& n = lit.fields[i];
                const PropDecl*    p = nullptr;
                for (const PropDecl& q : props)
                    if (q.name == n)
                        p = &q;
                if (!p)
                {
                    d_.error(lit.a[i]->loc, "'" + type + "' has no property '" + n + "'");
                    continue;
                }
                if (!given.insert(n).second)
                    d_.error(lit.a[i]->loc, "'" + n + "' is given twice");
                if (p->readonly)
                    d_.error(lit.a[i]->loc, "'" + n + "' is readonly: " + type + " decides it");
                else if (p->derived || (blk && p->init))
                    d_.error(lit.a[i]->loc, "'" + n + "' is computed inside " + type + ", so it "
                                            "cannot be given a value");
                else if (!p->bind_native.empty())
                    d_.error(lit.a[i]->loc, "'" + n + "' is bound to C++ inside " + type);''')
s.rep(r'''        for (const PropDecl& p : made.props)
            if (p.required && !given.count(p.name))
                d_.error(e.loc, "'" + what + "' has to give '" + p.name + "', which " + made.name +
                                " requires");''', r'''        for (const PropDecl& p : props)
            if (p.required && !given.count(p.name))
                d_.error(e.loc, "'" + what + "' has to give '" + p.name + "', which " + type +
                                " requires");''')
s.rep(r'''        wrote(env, "creates a " + made.name);
        return e.type = ht;
    }''', r'''        wrote(env, "creates a " + type);
        return e.type = ht;
    }

    // Whether the block `inner` is `outer` or inside it; null is the component.
    static bool inside_scope(const Element* inner, const Element* outer)
    {
        if (!outer)
            return true;
        for (const Element* r = inner; r; r = r->owning_repeat)
            if (r == outer)
                return true;
        return false;
    }''')
# handle methods, reads, writes, connect: an inline type has properties but no functions or signals
s.rep(r'''        if (!ht.comp)
        {
            d_.error(e.loc, "an Item handle has destroy(); cast it to call '" + e.text +
                            "', as in (h as Card)." + e.text + "()");
            check_args(e, env, nullptr);
            return e.type = Type::Unknown;
        }''', r'''        if (!ht.comp)
        {
            d_.error(e.loc, item_handle(ht)
                                ? "an Item handle has destroy(); cast it to call '" + e.text +
                                      "', as in (h as Card)." + e.text + "()"
                                : "'" + ht.name + "' is an inline Component: it has properties, and "
                                      "destroy(), but no functions");
            check_args(e, env, nullptr);
            return e.type = Type::Unknown;
        }''')
s.rep(r'''        if (!ht.comp)
        {
            d_.error(e.loc, "an Item handle has no signals; cast it, as in (h as Card)." + sig.text +
                            "." + e.text + "(f)");
            return e.type = Type::Unknown;
        }''', r'''        if (!ht.comp)
        {
            d_.error(e.loc, item_handle(ht)
                                ? "an Item handle has no signals; cast it, as in (h as Card)." +
                                      sig.text + "." + e.text + "(f)"
                                : "'" + ht.name + "' is an inline Component, which has no signals");
            return e.type = Type::Unknown;
        }''')
s.rep(r'''        if (!ht.comp)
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
        d_.error(e.loc, "'" + ht.comp->name + "' has no property '" + e.text + "'");''', r'''        if (item_handle(ht))
        {
            d_.error(e.loc, "an Item handle has valid; cast it to read '" + e.text + "', as in "
                            "(h as Card)." + e.text);
            return e.type = Type::Unknown;
        }
        if (const std::vector<PropDecl>* props = handle_props(ht))
            for (const PropDecl& p : *props)
                if (p.name == e.text && !p.is_default)
                {
                    e.ref_what    = 'p';
                    e.handle_prop = &p;
                    wrote(env, "reads '" + p.name + "' through a handle");
                    return e.type = p.type;
                }
        d_.error(e.loc, "'" + ht.name + "' has no property '" + e.text + "'");''')
s.rep(r'''        if (!ht.comp)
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
        }''', r'''        if (item_handle(ht))
        {
            d_.error(t.loc, "an Item handle cannot be written through; cast it, as in "
                            "(h as Card)." + t.text + " = ...");
            return;
        }
        const PropDecl* p = nullptr;
        if (const std::vector<PropDecl>* props = handle_props(ht))
            for (const PropDecl& q : *props)
                if (q.name == t.text && !q.is_default)
                    p = &q;
        if (!p)
        {
            d_.error(t.loc, "'" + ht.name + "' has no property '" + t.text + "'");
            return;
        }
        if (p->readonly || p->derived)
        {
            d_.error(t.loc, "'" + t.text + "' is " + (p->derived ? "computed inside " : "readonly in ") +
                            ht.name + ", so it cannot be assigned here");
            return;
        }
        if (!p->bind_native.empty())
        {
            d_.error(t.loc, "'" + t.text + "' is bound to C++ inside " + ht.name +
                            " and cannot be assigned here");
            return;
        }''')
# as, peek, compatible, assignable, children types
s.rep(r'''        const std::string& n = e.a[1]->text;
        Type to;
        if (n == "Item")
            to = handle_type("Item", nullptr);
        else if (const Component* hc = handle_component(n))
            to = handle_type(hc->name, hc);
        else
        {''', r'''        const std::string& n = e.a[1]->text;
        Type to = handle_named(n, env.elem);
        if (to.kind != TypeKind::Handle)
        {''')
s.rep(r'''            if (x.op == "as" && x.a.size() == 2)
            {
                if (x.a[1]->text == "Item")
                    return handle_type("Item", nullptr);
                if (const Component* hc = handle_component(x.a[1]->text))
                    return handle_type(hc->name, hc);
            }
            return Type::Unknown;''', r'''            if (x.op == "as" && x.a.size() == 2)
                return handle_named(x.a[1]->text, env.elem);
            return Type::Unknown;''')
s.rep(r'''            if (t.kind == TypeKind::Handle && t.comp)
                for (const PropDecl& p : t.comp->props)
                    if (p.name == x.text)
                        return p.type;''', r'''            if (const std::vector<PropDecl>* props = handle_props(t))
                for (const PropDecl& p : *props)
                    if (p.name == x.text)
                        return p.type;''')
s.rep(r'''        if (a.kind == TypeKind::Handle && b.kind == TypeKind::Handle)
            return !a.comp || !b.comp;''', r'''        if (a.kind == TypeKind::Handle && b.kind == TypeKind::Handle)
            return (!a.comp && !a.tmpl) || (!b.comp && !b.tmpl);''')
s.rep(r'''        if (got.kind == TypeKind::Handle && want.kind == TypeKind::Handle && !want.comp)
            return;
        if (got.kind == TypeKind::Handle && want.kind == TypeKind::Handle)
        {
            d_.error(loc, what + " expects " + type_name(want) + ", got " + type_name(got) +
                          (got.comp ? std::string() : "; cast it, as in h as " + want.name));
            return;
        }''', r'''        if (got.kind == TypeKind::Handle && item_handle(want))
            return;
        if (got.kind == TypeKind::Handle && want.kind == TypeKind::Handle)
        {
            d_.error(loc, what + " expects " + type_name(want) + ", got " + type_name(got) +
                          (item_handle(got) ? "; cast it, as in h as " + want.name : std::string()));
            return;
        }''')
s.rep(r'''    Type created_elem_type(const Element& box) const
    {
        const Component* one = (box.created_mixed || box.created_type.empty())
                             ? nullptr : handle_component(box.created_type);
        return one ? handle_type(one->name, one) : handle_type("Item", nullptr);
    }''', r'''    Type created_elem_type(const Element& box) const
    {
        if (box.created_mixed || box.created_type.empty())
            return handle_type("Item", nullptr);
        const Type t = handle_named(box.created_type, &box);
        return t.kind == TypeKind::Handle ? t : handle_type("Item", nullptr);
    }''')
s.rep(r'''            if (x.kind == ExprKind::Call && x.text == "create" && x.object &&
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
                        }''', r'''            if (x.kind == ExprKind::Call && x.text == "create" && x.object &&
                x.object->kind == ExprKind::Ident && !x.a.empty() && x.a[0]->kind == ExprKind::Ident)
            {
                const Element* tmpl = find_id(info, x.qual, from);
                std::string    made;
                if (tmpl && tmpl->kind == "Component")
                    made = creatable_named(x.qual, from, true) ? x.qual : std::string();
                else if (!tmpl && handle_component(x.qual))
                    made = x.qual;
                if (!made.empty())
                    if (Element* box = named(x.a[0]->text, from))
                        if (can_create_into(*box))
                        {
                            box->create_target = true;
                            if (box->created_type.empty() && !box->created_mixed)
                                box->created_type = made;
                            else if (box->created_type != made)
                            {
                                box->created_mixed = true;
                                box->created_type.clear();
                            }
                        }
            }''')
s.save()

# ---- emitter --------------------------------------------------------------------------
e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''    case TypeKind::Handle: return t.comp ? "dil::Handle<" + t.name + ">" : std::string("dil::HandleRef");''', r'''    case TypeKind::Handle: return (t.comp || t.tmpl) ? "dil::Handle<" + handle_cls(t) + ">"
                                                     : std::string("dil::HandleRef");''')
e.rep(r'''std::string cxx_type(const Type& t)
{''', r'''// The generated class a typed handle names: a component, or the class of an
// inline Component's copies, which is nested in the component it is written in.
std::string handle_cls(const Type& t)
{
    if (t.tmpl && t.owner)
        return t.owner->name + "::Rep" + std::to_string(t.tmpl->repeat_index);
    return t.name;
}

std::string cxx_type(const Type& t)
{''')
e.rep(r'''            if (e.op == "as")
                return e.type.comp ? "dil::handle_as<" + e.type.name + ">(" + ex(*e.a[0], plain) + ")"
                                   : "dil::HandleRef(" + ex(*e.a[0], plain) + ")";''', r'''            if (e.op == "as")
                return (e.type.comp || e.type.tmpl)
                     ? "dil::handle_as<" + handle_cls(e.type) + ">(" + ex(*e.a[0], plain) + ")"
                     : "dil::HandleRef(" + ex(*e.a[0], plain) + ")";''')
e.rep(r'''            const Type& ht = e.a[0]->type;
            return "[&]() -> " + cxx_type(e.type) + " { auto* p_ = dil::as<" + ht.name + ">(" + h +
                   "); return p_ ? " + cxx_type(e.type) + "(p_->" + e.handle_prop->name + "()) : " +
                   default_expr(e.type) + "; }()";''', r'''            const Type& ht = e.a[0]->type;
            // A component's property through its getter; a copy's is a member.
            const std::string read = ht.tmpl ? e.handle_prop->name + "_" : e.handle_prop->name + "()";
            return "[&]() -> " + cxx_type(e.type) + " { auto* p_ = dil::as<" + handle_cls(ht) + ">(" + h +
                   "); return p_ ? " + cxx_type(e.type) + "(p_->" + read + ") : " +
                   default_expr(e.type) + "; }()";''')
e.rep(r'''            const Type* el = e.type.elem.get();
            return (el && el->comp) ? "dil::children_as<" + el->name + ">(" + list + ", " + box + ")"
                                    : "dil::children_refs(" + list + ", " + box + ")";''', r'''            const Type* el = e.type.elem.get();
            return (el && (el->comp || el->tmpl))
                 ? "dil::children_as<" + handle_cls(*el) + ">(" + list + ", " + box + ")"
                 : "dil::children_refs(" + list + ", " + box + ")";''')
e.rep(r'''        if (e.callee == Callee::Create && e.ref_elem && e.type.comp)
        {
            const std::string t = e.type.name;
            std::string s = "[&]() { auto* t_ = dil::pool_of<" + t + ">().make();";''', r'''        if (e.callee == Callee::Create && e.ref_elem && (e.type.comp || e.type.tmpl))
        {
            const std::string t = handle_cls(e.type);
            // A copy of an inline Component is made the way its block makes one:
            // with the component, the copy around it, and an index, here none.
            std::string made_with;
            if (e.type.tmpl)
            {
                made_with = pointer_to(k.out());
                if (e.type.tmpl->owning_repeat)
                    made_with += ", " + pointer_to(k.copy_of(e.type.tmpl->owning_repeat));
                made_with += ", -1";
            }
            std::string s = "[&]() { auto* t_ = dil::pool_of<" + t + ">().make(" + made_with + ");";''')
e.rep(r'''        if (e.callee == Callee::Connect && e.object && !e.object->a.empty() && e.prop_index >= 0)
        {
            std::string recv = k.out();
            if (recv.empty())
                recv = "this";
            else if (recv.size() > 2 && recv.compare(recv.size() - 2, 2, "->") == 0)
                recv = recv.substr(0, recv.size() - 2);
            else if (recv.back() == '.')
                recv = "&" + recv.substr(0, recv.size() - 1);
            return''', r'''        if (e.callee == Callee::Connect && e.object && !e.object->a.empty() && e.prop_index >= 0)
        {
            const std::string recv = pointer_to(k.out());
            return''')
e.rep(r'''    static int signal_index(const Component& c, const std::string& name)
    {''', r'''    // A pointer to what an access path names: "" is this object, "self." the
    // object a trampoline was handed, "o_->" what a copy points at.
    static std::string pointer_to(const std::string& path)
    {
        if (path.empty())
            return "this";
        if (path.size() > 2 && path.compare(path.size() - 2, 2, "->") == 0)
            return path.substr(0, path.size() - 2);
        if (path.back() == '.')
            return "&" + path.substr(0, path.size() - 1);
        return "this";
    }

    static int signal_index(const Component& c, const std::string& name)
    {''')
e.rep(r'''        case Target::HandleProp:
            o << in << "if (auto* p_ = dil::as<" << s.target->a[0]->type.name << ">("''', r'''        case Target::HandleProp:
            o << in << "if (auto* p_ = dil::as<" << handle_cls(s.target->a[0]->type) << ">("''')
# a copy shares the component's dirty bits; created ones hear them through their list
e.rep(r'''             "        dil::Item& dil_item_() override { return item(); }\n"''', r'''             "        dil::Item& dil_item_() override { return item(); }\n"
             "        void dil_share_dirty_(const uint64_t* w_) override { dirty_.or_mask(w_); }\n"''')
e.rep(r'''        each_copy(o, info, nullptr, "r_->dirty_.or_mask(dirty_.w);");
        o << "    // A component holding this one may need more layout passes than this\n"''', r'''        each_copy(o, info, nullptr, "r_->dirty_.or_mask(dirty_.w);");
        if (any_creatable(info))
            o << "    dil_created_.share(dirty_.w);   // copies of an inline Component, created\n";
        o << "    // A component holding this one may need more layout passes than this\n"''')
e.rep(r'''        each_copy(o, info, rep, "r_->dirty_.or_mask(dirty_.w);");
        o << "    const uint64_t* const due = level <= " << g << "::kPasses\n"''', r'''        each_copy(o, info, rep, "r_->dirty_.or_mask(dirty_.w);");
        if (creates && any_creatable(info))
            o << "    dil_created_.share(dirty_.w);\n";
        o << "    const uint64_t* const due = level <= " << g << "::kPasses\n"''')
e.rep(r'''    static bool scope_creates(const Info& info, const Element* scope)
    {''', r'''    static bool any_creatable(const Info& info)
    {
        for (const Element* r : info.repeats)
            if (!r->creatable.empty())
                return true;
        return false;
    }

    static bool scope_creates(const Info& info, const Element* scope)
    {''')
e.rep(r'''        if (rep.kind == "if")
            return rep.branch > 0 ? "else" + std::to_string(rep.repeat_index) : "if" + std::to_string(rep.repeat_index);''', r'''        if (!rep.creatable.empty())
            return "Component " + rep.creatable;
        if (rep.kind == "if")
            return rep.branch > 0 ? "else" + std::to_string(rep.repeat_index) : "if" + std::to_string(rep.repeat_index);''')
e.save()
print('ok')
