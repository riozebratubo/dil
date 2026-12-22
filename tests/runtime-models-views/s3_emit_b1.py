"""v9 stage 3, slice B1 emitter: handles, Type.create(), container count and
children, created instances inside copies, and C++ container accessors."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

h = Patch('dil/compiler/dil_sema.h')
h.rep(r'''// "Rectangle" -> "dil::Rectangle", and so on. Null for an unknown element.
const char* runtime_class(const std::string& kind);''', r'''// "Rectangle" -> "dil::Rectangle", and so on. Null for an unknown element.
const char* runtime_class(const std::string& kind);

// Whether an element of this kind holds children.
bool is_container(const std::string& kind);''')
h.save()

e = Patch('dil/compiler/dil_emit.cpp')

# ---- types ---------------------------------------------------------------------
e.rep(r'''    case TypeKind::Model:  return "dil::Model<" + (t.elem ? cxx_type(*t.elem) : std::string("int")) + ">*";
    default:               return "int";''', r'''    case TypeKind::Model:  return "dil::Model<" + (t.elem ? cxx_type(*t.elem) : std::string("int")) + ">*";
    case TypeKind::Handle: return t.comp ? "dil::Handle<" + t.name + ">" : std::string("dil::HandleRef");
    default:               return "int";''')

# ---- expressions -----------------------------------------------------------------
e.rep(r'''        case ExprKind::Binary:
            // DIL division is always real division; C++ would truncate two ints.''', r'''        case ExprKind::Binary:
            // v9: `h as Card`, which is no instance when it names another type.
            if (e.op == "as")
                return e.type.comp ? "dil::handle_as<" + e.type.name + ">(" + ex(*e.a[0], plain) + ")"
                                   : "dil::HandleRef(" + ex(*e.a[0], plain) + ")";
            // DIL division is always real division; C++ would truncate two ints.''')
e.rep(r'''        case Ref::ViewTransition:
            return e.ref_what == 'i' ? std::string("vt_.index")''', r'''        // v9 stage 3: through a handle, which may name nothing by now: a read
        // then gives the type's default.
        case Ref::Handle:
        {
            const std::string h = ex(*e.a[0], k.plain());
            if (e.ref_what == 'v')
                return "dil::valid(" + h + ")";
            const Type& ht = e.a[0]->type;
            return "[&]() -> " + cxx_type(e.type) + " { auto* p_ = dil::as<" + ht.name + ">(" + h +
                   "); return p_ ? " + cxx_type(e.type) + "(p_->" + e.handle_prop->name + "()) : " +
                   default_expr(e.type) + "; }()";
        }

        case Ref::Created:
        {
            const std::string box  = "&" + element_item(*e.ref_elem, k.of(e.ref_elem));
            const std::string list = k.of(e.ref_elem) + "dil_created_";
            if (e.ref_what == 'n')
                return list + ".count(" + box + ")";
            const Type* el = e.type.elem.get();
            return (el && el->comp) ? "dil::children_as<" + el->name + ">(" + list + ", " + box + ")"
                                    : "dil::children_refs(" + list + ", " + box + ")";
        }

        case Ref::ViewTransition:
            return e.ref_what == 'i' ? std::string("vt_.index")''')
e.rep(r'''        if (e.callee == Callee::Callback)
            return std::string(k.out()) + "emit_" + e.text + "(" + args + ")";
''', r'''        if (e.callee == Callee::Callback)
            return std::string(k.out()) + "emit_" + e.text + "(" + args + ")";

        // v9 stage 3: made from the pool, given its properties, then owned by
        // the list of the scope holding its container, and attached to this
        // frame so a handler can use it at once.
        if (e.callee == Callee::Create && e.ref_elem && e.type.comp)
        {
            const std::string t = e.type.name;
            std::string s = "[&]() { auto* t_ = dil::pool_of<" + t + ">().make();";
            size_t next = 1;
            if (e.a.size() > 1 && e.a[1]->kind == ExprKind::StructLit)
            {
                const Expr& lit = *e.a[1];
                for (size_t i = 0; i < lit.a.size() && i < lit.fields.size(); ++i)
                    s += " t_->set_" + lit.fields[i] + "(" + ex(*lit.a[i], plain) + ");";
                next = 2;
            }
            const std::string at = e.a.size() > next ? ex(*e.a[next], plain) : std::string("-1");
            return s + " return dil::Handle<" + t + ">(" + k.of(e.ref_elem) + "dil_created_.add(t_, " +
                   element_item(*e.ref_elem, k.of(e.ref_elem)) + ", " + at + ", &dil::drop_created<" + t +
                   ">, &c)); }()";
        }

        // Through a handle: nothing happens when it names nothing.
        if (e.callee == Callee::HandleMethod && e.object)
        {
            const std::string h = ex(*e.object, plain);
            if (e.ref_what == 'd')
                return "dil::destroy(" + h + ")";
            if (e.func)
            {
                std::string with = args;
                if (e.func->uses_ctx)
                    with = with.empty() ? std::string("c") : "c, " + with;
                const std::string cls  = e.object->type.name;
                const std::string call = "p_->fn_" + e.text + "(" + with + ")";
                if (e.func->ret == Type::Void)
                    return "[&]() { if (auto* p_ = dil::as<" + cls + ">(" + h + ")) " + call + "; }()";
                return "[&]() -> " + cxx_type(e.func->ret) + " { auto* p_ = dil::as<" + cls + ">(" + h +
                       "); return p_ ? " + cxx_type(e.func->ret) + "(" + call + ") : " +
                       default_expr(e.func->ret) + "; }()";
            }
        }
''')

# ---- statements -------------------------------------------------------------------
e.rep(r'''        case Target::BlockProp:
            o << in << k.copy_of(s.elem->owning_repeat) << "set_" << s.prop->name << "("
              << ex(*s.value, plain) << ");\n";
            return;
''', r'''        case Target::BlockProp:
            o << in << k.copy_of(s.elem->owning_repeat) << "set_" << s.prop->name << "("
              << ex(*s.value, plain) << ");\n";
            return;

        // v9 stage 3: through a handle; nothing happens when it names nothing.
        case Target::HandleProp:
            o << in << "if (auto* p_ = dil::as<" << s.target->a[0]->type.name << ">("
              << ex(*s.target->a[0], plain) << "))\n"
              << in << "    p_->set_" << s.prop->name << "(" << ex(*s.value, plain) << ");\n";
            return;

        case Target::HandleParent:
            o << in << "dil::reparent(" << ex(*s.target->a[0], plain) << ", " << k.of(s.elem)
              << "dil_created_, " << element_item(*s.elem, k.of(s.elem)) << ");\n";
            return;
''')

# ---- the class: functions callable through a handle, container accessors -------------
e.rep(r'''        // A function that writes is not const, and only handlers call it.
        for (const FuncDecl& fn : c.funcs)
            o << "    " << cxx_type(fn.ret) << " fn_" << fn.name << "(" << fn_params(fn, false)
              << ")" << (fn.writes ? "" : " const") << ";\n";
''', '')
e.rep(r'''        if (c.default_container)
            o << "\n    // Where children written inside an instance of this component go:\n"''', r'''        // v9 stage 3: containers by id, for C++ to create into, as in
        // screen.create<ui::Card>(screen.board()).
        bool any_box = false;
        for (const Element* el : info.elements)
        {
            if (el->id.empty() || el->owning_repeat || el->instance_of || el->pseudo || el->repeat ||
                el->kind == "Loader" || !is_container(el->kind))
                continue;
            bool taken = false;
            for (const PropDecl& p : c.props)
                taken = taken || p.name == el->id;
            for (const FuncDecl& fn : c.funcs)
                taken = taken || fn.name == el->id;
            if (taken)
                continue;
            if (!any_box)
                o << "\n    // ---- containers, for C++ to create into ------------------------------\n";
            any_box = true;
            o << "    dil::Item& " << el->id << "() { return " << el->var << "; }\n";
        }

        // A function that writes is not const, and only handlers call it.
        // Public: a handle calls it too.
        if (!c.funcs.empty())
            o << "\n    // ---- functions -----------------------------------------------------\n";
        for (const FuncDecl& fn : c.funcs)
            o << "    " << cxx_type(fn.ret) << " fn_" << fn.name << "(" << fn_params(fn, false)
              << ")" << (fn.writes ? "" : " const") << ";\n";

        if (c.default_container)
            o << "\n    // Where children written inside an instance of this component go:\n"''')
e.rep(r'''             "    uint32_t        seen_created_ = 0;   // dil_created_'s revision, as the layout last saw it\n"''', r'''             "    uint32_t        seen_created_ = 0;   // dil_created_'s revision, as the layout last saw it\n";
        created_seen(o, info, nullptr, "    ");
        o <<''')

# ---- per frame: the created slots ---------------------------------------------------
e.rep(r'''            o << "    { " << cxx_type(p.type) << " const v_ = (" << p.bind_native << ");\n"
                 "      if (" << p.name << "_ != v_) set_" << p.name << "(v_); }\n";
        }
        poll_models(o, info);
''', r'''            o << "    { " << cxx_type(p.type) << " const v_ = (" << p.bind_native << ");\n"
                 "      if (" << p.name << "_ != v_) set_" << p.name << "(v_); }\n";
        }
        poll_models(o, info);
        created_polls(o, info, nullptr, nullptr);
''')
e.rep(r'''        o << "    if (dil_created_.poll())\n        moved_ = true;\n"
             "    if (dil_created_.revision_all() != seen_created_)\n    {\n"
             "        seen_created_ = dil_created_.revision_all();\n"
             "        layout_dirty_ = true;\n"
             "        moved_ = true;\n    }\n";''', r'''        o << "    if (dil_created_.poll())\n        moved_ = true;\n"
             "    if (dil_created_.revision_all() != seen_created_)\n    {\n"
             "        seen_created_ = dil_created_.revision_all();\n"
             "        layout_dirty_ = true;\n"
             "        moved_ = true;\n    }\n";
        created_polls(o, info, nullptr, "moved_");''')

# ---- copies that hold a container something is created into -------------------------
e.rep(r'''        o << "\n        dil::Bits<" << info.words << "> dirty_;\n"
             "        bool            layout_dirty_ = true;\n"
             "        const dil::Ctx* ctx_          = nullptr;\n";
''', r'''        o << "\n        dil::Bits<" << info.words << "> dirty_;\n"
             "        bool            layout_dirty_ = true;\n"
             "        const dil::Ctx* ctx_          = nullptr;\n";
        if (scope_creates(info, rep))
            o << "        dil::Created    dil_created_;   // what was created into this copy's containers\n"
                 "        uint32_t        seen_created_ = 0;\n";
        created_seen(o, info, rep, "        ");
''')
e.rep(r'''        o << "\nvoid " << cls << "::dil_attach_(const dil::Ctx* c)\n{\n    ctx_ = c;\n";
        for (const Element* e : nested)
            o << "    " << e->var << ".dil_attach_(c);\n";''', r'''        const bool creates = scope_creates(info, rep);
        o << "\nvoid " << cls << "::dil_attach_(const dil::Ctx* c)\n{\n    ctx_ = c;\n";
        if (creates)
            o << "    dil_created_.attach(c);\n";
        for (const Element* e : nested)
            o << "    " << e->var << ".dil_attach_(c);\n";''')
e.rep(r'''        o << "\nvoid " << cls << "::dil_sync_(const dil::Ctx& c)\n{\n    (void)c;\n";
        for (const Element* e : nested)
            o << "    " << e->var << ".dil_sync_(c);\n";''', r'''        o << "\nvoid " << cls << "::dil_sync_(const dil::Ctx& c)\n{\n    (void)c;\n";
        if (creates)
            o << "    dil_created_.sync(c);\n"
                 "    if (dil_created_.revision_all() != seen_created_)\n    {\n"
                 "        seen_created_ = dil_created_.revision_all();\n"
                 "        layout_dirty_ = true;\n    }\n";
        created_polls(o, info, rep, nullptr);
        for (const Element* e : nested)
            o << "    " << e->var << ".dil_sync_(c);\n";''')
e.rep(r'''        for (const Element* e : nested)
            o << "    " << e->var << ".dil_run_changed_(c);\n";
        each_copy(o, info, rep, "r_->dil_run_changed_(c);");
        o << "}\n";''', r'''        for (const Element* e : nested)
            o << "    " << e->var << ".dil_run_changed_(c);\n";
        each_copy(o, info, rep, "r_->dil_run_changed_(c);");
        if (creates)
            o << "    dil_created_.run_changed(c);\n";
        o << "}\n";''')
e.rep(r'''        each_copy(o, info, rep, "r_->dil_run_later_(c);");
        o << "}\n";''', r'''        each_copy(o, info, rep, "r_->dil_run_later_(c);");
        if (creates)
            o << "    dil_created_.run_later(c);\n";
        o << "}\n";''')
e.rep(r'''        each_copy(o, info, rep, "if (r_->dil_poll_scroll_())\n            moved_ = true;");
        o << "    return moved_;\n}\n";''', r'''        each_copy(o, info, rep, "if (r_->dil_poll_scroll_())\n            moved_ = true;");
        if (creates)
            o << "    if (dil_created_.poll())\n        moved_ = true;\n"
                 "    if (dil_created_.revision_all() != seen_created_)\n    {\n"
                 "        seen_created_ = dil_created_.revision_all();\n"
                 "        layout_dirty_ = true;\n"
                 "        moved_ = true;\n    }\n";
        created_polls(o, info, rep, "moved_");
        o << "    return moved_;\n}\n";''')
e.rep(r'''        each_copy(o, info, rep, "if (r_->dil_pending_())\n            return true;");
        o << "    return false;\n}\n";

        if (rep_has_anim(info, rep))''', r'''        each_copy(o, info, rep, "if (r_->dil_pending_())\n            return true;");
        if (creates)
            o << "    if (dil_created_.pending())\n        return true;\n";
        o << "    return false;\n}\n";

        if (rep_has_anim(info, rep))''')
e.rep(r'''        each_copy(o, info, rep, "if (r_->dil_flush_(c, level))\n            need_ = true;");
        o << "    return need_;\n}\n";

        scope_defs(o, info, rep);''', r'''        each_copy(o, info, rep, "if (r_->dil_flush_(c, level))\n            need_ = true;");
        if (creates)
            o << "    if (dil_created_.flush(c, level))\n        need_ = true;\n";
        o << "    return need_;\n}\n";

        scope_defs(o, info, rep);''')
e.rep(r'''            if (!scope)
                o << "    dil_created_.refill(" << e->var << ");   // what was created into it\n";''', r'''            if (!scope || scope_creates(info, scope))
                o << "    dil_created_.refill(" << e->var << ");   // what was created into it\n";''')

# ---- helpers, beside slot_block ------------------------------------------------------
e.rep(r'''    // Which block a slot is evaluated in: a block's index and rows are its
    // copies'; its count is whatever holds it.''', r'''    // v9 stage 3: whether a copy of `scope` holds a container something is
    // created into, and so a list of its own. The component always has one.
    static bool scope_creates(const Info& info, const Element* scope)
    {
        for (const Element* el : info.elements)
            if (el->create_target && el->owning_repeat == scope)
                return true;
        return false;
    }

    // The revision each container a binding reads the created children of was
    // last seen at, as members of the scope holding it.
    static void created_seen(std::ostringstream& o, const Info& info, const Element* scope,
                             const char* in)
    {
        for (const Slot& s : info.slots)
            if (s.is_created && s.elem->owning_repeat == scope)
                o << in << "uint32_t        seen_created_" << s.elem->var
                  << " = 0;   // what was created into it, as a binding last saw it\n";
    }

    // Each of those containers whose created children changed dirties what
    // reads them.
    static void created_polls(std::ostringstream& o, const Info& info, const Element* scope,
                              const char* moved)
    {
        const std::string g = info.comp->name + "_g";
        for (const Slot& s : info.slots)
        {
            if (!s.is_created || s.elem->owning_repeat != scope)
                continue;
            const std::string seen = "seen_created_" + s.elem->var;
            const std::string rev  = "dil_created_.revision(&" + element_item(*s.elem, "") + ")";
            o << "    if (" << rev << " != " << seen << ")\n    {\n"
                 "        " << seen << " = " << rev << ";\n"
                 "        dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
            if (moved)
                o << "        " << moved << " = true;\n";
            o << "    }\n";
        }
    }

    // Which block a slot is evaluated in: a block's index and rows are its
    // copies'; its count is whatever holds it.''')

# ---- slot names ---------------------------------------------------------------------
e.rep(r'''        if (s.is_scale || s.is_bounds || s.is_scroll || s.source || s.is_global || s.is_index ||
            s.is_state_set || s.is_enabled || s.is_poll || s.is_motion || s.is_row ||
            s.is_model_rev)
            return std::string();''', r'''        if (s.is_scale || s.is_bounds || s.is_scroll || s.source || s.is_global || s.is_index ||
            s.is_state_set || s.is_enabled || s.is_poll || s.is_motion || s.is_row ||
            s.is_model_rev || s.is_created)
            return std::string();''')
e.rep(r'''        if (s.is_model_rev)
            return s.prop ? "S_rev_" + s.prop->name : "S_rev_" + s.elem->var;''', r'''        if (s.is_model_rev)
            return s.prop ? "S_rev_" + s.prop->name : "S_rev_" + s.elem->var;
        if (s.is_created)
            return "S_created_" + s.elem->var;''')
e.rep(r'''        if (s.is_model_rev) return (s.prop ? s.prop->name : elem) + " (rows)";''', r'''        if (s.is_model_rev) return (s.prop ? s.prop->name : elem) + " (rows)";
        if (s.is_created) return elem + " (created)";''')
e.rep(r'''        else if (s.is_block_prop) d = "property " + s.prop->name + " of each " + s.elem->var;''', r'''        else if (s.is_block_prop) d = "property " + s.prop->name + " of each " + s.elem->var;
        else if (s.is_created) d = "what was created into " + s.elem->var;''')
e.save()

c = Patch('dil/runtime/dil_created.cpp')
c.rep(r'''void Created::sync(const Ctx& c)
{
    for (Entry& e : items_)''', r'''void Created::sync(const Ctx& c)
{
    // What destroy() marked where nothing ran this list's end of frame -- inside
    // a component whose holder has nothing of its own to run then -- goes now.
    reap();
    for (Entry& e : items_)''')
c.save()
print('ok')
