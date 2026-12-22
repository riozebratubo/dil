#!/usr/bin/env python3
"""v8 stage 4, emitter: positioner transitions, AnchorAnimation and
ParentAnimation. Applied once; see patch.py.
"""
from patch import edit

E = "dil/compiler/dil_emit.cpp"

# ---- which animations are ticked -----------------------------------------------------
edit(E, """bool anim_top(const Element& e)
{
    return is_anim_elem(e) && !e.pseudo &&
           !(e.parent && (is_anim_elem(*e.parent) || e.parent->attached_as == "behavior"));
}""", """bool anim_top(const Element& e)
{
    // A positioner's transition is not ticked: the positioner plays it.
    return is_anim_elem(e) && !e.pseudo && !e.view_role &&
           !(e.parent && (is_anim_elem(*e.parent) || e.parent->attached_as == "behavior"));
}

// The positioner a transition, or an animation inside one, belongs to.
const Element* view_owner(const Element& e)
{
    if (e.view_role)
        return e.parent;
    return e.view_top ? e.view_top->parent : nullptr;
}

// Whether a positioner has transitions, and whether any of their values reads
// ViewTransition.* -- which the setup function then sets.
bool has_view_setup(const Info& info, const Element& pos)
{
    for (const Element* e : info.elements)
        if (view_owner(*e) == &pos)
            for (const Assignment& a : e->props)
                if (a.per_item)
                    return true;
    return false;
}""")

# ---- the header ------------------------------------------------------------------------
edit(E, """        if (any_anim)
            o << "#include \\"dil/runtime/dil_anim.h\\"\\n";
""", """        if (any_anim)
            o << "#include \\"dil/runtime/dil_anim.h\\"\\n";

        // A positioner with add, move or populate transitions.
        bool any_view = false;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
                any_view = any_view || e->motion_slot >= 0;
        if (any_view)
            o << "#include \\"dil/runtime/dil_view_transition.h\\"\\n";
""")

edit(E, """        // What each animation element writes and reads, as floats.
        for (const Element* e : info.elements)
        {
            if (!is_anim_elem(*e) || e->owning_repeat || e->pseudo)
                continue;""", """        // What a positioner's transitions read of ViewTransition, per item.
        for (const Element* e : info.elements)
            if (e->motion_slot >= 0 && has_view_setup(info, *e))
                o << "    static void dil_vts" << e->index
                  << "_(void* self_, const dil::ViewTransitionInfo& vt_);\\n";

        // What each animation element writes and reads, as floats.
        for (const Element* e : info.elements)
        {
            if (!is_anim_elem(*e) || e->owning_repeat || e->pseudo)
                continue;""")

edit(E, """                for (size_t i = 0; i < e->anim_props.size(); ++i)
                {
                    const Element::AnimRef& r = e->anim_props[i];
                    if (r.behavior)
                        continue;
                    o << "    static void dil_aw" << anim_id(*e, i) << "(void* self_, const float* v_);\\n\"""",
"""                for (size_t i = 0; i < e->anim_props.size(); ++i)
                {
                    const Element::AnimRef& r = e->anim_props[i];
                    if (r.behavior || r.view >= 0)
                        continue;
                    o << "    static void dil_aw" << anim_id(*e, i) << "(void* self_, const float* v_);\\n\"""")

edit(E, """    void anim_members(std::ostringstream& o, const Info& info) const
    {
        bool any = false;""", """    void anim_members(std::ostringstream& o, const Info& info) const
    {
        for (const Element* e : info.elements)
            if (e->motion_slot >= 0)
                o << "    dil::ViewTransitioner " << e->var << "vt_;   // "
                  << (e->id.empty() ? e->kind : e->id) << "'s add, move and populate\\n";

        bool any = false;""")

# ---- slots -----------------------------------------------------------------------------
edit(E, """        if (s.is_scale || s.is_bounds || s.is_scroll || s.source || s.is_global || s.is_index ||
            s.is_state_set || s.is_enabled || s.is_poll)
            return std::string();""", """        if (s.is_scale || s.is_bounds || s.is_scroll || s.source || s.is_global || s.is_index ||
            s.is_state_set || s.is_enabled || s.is_poll || s.is_motion)
            return std::string();""")

edit(E, """        if (s.parent_ov >= 0) return "S_parent" + std::to_string(s.index) + "_" + s.elem->var;
        if (s.is_prop)   return "S_" + s.prop->name;""", """        if (s.parent_ov >= 0) return "S_parent" + std::to_string(s.index) + "_" + s.elem->var;
        if (s.is_motion) return "S_motion_" + s.elem->var;
        if (s.is_prop)   return "S_" + s.prop->name;""")

edit(E, """        if (s.parent_ov >= 0) return elem + ".parent (states)";
        if (s.is_prop)   return s.prop->name;
        return elem + "." + s.assign->name;""", """        if (s.parent_ov >= 0) return elem + ".parent (states)";
        if (s.is_motion) return elem + " (moving children)";
        if (s.is_prop)   return s.prop->name;
        return elem + "." + s.assign->name;""")

s = open(E, encoding="utf-8").read()
i = s.index("static std::string slot_desc(const Slot& s)")
j = s.index("else if (s.is_count)  d = \"how many copies of for \"", i)
line_end = s.index("\n", j) + 1
old = s[j:line_end]
edit(E, old, old + " " * (j - s.rindex("\n", 0, j) - 1) +
     "else if (s.is_motion) d = \"children of \" + s.elem->var + \" on their way into place\";\n")

# ---- ViewTransition.* --------------------------------------------------------------------
edit(E, """        case Ref::RepeatVar:
            return std::string(k.self) + "i_";
""", """        case Ref::RepeatVar:
            return std::string(k.self) + "i_";

        case Ref::ViewTransition:
            return e.ref_what == 'i' ? std::string("vt_.index")
                 : e.ref_what == 'd' ? std::string("dil::Point{ vt_.x, vt_.y }")
                                     : std::string("(*vt_.targets)");
""")

edit(E, """        if (!a.spec || !a.value)
            return;

        // Wired by anchor_wiring(), from what sema resolved.""", """        if (!a.spec || !a.value)
            return;

        // Set for each item a positioner's transition is played for.
        if (a.per_item)
            return;

        // Wired by anchor_wiring(), from what sema resolved.""")

# ---- trampolines -----------------------------------------------------------------------
edit(E, """                for (size_t i = 0; i < e->anim_props.size(); ++i)
                {
                    const Element::AnimRef& r = e->anim_props[i];
                    if (r.ov >= 0)
                    {
                        const StateOverride& ov = info.overrides[(size_t)r.ov];""", """                for (size_t i = 0; i < e->anim_props.size(); ++i)
                {
                    const Element::AnimRef& r = e->anim_props[i];
                    if (r.view >= 0)
                    {
                        if (value && value->value)
                            o << "    self." << view_owner(*e)->var << "vt_.set(" << r.view
                              << ", (float)(" << ex(*value->value, Ek{ "self.", false }) << "));\\n";
                        continue;
                    }
                    if (r.ov >= 0)
                    {
                        const StateOverride& ov = info.overrides[(size_t)r.ov];""")

edit(E, """            for (size_t i = 0; i < e->anim_props.size(); ++i)
            {
                const Element::AnimRef& r = e->anim_props[i];
                if (r.behavior)
                    continue;   // it writes into the Behavior's follower""", """            for (size_t i = 0; i < e->anim_props.size(); ++i)
            {
                const Element::AnimRef& r = e->anim_props[i];
                if (r.view >= 0)
                    continue;   // it writes into the item's run, through the runtime's
                if (r.behavior)
                    continue;   // it writes into the Behavior's follower""")

edit(E, """    void animation_defs(std::ostringstream& o, const Info& info) const
    {
        const std::string cls = info.comp->name;""", """    void animation_defs(std::ostringstream& o, const Info& info) const
    {
        const std::string cls = info.comp->name;

        // A positioner's transitions: the values that read ViewTransition, set
        // for the item about to be played.
        for (const Element* pos : info.elements)
        {
            if (pos->motion_slot < 0 || !has_view_setup(info, *pos))
                continue;
            o << "\\n// " << (pos->id.empty() ? pos->kind : pos->id)
              << "'s transitions: what reads ViewTransition, for one item.\\n"
                 "void " << cls << "::dil_vts" << pos->index
              << "_(void* self_, const dil::ViewTransitionInfo& vt_)\\n{\\n"
                 "    " << cls << "& self = *static_cast<" << cls << "*>(self_);\\n"
                 "    (void)self;\\n";
            for (const Element* e : info.elements)
            {
                if (view_owner(*e) != pos)
                    continue;
                for (const Assignment& a : e->props)
                    if (a.per_item && a.value && a.spec)
                        o << "    self." << e->var << "." << a.spec->field << " = "
                          << ex(*a.value, Ek{ "self.", false }) << ";\\n";
            }
            o << "}\\n";
        }""")

# ---- wiring ----------------------------------------------------------------------------
edit(E, """        if (e.parent && is_anim_elem(*e.parent))
            o << "    " << e.parent->var << ".add(&" << e.var << ");\\n";
""", """        if (e.parent && is_anim_elem(*e.parent))
            o << "    " << e.parent->var << ".add(&" << e.var << ");\\n";

        // A positioner's transition: the positioner plays it.
        if (e.view_role)
        {
            const Element&    pos  = *e.parent;
            const std::string vt   = pos.var + "vt_";
            const char* const kind = e.view_role == 'a' ? "Add" : e.view_role == 'm' ? "Move" : "Populate";
            if (pos.motion_slot >= 0)
            {
                o << "    " << vt << ".trans[dil::ViewTransitioner::" << kind << "] = &" << e.var << ";\\n"
                     "    " << vt << ".moves[dil::ViewTransitioner::" << kind << "] = " << e.view_moves
                  << ";\\n";
                // Once per positioner, with its first transition.
                bool first = true;
                for (const ElementPtr& ch : pos.children)
                {
                    if (ch.get() == &e)
                        break;
                    if (ch->view_role)
                        first = false;
                }
                if (first)
                {
                    o << "    " << pos.var << ".hook = &" << vt << ";\\n";
                    if (has_view_setup(info, pos))
                        o << "    " << vt << ".setup     = &" << cls << "::dil_vts" << pos.index << "_;\\n"
                             "    " << vt << ".setup_ctx = this;\\n";
                }
            }
            return;
        }

        // An AnchorAnimation's and a ParentAnimation's items.
        if (e.kind == "AnchorAnimation" || e.kind == "ParentAnimation")
        {
            if (!e.anim_items.empty())
            {
                o << "    {\\n        dil::Item* const items_[] = {";
                for (size_t i = 0; i < e.anim_items.size(); ++i)
                    o << (i ? ", " : " ") << "&" << element_item(*e.anim_items[i], "");
                o << " };\\n        " << e.var << ".set_items(items_, " << e.anim_items.size() << ");\\n    }\\n";
            }
            if (e.via)
                o << "    " << e.var << ".via = &" << e.via->var << ";\\n";
            return;
        }

        // Moving one of the item's five, in a positioner's transition.
        if (!e.anim_props.empty() && e.anim_props[0].view >= 0 && e.kind != "PropertyAction")
        {
            o << "    {\\n        static const dil::AnimProp kProps[] = {\\n";
            for (const Element::AnimRef& r : e.anim_props)
                o << "            dil::ViewTransitioner::kProps[" << r.view << "],\\n";
            o << "        };\\n        " << e.var << ".set_props(kProps, " << e.anim_props.size() << ", &"
              << view_owner(e)->var << "vt_);\\n    }\\n";
            const Assignment* from = assignment_of(e, "from");
            const Assignment* to   = assignment_of(e, "to");
            if (from && from->value)
                o << "    " << e.var << ".has_from = true;\\n";
            if (to && to->value)
                o << "    " << e.var << ".has_to = true;\\n";
            return;
        }
""")

# ---- per frame ---------------------------------------------------------------------------
edit(E, """        // A transition that has ended lets go of what it held.
        if (!rep)
            for (size_t mi = 0; mi < info.machines.size(); ++mi)""", """        // An AnchorAnimation moving something lays the screen out again, by
        // dirtying the anchors it moves.
        if (!rep)
            for (const Element* e : info.elements)
            {
                if (e->kind != "AnchorAnimation" || e->pseudo || e->owning_repeat)
                    continue;
                o << "    if (" << e->var << ".take_layout())   // " << (e->id.empty() ? e->kind : e->id)
                  << "\\n    {\\n";
                for (const Element* it : e->anim_items)
                    for (const AnchorOverride& ao : info.anchor_ovs)
                        if (ao.elem == it && ao.slot >= 0)
                            o << "        dirty_.or_mask(" << g << "::kMasks[" << g << "::"
                              << slot_id(info.slots[(size_t)ao.slot]) << "]);\\n";
                o << "        moved_ = true;\\n    }\\n";
            }

        // A positioner's children on their way into place.
        if (!rep)
            for (const Element* e : info.elements)
                if (e->motion_slot >= 0)
                    o << "    if (" << e->var << "vt_.step(c.dt))   // "
                      << (e->id.empty() ? e->kind : e->id) << "'s transitions\\n    {\\n"
                         "        dirty_.or_mask(" << g << "::kMasks[" << g << "::"
                      << slot_id(info.slots[(size_t)e->motion_slot]) << "]);\\n"
                         "        moved_ = true;\\n    }\\n";

        // A transition that has ended lets go of what it held.
        if (!rep)
            for (size_t mi = 0; mi < info.machines.size(); ++mi)""")

# ---- ParentChange: via, and x and y in the new parent's terms ------------------------------
edit(E, """        const std::string     it = "&" + element_item(e, k.of(&e));
        std::string r = "{ switch (" + std::string(k.out()) + m.prop->name + "_) { ";
        for (const auto& pp : po.parents)
            r += "case " + m.enum_name + "::" + pp.first->name + ": dil::move_item(" + it + ", &" +
                 k.of(pp.second) + pp.second->var + ", -1); break; ";
        r += "default: dil::move_item(" + it + ", &" + k.of(e.parent) + e.parent->var + ", " +
             std::to_string(e.home_index) + "); break; } }";
        return r;""", """        const std::string     it = "&" + element_item(e, k.of(&e));
        std::string r = "{ dil::ItemContainer* to_ = nullptr; int at_ = -1; switch (" +
                        std::string(k.out()) + m.prop->name + "_) { ";
        for (const auto& pp : po.parents)
            r += "case " + m.enum_name + "::" + pp.first->name + ": to_ = &" + k.of(pp.second) +
                 pp.second->var + "; break; ";
        r += "default: to_ = &" + k.of(e.parent) + e.parent->var + "; at_ = " +
             std::to_string(e.home_index) + "; break; } ";

        // An x or a y a transition moves: its follower is in the old parent's
        // terms until it is told the difference.
        std::vector<const StateOverride*> xy;
        for (const StateOverride& ov : info.overrides)
            if (ov.elem == &e && ov.spec && !ov.inst && ov.anim >= 0 &&
                (std::string(ov.spec->name) == "x" || std::string(ov.spec->name) == "y"))
                xy.push_back(&ov);
        if (!xy.empty())
            r += "dil::ItemContainer* was_ = dil::transit_home(" + it + "); if (!was_) was_ = "
                 "static_cast<dil::ItemContainer*>((" + it + ")->parent); ";

        // Through a ParentAnimation's `via`, while the transition that has one runs.
        if (!po.routes.empty())
        {
            const std::string M = std::string(k.out()) + m.prefix;
            r += "dil::transit_drop(" + it + "); bool routed_ = false; switch (" + M + "_trans_) { ";
            for (const auto& rt : po.routes)
                r += "case " + std::to_string(rt.first) + ": routed_ = " + k.of(rt.second) +
                     rt.second->var + ".route(" + it + ", to_, at_); break; ";
            r += "default: break; } if (!routed_) dil::move_item(" + it + ", to_, at_); ";
        }
        else
        {
            r += "dil::move_item(" + it + ", to_, at_); ";
        }

        if (!xy.empty())
        {
            r += "if (was_ && was_ != to_) { const dil::Vec2 d_ = was_->child_origin() - to_->child_origin(); ";
            for (const StateOverride* ov : xy)
            {
                const std::string A    = std::string(k.out()) + info.anims[(size_t)ov->anim].var;
                const std::string axis = ov->spec->name;
                r += A + ".shift(d_." + axis + " / c.scale); " + element_item(e, k.of(&e)) + "." + axis +
                     " = " + A + ".current() * c.scale; ";
            }
            r += "} ";
        }
        return r + "}";""")
