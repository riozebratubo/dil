"""v9 stage 4, slice B compiler: a ListView's current row, keys, highlight,
header, footer, snapping and range; currentItem and the current-index methods;
reuseItems with ListView.onPooled / onReused; ListView.isCurrentItem and
ListView.view.<property> in a delegate."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

# ---- runtime: a reused copy is attached to the frame too ------------------------------
vh = Patch('dil/runtime/dil_view.h')
vh.rep(r'''    void (*reused)(void* scope, void* copy, int row) = nullptr;''', r'''    void (*reused)(void* scope, void* copy, int row, const Ctx* c) = nullptr;''')
vh.save()
vc = Patch('dil/runtime/dil_view.cpp')
vc.rep(r'''        delegate.reused(delegate.scope, copy, row);''', r'''        delegate.reused(delegate.scope, copy, row, &c);''')
vc.save()
vt = Patch('tests/runtime-models-views/view-runtime-test.cpp')
vt.rep(r'''    static void reuse(void* s, void* copy, int row)''', r'''    static void reuse(void* s, void* copy, int row, const dil::Ctx*)''')
vt.save()

# ---- AST ----------------------------------------------------------------------------------
a = Patch('dil/compiler/dil_ast.h')
a.rep(r'''    StateScript, // a StateChangeScript's script, run by the component when its state is entered''', r'''    StateScript, // a StateChangeScript's script, run by the component when its state is entered
    ViewEvent,   // v9: ListView.onPooled / onReused on a delegate: rt_field says which''')
a.rep(r'''    Created,    // what was created into a container, ref_elem: ref_what 'n' count,
                // 'c' children''', r'''    Created,    // what was created into a container, ref_elem: ref_what 'n' count,
                // 'c' children
    ViewCurrent, // ListView.isCurrentItem in a delegate: ref_elem is the view's block''')
a.save()

# ---- parser: elements as a view's highlight, header and footer ----------------------------
p = Patch('dil/compiler/dil_parser.cpp')
p.rep(r'''                 t.text == "delegate" || t.text == "sourceComponent" || peek(2).text == "ListModel" ||''', r'''                 t.text == "delegate" || t.text == "sourceComponent" || peek(2).text == "ListModel" ||
                 t.text == "highlight" || t.text == "header" || t.text == "footer" ||''')
p.rep(r'''            for (size_t i = 0; i < e->props.size(); ++i)
            {
                Assignment& a = e->props[i];
                if (a.name != "delegate" || !a.value || a.value->kind != ExprKind::Ident)
                    continue;''', r'''            for (size_t i = 0; i < e->props.size(); ++i)
            {
                Assignment& a = e->props[i];
                const bool element_valued = a.name == "delegate" || a.name == "highlight" ||
                                            a.name == "header" || a.name == "footer";
                if (!element_valued || !a.value || a.value->kind != ExprKind::Ident)
                    continue;''')
p.rep(r'''                copy->attached_as    = "delegate";
                copy->from_component = it->first;''', r'''                copy->attached_as    = a.name;
                copy->from_component = it->first;''')
p.save()

# ---- sema ---------------------------------------------------------------------------------
s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''    { "reuseItems",  TypeKind::Bool,   false, false, Sink::Field,    "reuse_items"  },
    { "count",       TypeKind::Int,    false, false, Sink::Poll,     "rows"         },
};''', r'''    { "reuseItems",  TypeKind::Bool,   false, false, Sink::Field,    "reuse_items"  },
    { "count",       TypeKind::Int,    false, false, Sink::Poll,     "rows"         },
    { "currentIndex",                TypeKind::Int,  false, false, Sink::Accessor, "current_index()"                },
    { "keyNavigationEnabled",        TypeKind::Bool, false, false, Sink::Field,    "key_navigation_enabled"         },
    { "keyNavigationWraps",          TypeKind::Bool, false, false, Sink::Field,    "key_navigation_wraps"           },
    { "highlightFollowsCurrentItem", TypeKind::Bool, false, false, Sink::Field,    "highlight_follows_current_item" },
    { "highlightMoveVelocity",       TypeKind::Real, false, false, Sink::Field,    "highlight_move_velocity"        },
    { "highlightMoveDuration",       TypeKind::Int,  false, false, Sink::Field,    "highlight_move_duration"        },
    { "highlightRangeMode",          TypeKind::Int,  false, true,  Sink::Field,    "highlight_range_mode"           },
    { "preferredHighlightBegin",     TypeKind::Real, true,  true,  Sink::Field,    "preferred_highlight_begin"      },
    { "preferredHighlightEnd",       TypeKind::Real, true,  true,  Sink::Field,    "preferred_highlight_end"        },
    { "snapMode",                    TypeKind::Int,  false, false, Sink::Field,    "snap_mode"                      },
    { "headerPositioning",           TypeKind::Int,  false, true,  Sink::Field,    "header_positioning"             },
    { "footerPositioning",           TypeKind::Int,  false, true,  Sink::Field,    "footer_positioning"             },
};''')
# ListView's names for its numbers
s.rep(r'''            static const char* const kModes[] = { "Beginning", "Center", "End", "Visible", "Contain",
                                                   "SnapPosition" };
            int v = -1;
            for (int i = 0; i < 6; ++i)
                if (e.text == kModes[i])
                    v = i;
            if (v < 0)
            {
                d_.error(e.loc, "ListView has Beginning, Center, End, Visible, Contain, SnapPosition, "
                                "Horizontal and Vertical, not '" + e.text + "'");
                return e.type = Type::Unknown;
            }''', r'''            static const struct { const char* name; int value; } kNames[] = {
                { "Beginning", 0 }, { "Center", 1 }, { "End", 2 }, { "Visible", 3 }, { "Contain", 4 },
                { "SnapPosition", 5 },
                { "NoHighlightRange", 0 }, { "ApplyRange", 1 }, { "StrictlyEnforceRange", 2 },
                { "NoSnap", 0 }, { "SnapToItem", 1 }, { "SnapOneItem", 2 },
                { "InlineHeader", 0 }, { "OverlayHeader", 1 }, { "PullBackHeader", 2 },
                { "InlineFooter", 0 }, { "OverlayFooter", 1 }, { "PullBackFooter", 2 },
            };
            int v = -1;
            for (const auto& n : kNames)
                if (e.text == n.name)
                    v = n.value;
            if (v < 0 && e.text == "isCurrentItem")
                return view_current(e, env);
            if (v < 0)
            {
                d_.error(e.loc, "ListView has no '" + e.text + "': it names positions (Beginning ... "
                                "SnapPosition), ranges, snap modes, header and footer placements, "
                                "Horizontal and Vertical, and in a delegate isCurrentItem and view");
                return e.type = Type::Unknown;
            }''')
s.rep(r'''    Type member(Expr& e, Env& env)
    {
        Expr& base = *e.a[0];
''', r'''    // v9: the view a delegate is in, from the element a read is on.
    static Element* delegate_view(const Element* at)
    {
        for (Element* r = at ? at->owning_repeat : nullptr; r; r = r->owning_repeat)
            if (r->in_view)
                return r;
        return nullptr;
    }

    // `ListView.isCurrentItem`: whether this copy's row is the view's current one.
    Type view_current(Expr& e, Env& env)
    {
        Element* blk = delegate_view(env.elem);
        if (!blk || !blk->parent)
        {
            d_.error(e.loc, "'ListView.isCurrentItem' is read in a ListView's delegate");
            return e.type = Type::Unknown;
        }
        // Depends on the copy's index and the view's currentIndex.
        Expr probe;
        probe.kind = ExprKind::Member;
        probe.loc  = e.loc;
        probe.text = "currentIndex";
        read_element(probe, *blk->parent, "currentIndex", env);
        if (env.slot && blk->repeat_index_slot >= 0)
            env.slot->deps.push_back(blk->repeat_index_slot);
        e.kind     = ExprKind::Ident;
        e.a.clear();
        e.ref      = Ref::ViewCurrent;
        e.ref_elem = blk;
        return e.type = Type::Bool;
    }

    Type member(Expr& e, Env& env)
    {
        Expr& base = *e.a[0];

        // v9: `ListView.view.width` in a delegate: the view it is in.
        if (base.kind == ExprKind::Member && base.text == "view" && !base.a.empty() &&
            base.a[0]->kind == ExprKind::Ident && base.a[0]->text == "ListView" &&
            !is_local_or_param(env, "ListView"))
        {
            Element* blk = delegate_view(env.elem);
            if (!blk || !blk->parent)
            {
                d_.error(e.loc, "'ListView.view' is read in a ListView's delegate");
                return e.type = Type::Unknown;
            }
            if (read_element(e, *blk->parent, e.text, env))
                return e.type;
            d_.error(e.loc, "a ListView has no property '" + e.text + "'");
            return e.type = Type::Unknown;
        }
''')
# currentItem, and the current-index methods
s.rep(r'''        // v9 stage 3: what a Loader shows, as a handle.
        if (kind_of(el) == "Loader" && name == "item")''', r'''        // v9 stage 4: a ListView's current row, as a handle.
        if (!el.instance_of && el.kind == "ListView" && name == "currentItem")
        {
            if (in_binding(env))
            {
                d_.error(e.loc, "a ListView's currentItem is a handle, which a binding cannot follow; "
                                "read it in a handler, or bind to currentIndex");
                e.type = Type::Unknown;
                return true;
            }
            const Element* blk = nullptr;
            for (const ElementPtr& ch : el.children)
                if (ch->in_view)
                    blk = ch.get();
            e.ref      = Ref::Handle;
            e.ref_what = 'u';
            e.ref_elem = &el;
            e.type     = blk ? copy_handle_type(*blk) : handle_type("Item", nullptr);
            wrote(env, "reads a ListView's currentItem");
            return true;
        }

        // v9 stage 3: what a Loader shows, as a handle.
        if (kind_of(el) == "Loader" && name == "item")''')
s.rep(r'''        else if (e.text == "positionViewAtBeginning" || e.text == "positionViewAtEnd")
        {
        }''', r'''        else if (e.text == "positionViewAtBeginning" || e.text == "positionViewAtEnd" ||
                 e.text == "incrementCurrentIndex" || e.text == "decrementCurrentIndex")
        {
        }''')
s.rep(r'''            d_.error(e.loc, "a ListView has no method '" + e.text + "'; it has positionViewAtIndex, "
                            "positionViewAtBeginning, positionViewAtEnd, indexAt and itemAtIndex");''', r'''            d_.error(e.loc, "a ListView has no method '" + e.text + "'; it has positionViewAtIndex, "
                            "positionViewAtBeginning, positionViewAtEnd, indexAt, itemAtIndex, "
                            "incrementCurrentIndex and decrementCurrentIndex");''')
# ListView.onPooled / onReused
s.rep(r'''        if (h.name.compare(0, 10, "Component.") == 0)
        {''', r'''        if (h.name == "ListView.onPooled" || h.name == "ListView.onReused")
        {
            if (!el.repeat_owner || !el.repeat_owner->in_view)
            {
                d_.error(h.loc, "'" + h.name + "' belongs on a ListView's delegate");
                return false;
            }
            h.kind     = HandlerKind::ViewEvent;
            h.rt_field = h.name.substr(9);
            return true;
        }

        if (h.name.compare(0, 10, "Component.") == 0)
        {''')
# header, footer and highlight belong to a ListView
s.rep(r'''            else if (!e->attached_as.empty())
            {
                const std::string& at   = e->attached_as;
                const std::string  type = at.substr(0, at.find('.'));''', r'''            else if (e->attached_as == "header" || e->attached_as == "footer" ||
                     e->attached_as == "highlight")
            {
                if (!e->parent || e->parent->instance_of || e->parent->kind != "ListView")
                    d_.error(e->loc, "'" + e->attached_as + "' is a ListView's");
                else
                    for (const ElementPtr& sib : e->parent->children)
                    {
                        if (sib.get() == e)
                            break;
                        if (sib->attached_as == e->attached_as)
                            d_.error(e->loc, "'" + e->attached_as + "' is given twice");
                    }
            }
            else if (!e->attached_as.empty())
            {
                const std::string& at   = e->attached_as;
                const std::string  type = at.substr(0, at.find('.'));''')
# a view's attached elements: Component wrappers opened
s.rep(r'''            if (!k->attached_as.empty() || k->kind == "Connections" || k->kind == "Binding" ||
                k->kind == "Component" || k->kind == "Timer")
            {
                e.children.push_back(std::move(k));
                continue;
            }''', r'''            if ((k->attached_as == "header" || k->attached_as == "footer" ||
                 k->attached_as == "highlight") && k->kind == "Component")
            {
                ElementPtr inner;
                for (ElementPtr& x : k->children)
                    if (x && x->attached_as.empty() && !inner)
                        inner = std::move(x);
                if (!inner)
                {
                    d_.error(k->loc, "a Component holds exactly one element");
                    continue;
                }
                inner->attached_as = k->attached_as;
                k = std::move(inner);
            }
            if (!k->attached_as.empty() || k->kind == "Connections" || k->kind == "Binding" ||
                k->kind == "Component" || k->kind == "Timer")
            {
                e.children.push_back(std::move(k));
                continue;
            }''')
s.save()

# ---- emitter -------------------------------------------------------------------------------
e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''bool attached_by_hand(const std::string& at)
{
    return at == "validator" || at == "transform" || at == "gradient" ||''', r'''bool attached_by_hand(const std::string& at)
{
    return at == "header" || at == "footer" || at == "highlight" ||
           at == "validator" || at == "transform" || at == "gradient" ||''')
# the component and a copy hand a view its header, footer and highlight
e.rep(r'''        // A scroll bar goes on the Flickable or the ScrollView it belongs to. A
        // validator is wired by anchor_wiring() instead.''', r'''        // A ListView's header, footer and highlight.
        for (const Element* e : info.elements)
            if ((e->attached_as == "header" || e->attached_as == "footer" ||
                 e->attached_as == "highlight") && !e->owning_repeat && e->parent)
                o << "    " << e->parent->var << "." << e->attached_as << " = &"
                  << element_item(*e, "") << ";\n";

        // A scroll bar goes on the Flickable or the ScrollView it belongs to. A
        // validator is wired by anchor_wiring() instead.''')
e.rep(r'''        for (const Element* e : own)
            if (!e->attached_as.empty() && !attached_by_hand(e->attached_as) && e->parent)''', r'''        for (const Element* e : own)
            if ((e->attached_as == "header" || e->attached_as == "footer" ||
                 e->attached_as == "highlight") && e->parent)
                o << "    " << in_it.of(e->parent) << e->parent->var << "." << e->attached_as << " = &"
                  << element_item(*e, "") << ";\n";
        for (const Element* e : own)
            if (!e->attached_as.empty() && !attached_by_hand(e->attached_as) && e->parent)''')
# ListView.isCurrentItem and currentItem
e.rep(r'''        case Ref::Created:
        {''', r'''        case Ref::ViewCurrent:
            return "(" + k.copy_of(e.ref_elem) + "i_ == " + k.of(e.ref_elem->parent) +
                   e.ref_elem->parent->var + ".current_index())";

        case Ref::Created:
        {''')
e.rep(r'''            // A Loader's item: the copy of whichever of its blocks has one.
            if (e.ref_what == 'l')''', r'''            // A ListView's current row.
            if (e.ref_what == 'u')
            {
                const Element* blk = nullptr;
                for (const ElementPtr& ch : e.ref_elem->children)
                    if (ch->in_view)
                        blk = ch.get();
                const std::string t = cxx_type(e.type);
                if (!blk)
                    return t + "()";
                const std::string v = k.of(e.ref_elem) + e.ref_elem->var;
                const std::string p = "p" + std::to_string(tmp_++) + "_";
                return "[&]() -> " + t + " { auto* " + p + " = static_cast<" + info_name(*blk) + "::Rep" +
                       std::to_string(blk->repeat_index) + "*>(" + v + ".copy_at(" + v +
                       ".current_index())); return " + p + " ? " + t + "(" + copy_handle(*blk, p) + ") : " + t +
                       "(); }()";
            }

            // A Loader's item: the copy of whichever of its blocks has one.
            if (e.ref_what == 'l')''')
e.rep(r'''                if (e.text == "positionViewAtEnd")
                    return v + ".position_view_at_end()";''', r'''                if (e.text == "positionViewAtEnd")
                    return v + ".position_view_at_end()";
                if (e.text == "incrementCurrentIndex")
                    return v + ".increment_current_index()";
                if (e.text == "decrementCurrentIndex")
                    return v + ".decrement_current_index()";''')
# reuseItems: parking copies, and the copy's pooled and reused handlers
e.rep(r'''            if (rep->in_view)
                o << ind << "static int dil_view" << n << "_count_(void* s_);\n"''', r'''            if (rep->in_view && view_reuses(*rep))
                o << ind << "dil::Copies<" << rep_cls(*rep) << "> " << rep_vec(*rep)
                  << "parked_;   // reuseItems: copies set aside\n"
                  << ind << "static void dil_view" << n << "_pooled_(void* s_, void* r_);\n"
                  << ind << "static void dil_view" << n
                  << "_reused_(void* s_, void* r_, int row_, const dil::Ctx* c_);\n";
            if (rep->in_view)
                o << ind << "static int dil_view" << n << "_count_(void* s_);\n"''')
e.rep(r'''            if (follows_model(*rep))
                o << "    " << v << "changed = &dil_view" << n << "_changed_;\n";
        }''', r'''            if (follows_model(*rep))
                o << "    " << v << "changed = &dil_view" << n << "_changed_;\n";
            if (view_reuses(*rep))
                o << "    " << v << "pooled = &dil_view" << n << "_pooled_;\n"
                     "    " << v << "reused = &dil_view" << n << "_reused_;\n";
        }''')
e.rep(r'''        if (follows_model(rep))
            o << "\nvoid " << scope << "::dil_view" << n << "_changed_(void* r_, uint64_t fields_)\n{\n"
                 "    static_cast<" << cls << "*>(r_)->dil_row_changed_(fields_);\n}\n";
    }''', r'''        if (follows_model(rep))
            o << "\nvoid " << scope << "::dil_view" << n << "_changed_(void* r_, uint64_t fields_)\n{\n"
                 "    static_cast<" << cls << "*>(r_)->dil_row_changed_(fields_);\n}\n";
        if (view_reuses(rep))
        {
            o << "\nvoid " << scope << "::dil_view" << n << "_pooled_(void* s_, void* r_)\n{\n"
                 "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
                 "    std::vector<" << cls << "*>& v_ = s->" << vec << ".items();\n"
                 "    for (size_t i_ = 0; i_ < v_.size(); ++i_)\n"
                 "        if (v_[i_] == r_)\n        {\n"
                 "            v_.erase(v_.begin() + (long)i_);\n"
                 "            break;\n        }\n"
                 "    s->" << vec << "parked_.items().push_back(static_cast<" << cls << "*>(r_));\n"
                 "    static_cast<" << cls << "*>(r_)->dil_pooled_();\n}\n";
            o << "\nvoid " << scope << "::dil_view" << n
              << "_reused_(void* s_, void* r_, int row_, const dil::Ctx* c_)\n{\n"
                 "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
                 "    " << cls << "* r = static_cast<" << cls << "*>(r_);\n"
                 "    std::vector<" << cls << "*>& p_ = s->" << vec << "parked_.items();\n"
                 "    for (size_t i_ = 0; i_ < p_.size(); ++i_)\n"
                 "        if (p_[i_] == r)\n        {\n"
                 "            p_.erase(p_.begin() + (long)i_);\n"
                 "            break;\n        }\n"
                 "    s->" << vec << ".items().push_back(r);\n"
                 "    r->dil_set_index_(row_);\n"
              << (follows_model(rep) ? "    r->dil_row_changed_(dil::kAllFields);\n" : "") <<
                 "    r->dil_reused_();\n"
                 "    if (c_)\n    {\n"
                 "        r->dil_attach_(c_);\n"
                 "        r->dil_sync_(*c_);\n"
                 "        r->dil_flush_(*c_, 0);\n"
                 "    }\n}\n";
        }
    }

    // Whether a view's block reuses its copies: the view writes reuseItems.
    static bool view_reuses(const Element& rep)
    {
        if (!rep.in_view || !rep.parent)
            return false;
        for (const Assignment& a : rep.parent->props)
            if (a.name == "reuseItems")
                return true;
        return false;
    }

    // A view block's copy's ListView.onPooled or onReused, or null.
    static const Handler* view_event(const Element& rep, const char* which)
    {
        if (rep.children.empty())
            return nullptr;
        for (const Handler& h : rep.children[0]->handlers)
            if (h.kind == HandlerKind::ViewEvent && h.rt_field == which)
                return &h;
        return nullptr;
    }''')
# the copy says it was pooled or reused
e.rep(r'''             "        dil::Item& dil_item_() override { return item(); }\n"''', r'''             "        dil::Item& dil_item_() override { return item(); }\n"
          << (view_reuses(blk) ? "        void dil_pooled_();\n        void dil_reused_();\n" : "") <<''')
e.rep(r'''        // ---- the index ----
        o << "\nvoid " << cls << "::dil_set_index_(int i)\n{\n"''', r'''        // ---- a view's pooling ----
        if (view_reuses(blk))
            for (const char* which : { "pooled", "reused" })
            {
                const Handler* h = view_event(blk, std::string(which) == "pooled" ? "onPooled" : "onReused");
                o << "\nvoid " << cls << "::dil_" << which << "_()\n{\n";
                if (h)
                    o << "    h" << h->index << "_(this);\n";
                o << "}\n";
            }

        // ---- the index ----
        o << "\nvoid " << cls << "::dil_set_index_(int i)\n{\n"''')
e.save()
print('ok')
