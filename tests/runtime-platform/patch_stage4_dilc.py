# v11 stage 4: dilc marks the top of every static subtree, and the generated
# component gives it a dil::PaintCache. See "Static subtrees" in
# dil/runtime/dil.cpp for the runtime half.

def patch(path, pairs):
    s = open(path, encoding='utf-8').read()
    for old, new in pairs:
        assert s.count(old) == 1, (path, old[:80])
        s = s.replace(old, new, 1)
    open(path, 'w', encoding='utf-8').write(s)

patch('dil/compiler/dil_ast.h', [(
'''    int repeat_index      = -1;
    int repeat_count_slot = -1;
    int repeat_index_slot = -1;
};
''',
'''    int repeat_index      = -1;
    int repeat_count_slot = -1;
    int repeat_index_slot = -1;

    // v11 stage 4, filled in by emission: the top of a subtree nothing can
    // change the drawing of but its layout, which the runtime then draws from
    // a recording. See mark_paint_caches() in dil_emit.cpp.
    bool paint_cache = false;
};
''')])

E = 'dil/compiler/dil_emit.cpp'
patch(E, [
# run(): mark before anything is written.
('''        for (const Info& info : infos_)
            infos_for_ref_.push_back(&info);

        Output out;
''',
'''        for (const Info& info : infos_)
            infos_for_ref_.push_back(&info);

        for (const Info* info : own_infos_)
            mark_paint_caches(*info);

        Output out;
'''),
# members inside a block class
('''                if (e->has_accessible)
                    o << "        dil::AccessibleAttached " << e->var << "accessible_;\\n";
''',
'''                if (e->has_accessible)
                    o << "        dil::AccessibleAttached " << e->var << "accessible_;\\n";
                if (e->paint_cache)
                    o << "        dil::PaintCache " << e->var << "paint_;\\n";
'''),
# members of the component
('''                if (e->has_accessible)
                    o << "    dil::AccessibleAttached " << e->var << "accessible_;\\n";
''',
'''                if (e->has_accessible)
                    o << "    dil::AccessibleAttached " << e->var << "accessible_;\\n";
                if (e->paint_cache)
                    o << "    dil::PaintCache " << e->var << "paint_;   // a static subtree\\n";
'''),
# wiring in the constructor
('''        if (e.has_accessible)
            o << "    " << element_item(e, "") << ".accessible = &" << e.var << "accessible_;\\n";
''',
'''        if (e.has_accessible)
            o << "    " << element_item(e, "") << ".accessible = &" << e.var << "accessible_;\\n";
        if (e.paint_cache)
            o << "    " << element_item(e, "") << ".paint_cache = &" << e.var << "paint_;\\n";
'''),
# the analysis, before anchor_wiring
('''    // Points an anchored element at its dil::Anchors and fills in the lines
    // dilc resolved.''',
'''    //-------------------------------------------------------------------------
    // Static subtrees (v11 stage 4)
    //-------------------------------------------------------------------------
    //
    // An element is static when nothing can change what it draws once it is
    // built, except where layout puts it: every property it has is a literal,
    // or a length that follows only the display scale, and nothing -- a
    // handler, a state, an animation, a Binding, an alias, native code naming
    // it -- writes it afterwards. The kinds are the ones whose painting is a
    // function of their fields alone; a picture decodes on its own time, an
    // editor has a caret, a view scrolls and an instance is another
    // component's business. The top of every subtree that is static all the
    // way down, and big enough to be worth it, gets a dil::PaintCache.

    static bool paint_static_kind(const Element& e)
    {
        static const char* const kKinds[] = {
            "Item", "Rectangle", "Text", "Row", "Column", "Flow", "Grid",
            "ColumnLayout", "RowLayout", "VerticalLayout", "HorizontalLayout", "GridLayout",
        };
        for (const char* k : kKinds)
            if (e.kind == k)
                return e.attached_as.empty();
        if (e.kind == "Gradient")
            return e.attached_as == "gradient";
        if (e.kind == "GradientStop")
            return true;
        return false;
    }

    // Whether `id` appears in `text` as a whole identifier.
    static bool names_id(const std::string& text, const std::string& id)
    {
        auto ident = [](char ch) {
            return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                   (ch >= '0' && ch <= '9') || ch == '_';
        };
        for (size_t at = text.find(id); at != std::string::npos; at = text.find(id, at + 1))
        {
            const bool before = at > 0 && ident(text[at - 1]);
            const bool after  = at + id.size() < text.size() && ident(text[at + id.size()]);
            if (!before && !after)
                return true;
        }
        return false;
    }

    static void mark_paint_caches(const Info& info)
    {
        if (!info.comp || !info.comp->root)
            return;

        std::set<const Element*> moved;   // written, animated or reached after construction

        for (const Slot& s : info.slots)
        {
            if (!s.elem)
                continue;
            bool scale_only = s.assign && !s.source && !s.breakable &&
                              s.geo_reads.empty() && s.geo_deps.empty() && !s.is_scroll &&
                              !s.is_enabled && !s.is_poll && !s.is_bind && !s.is_count &&
                              !s.is_index && !s.is_motion && !s.is_row && !s.is_block_prop &&
                              !s.is_model_rev && !s.is_created && s.sf_what == 0 &&
                              s.state_ov < 0 && s.anchor_ov < 0 && s.parent_ov < 0 &&
                              !s.is_language && !s.is_platform && !s.is_global;
            for (int d : s.deps)
                if (d < 0 || (size_t)d >= info.slots.size() || !info.slots[(size_t)d].is_scale)
                    scale_only = false;
            if (!scale_only)
                moved.insert(s.elem);
        }
        for (const StateOverride& o : info.overrides)   moved.insert(o.elem);
        for (const AnchorOverride& o : info.anchor_ovs) moved.insert(o.elem);
        for (const ParentOverride& o : info.parent_ovs)
        {
            moved.insert(o.elem);
            for (const auto& p : o.parents)
                moved.insert(p.second);
        }
        for (const TransInfo& t : info.trans) moved.insert(t.elem);
        for (const AnimInfo& a : info.anims)  moved.insert(a.elem);
        for (const PropDecl& p : info.comp->props)
            if (p.alias_elem)
                moved.insert(p.alias_elem);

        std::vector<const std::string*> natives;
        for (const FuncDecl& fn : info.comp->funcs)
            if (fn.is_native)
                natives.push_back(&fn.native);
        for (const Element* e : info.elements)
        {
            for (const Handler& h : e->handlers)
                if (h.is_native)
                    natives.push_back(&h.native);
            for (const Element::AnimRef& r : e->anim_props)
                moved.insert(r.elem);
            for (const Element* t : e->anim_items)    moved.insert(t);
            for (const Element* t : e->trans_targets) moved.insert(t);
            moved.insert(e->via);
            moved.insert(e->bind_elem);
        }
        for (const Element* e : info.elements)
            if (!e->id.empty())
                for (const std::string* n : natives)
                    if (names_id(*n, e->id))
                    {
                        moved.insert(e);
                        break;
                    }

        auto self_static = [&](const Element& e) {
            return !moved.count(&e) && !e.pseudo && !e.instance_of && !e.repeat &&
                   paint_static_kind(e) && !e.has_layer && !e.has_shader && !e.is_handler &&
                   !e.has_drag && !e.has_transform && !e.has_keys && !e.has_keynav &&
                   !e.overlay && e.on_prop.empty() && e.handlers.empty() && e.animates.empty() &&
                   !e.has_states && e.states.empty() && e.anchor_alts.empty() &&
                   e.alt_parents.empty() && e.alt_children.empty() && e.state_slots.empty() &&
                   e.inst_state_slots.empty() && e.runtime_override.empty() &&
                   !e.create_target && e.object_index < 0 && !e.in_view && !e.detached &&
                   e.machine < 0 && e.view_role == 0 && e.motion_slot < 0 &&
                   e.image_path.empty();
        };

        // Static all the way down, and how much is under it.
        std::map<const Element*, bool> whole;
        std::map<const Element*, int>  items;
        std::map<const Element*, bool> text;
        std::function<bool(const Element&)> walk = [&](const Element& e) {
            bool ok  = self_static(e);
            int  n   = (e.kind == "Gradient" || e.kind == "GradientStop") ? 0 : 1;
            bool txt = e.kind == "Text";
            for (const ElementPtr& ch : e.children)
            {
                ok = walk(*ch) && ok;
                n += items[ch.get()];
                txt = txt || text[ch.get()];
            }
            whole[&e] = ok;
            items[&e] = n;
            text[&e]  = txt;
            return ok;
        };
        walk(*info.comp->root);

        // The topmost static element on each path, when there is text under it
        // or enough to paint that copying beats tessellating.
        for (Element* e : info.elements)
            if (whole[e] && (!e->parent || !whole[e->parent]) && (text[e] || items[e] >= 3))
                e->paint_cache = true;
    }

    // Points an anchored element at its dil::Anchors and fills in the lines
    // dilc resolved.'''),
])
print('ok')
