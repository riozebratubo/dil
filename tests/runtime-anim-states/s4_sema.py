#!/usr/bin/env python3
"""v8 stage 4, sema: positioner transitions (add, move, populate, with
ViewTransition.*), AnchorAnimation and ParentAnimation. Applied once; see
patch.py.
"""
from patch import edit

H = "dil/compiler/dil_sema.h"
S = "dil/compiler/dil_sema.cpp"

# ---- dil_sema.h ----------------------------------------------------------------------
edit(H, """    bool is_state_set = false;   // the state a handler last assigned""",
"""    bool is_state_set = false;   // the state a handler last assigned
    bool is_motion    = false;   // a positioner's transitions moving its children: elem""")

edit(H, """struct ParentOverride
{
    Element* elem    = nullptr;
    int      machine = 0;
    std::vector<std::pair<const StateDecl*, Element*>> parents;
    int      slot    = -1;
};""", """struct ParentOverride
{
    Element* elem    = nullptr;
    int      machine = 0;
    std::vector<std::pair<const StateDecl*, Element*>> parents;
    int      slot    = -1;

    // The transitions (by their place in the machine's) with a ParentAnimation
    // that takes the element through its `via`, and that ParentAnimation.
    std::vector<std::pair<int, const Element*>> routes;
};""")

# ---- kinds ---------------------------------------------------------------------------
edit(S, """bool is_anim_group(const std::string& kind)
{
    return kind == "SequentialAnimation" || kind == "ParallelAnimation" || kind == "Transition";
}""", """bool is_anim_group(const std::string& kind)
{
    return kind == "SequentialAnimation" || kind == "ParallelAnimation" || kind == "Transition" ||
           kind == "ParentAnimation";
}""")

edit(S, """bool is_animation(const std::string& kind)
{
    return is_property_anim(kind) || is_anim_group(kind) || kind == "PauseAnimation" ||""",
"""bool is_animation(const std::string& kind)
{
    return is_property_anim(kind) || is_anim_group(kind) || kind == "PauseAnimation" ||
           kind == "AnchorAnimation" ||""")

edit(S, """const PropSpec kPropertyAction[] = {""", """// v8 stage 4. An AnchorAnimation moves what the AnchorChanges of a state change
// move, or those of `targets`; a ParentAnimation takes what a ParentChange
// moves -- or `target` -- through `via`.
const PropSpec kAnchorAnim[] = {
    { "duration",           TypeKind::Real,    false, false, Sink::Field,       "ms"               },
    { "easing.type",        TypeKind::String,  false, false, Sink::EasingEnum,  "easing.type"      },
    { "easing.amplitude",   TypeKind::Real,    false, false, Sink::Field,       "easing.amplitude" },
    { "easing.period",      TypeKind::Real,    false, false, Sink::Field,       "easing.period"    },
    { "easing.overshoot",   TypeKind::Real,    false, false, Sink::Field,       "easing.overshoot" },
    { "easing.bezierCurve", TypeKind::Real,    false, false, Sink::BezierCurve, "easing.points"    },
    { "targets",            TypeKind::Unknown, false, false, Sink::AnimTarget,  ""                 },
};

const PropSpec kParentAnim[] = {
    { "target",    TypeKind::Unknown, false, false, Sink::AnimTarget, "" },
    { "via",       TypeKind::Unknown, false, false, Sink::AnimTarget, "" },
    { "newParent", TypeKind::Unknown, false, false, Sink::AnimTarget, "" },
};

const PropSpec kPropertyAction[] = {""")

edit(S, """        if (kind == "PropertyAction")
            return look(kPropertyAction, name);
        if (kind == "SpringAnimation")""", """        if (kind == "PropertyAction")
            return look(kPropertyAction, name);
        if (kind == "AnchorAnimation")
            if (const PropSpec* p = look(kAnchorAnim, name)) return p;
        if (kind == "ParentAnimation")
            if (const PropSpec* p = look(kParentAnim, name)) return p;
        if (kind == "SpringAnimation")""")

edit(S, """    if (kind == "Transition")       return "dil::Transition";
    return nullptr;""", """    if (kind == "Transition")       return "dil::Transition";
    if (kind == "AnchorAnimation")  return "dil::AnchorAnimation";
    if (kind == "ParentAnimation")  return "dil::ParentAnimation";
    return nullptr;""")

# ---- Env -----------------------------------------------------------------------------
edit(S, """    bool                      duration = false;   // an animation element's duration: 200ms, 0.2s
""", """    bool                      duration = false;   // an animation element's duration: 200ms, 0.2s
    bool                      view_read = false;  // ViewTransition.* was read
""")

# ---- marking -------------------------------------------------------------------------
edit(S, """            if (e->kind == "Transition")
            {
                if (e->attached_as != "transitions")
                    d_.error(e->loc, "a Transition is written in a `transitions: [ ]` list");
                e->attached_as = "animation";
            }
            else if (e->attached_as == "transitions")""", """            const bool view_slot = e->attached_as == "add" || e->attached_as == "move" ||
                                   e->attached_as == "populate";
            if (e->kind == "Transition")
            {
                if (view_slot)
                {
                    // A positioner's: what it plays for each item it places.
                    e->view_role = e->attached_as[0];
                    if (!e->parent || !is_positioner(e->parent->kind))
                        d_.error(e->loc, "'" + e->attached_as + "' is a transition a Row, a Column, "
                                         "a Flow or a Grid plays for the items it places");
                    else
                        for (const ElementPtr& sib : e->parent->children)
                        {
                            if (sib.get() == e)
                                break;
                            if (sib->view_role == e->view_role)
                                d_.error(e->loc, "'" + e->attached_as + "' is given twice");
                        }
                }
                else if (e->attached_as != "transitions")
                    d_.error(e->loc, "a Transition is written in a `transitions: [ ]` list");
                e->attached_as = "animation";
            }
            else if (view_slot)
            {
                d_.error(e->loc, "'" + e->attached_as + "' takes a Transition, not a " + e->kind);
                e->attached_as = "stateItem";
                e->pseudo      = true;
            }
            else if (e->attached_as == "transitions")""")

# ---- a machine's transitions are not a positioner's ------------------------------------
edit(S, """        for (const ElementPtr& ch : owner->children)
            if (ch->kind == "Transition")
                m.transitions.push_back(ch.get());""", """        for (const ElementPtr& ch : owner->children)
            if (ch->kind == "Transition" && !ch->view_role)
                m.transitions.push_back(ch.get());""")

# ---- what an animation may hold, and where ------------------------------------------------
edit(S, """        if (!e.on_prop.empty() && !e.parent)
            d_.error(e.on_loc, "a component cannot be an animation");
    }""", """        if (!e.on_prop.empty() && !e.parent)
            d_.error(e.on_loc, "a component cannot be an animation");

        // v8 stage 4.
        Element* top = &e;
        while (top->parent && top->parent->attached_as == "animation")
            top = top->parent;
        const bool view = top->kind == "Transition" && top->view_role;
        if ((e.kind == "AnchorAnimation" || e.kind == "ParentAnimation") &&
            (top == &e || top->kind != "Transition" || view))
            d_.error(e.loc, e.kind == "AnchorAnimation"
                                ? "an AnchorAnimation belongs in a state's Transition, where it moves "
                                  "what an AnchorChanges changes"
                                : "a ParentAnimation belongs in a state's Transition, where it moves "
                                  "what a ParentChange moves");
        if (!view)
            return;
        if (top != &e)
        {
            static const char* const kPlayable[] = { "NumberAnimation", "PropertyAnimation",
                                                     "RotationAnimation", "PauseAnimation",
                                                     "PropertyAction", "SequentialAnimation",
                                                     "ParallelAnimation" };
            bool ok = false;
            for (const char* k : kPlayable)
                ok = ok || e.kind == k;
            if (!ok)
                d_.error(e.loc, "a positioner's transition is played again from its start for each "
                                "item it moves, so it holds NumberAnimation, PropertyAnimation, "
                                "RotationAnimation, PauseAnimation, PropertyAction, "
                                "SequentialAnimation and ParallelAnimation; not a " + e.kind);
        }
        else
        {
            for (const Assignment& a : e.props)
                if (a.name == "from" || a.name == "to" || a.name == "reversible")
                    d_.error(a.loc, "a positioner's transition answers every item it moves; it has "
                                    "no '" + a.name + "'");
        }
        if (!e.handlers.empty())
            d_.error(e.handlers[0].loc, "a positioner's transition is played again for each item and "
                                        "each frame, so nothing in it has handlers");
    }

    // What an animation in a positioner's transition moves: one of the item's
    // x, y, opacity, scale and rotation, for whichever item it is played for.
    void view_targets(Element& e, Element& top, const Assignment* target, const Assignment* targets,
                      const Assignment* property, const Assignment* properties,
                      const Assignment* value)
    {
        if (target || targets)
            d_.error((target ? target : targets)->loc,
                     "an animation in a positioner's transition moves the item being placed; it "
                     "names no target");
        std::vector<std::string> names;
        if (property)
            anim_names(*property->value, names);
        if (properties)
            anim_names(*properties->value, names);
        Loc at = property ? property->value->loc : properties ? properties->value->loc : e.loc;
        if (names.empty() && !property && !properties)
        {
            if (e.kind == "PropertyAction")
            {
                d_.error(e.loc, "a PropertyAction in a positioner's transition names what it sets, "
                                "as in property: \\"opacity\\"");
                return;
            }
            if (e.kind == "RotationAnimation")
                names.push_back("rotation");
            else
            {
                names.push_back("x");
                names.push_back("y");
            }
        }
        static const char* const kWhich[] = { "x", "y", "opacity", "scale", "rotation" };
        for (const std::string& n : names)
        {
            int w = -1;
            for (int i = 0; i < 5; ++i)
                if (n == kWhich[i])
                    w = i;
            if (w < 0)
            {
                d_.error(at, "a positioner's transition moves an item's x, y, opacity, scale and "
                             "rotation, not '" + n + "'");
                continue;
            }
            Element::AnimRef r;
            r.loc  = at;
            r.name = n;
            r.type = 'r';
            r.view = w;
            e.anim_props.push_back(r);
            top.view_moves |= 1u << w;
        }
        if (e.kind == "PropertyAnimation")
        {
            e.spelled = "PropertyAnimation";
            e.kind    = "NumberAnimation";
        }
        if (e.kind == "PropertyAction" && !value)
            d_.error(e.loc, "a PropertyAction needs a value, as in value: 0");
    }""")

# ---- animation_targets: the positioner's case first --------------------------------------
edit(S, """            // In a Transition: what it names is matched against what the states
            // change once that is known. Only a target, a property and a `to`
            // (or a PropertyAction's value) make it move what it names itself.
            {
                Element* top = e;""", """            // In a positioner's transition: one of the item's five.
            {
                Element* top = e;
                while (top->parent && top->parent->attached_as == "animation")
                    top = top->parent;
                if (top->kind == "Transition" && top->view_role)
                {
                    if (top != e)
                        e->view_top = top;
                    if (!e->on_prop.empty())
                        d_.error(e->on_loc, "an animation in a positioner's transition moves the item "
                                            "being placed; it is not written `on` a property");
                    if (moves)
                        view_targets(*e, *top, target, targets, property, properties, value);
                    continue;
                }
            }

            // In a Transition: what it names is matched against what the states
            // change once that is known. Only a target, a property and a `to`
            // (or a PropertyAction's value) make it move what it names itself.
            {
                Element* top = e;""")

# ---- ViewTransition.* -------------------------------------------------------------------
edit(S, """        // A value's member -- a struct's field, a list's length -- when the base
        // is not a plain name, or names a local or a parameter.
        if (base.kind != ExprKind::Ident || is_local_or_param(env, base.text))
            return value_member(e, env);""", """        // ViewTransition.index and the rest, inside a positioner's transition.
        if (base.kind == ExprKind::Ident && base.text == "ViewTransition" &&
            !is_local_or_param(env, base.text) && !(env.info && find_id(*env.info, "ViewTransition")))
            return view_transition(e, env);

        // A value's member -- a struct's field, a list's length -- when the base
        // is not a plain name, or names a local or a parameter.
        if (base.kind != ExprKind::Ident || is_local_or_param(env, base.text))
            return value_member(e, env);""")

edit(S, """    Type member(Expr& e, Env& env)
    {""", """    // ViewTransition.*: what a positioner's transition knows about the item it
    // is being played for. Read in its animations' properties, which are then
    // set for each item rather than kept in a slot.
    Type view_transition(Expr& e, Env& env)
    {
        const Element* const at = env.elem;
        if (!at || !(at->view_role || at->view_top) || !env.slot)
        {
            d_.error(e.loc, "ViewTransition." + e.text + " is read in the properties of the "
                            "animations in a positioner's add, move or populate transition");
            return e.type = Type::Unknown;
        }
        e.ref = Ref::ViewTransition;
        if (e.text == "index")
        {
            e.ref_what = 'i';
            e.type     = Type::Int;
        }
        else if (e.text == "destination")
        {
            e.ref_what = 'd';
            e.type     = struct_named("point");
        }
        else if (e.text == "targetIndexes")
        {
            e.ref_what = 't';
            e.type     = Type::list_of(Type::Int);
        }
        else if (e.text == "item" || e.text == "targetItems")
        {
            d_.error(e.loc, "ViewTransition." + e.text + " is an item, which a value in DIL cannot "
                            "hold; ViewTransition.index and targetIndexes say which");
            return e.type = Type::Unknown;
        }
        else
        {
            d_.error(e.loc, "ViewTransition has index, destination and targetIndexes, not '" +
                            e.text + "'");
            return e.type = Type::Unknown;
        }
        env.view_read = true;
        return e.type;
    }

    Type member(Expr& e, Env& env)
    {""")

edit(S, """        const Type want = spec_type(*spec);
        const Type got  = check(v, env, want);
        require_assignable(got, want, v.loc, "'" + a.name + "'");
        reject_percent(v);
""", """        const Type want = spec_type(*spec);
        const Type got  = check(v, env, want);
        require_assignable(got, want, v.loc, "'" + a.name + "'");
        reject_percent(v);

        // Read for each item a positioner's transition is played for.
        if (env.view_read)
        {
            a.slot     = -1;
            a.per_item = true;
            if (spec->sink != Sink::Field)
                d_.error(a.loc, "'" + a.name + "' is not a value the transition keeps, so it cannot "
                                "read ViewTransition");
            return;
        }
""")

# ---- the positioner's motion slot ---------------------------------------------------------
edit(S, """            s.is_scroll = true;
            s.elem      = e;
            scroll_slot_[e] = s.index;
            info.slots.push_back(std::move(s));
        }
""", """            s.is_scroll = true;
            s.elem      = e;
            scroll_slot_[e] = s.index;
            info.slots.push_back(std::move(s));
        }

        // A positioner with add, move or populate transitions: where its
        // children are shown changes in every frame one of them is on its way.
        for (Element* e : info.elements)
        {
            bool any = false;
            for (const ElementPtr& ch : e->children)
                any = any || ch->view_role;
            if (!any || e->owning_repeat)
                continue;
            Slot s;
            s.index     = (int)info.slots.size();
            s.is_motion = true;
            s.geometry  = true;
            s.elem      = e;
            e->motion_slot = s.index;
            info.slots.push_back(std::move(s));
        }
""")

edit(S, """                else if (parent_kind(*p) == "Row" || parent_kind(*p) == "Column")
                {
                    const bool horiz = parent_kind(*p) == "Row";""", """                else if (parent_kind(*p) == "Row" || parent_kind(*p) == "Column")
                {
                    // Sliding into place: moved in every frame the positioner's
                    // transitions run.
                    g.slot(N(RX), p->motion_slot);
                    g.slot(N(RY), p->motion_slot);

                    const bool horiz = parent_kind(*p) == "Row";""")

edit(S, """                else if (parent_kind(*p) == "Flow" || parent_kind(*p) == "Grid")
                {
                    const bool flow = parent_kind(*p) == "Flow";""", """                else if (parent_kind(*p) == "Flow" || parent_kind(*p) == "Grid")
                {
                    g.slot(N(RX), p->motion_slot);
                    g.slot(N(RY), p->motion_slot);

                    const bool flow = parent_kind(*p) == "Flow";""")

edit(S, """        if (s.parent_ov >= 0) return "the states' parent of " + element_name(*s.elem);
        if (s.prop)      return s.prop->name;
        if (s.assign)    return element_name(*s.elem) + "." + s.assign->name;
        return "<slot>";""", """        if (s.parent_ov >= 0) return "the states' parent of " + element_name(*s.elem);
        if (s.is_motion) return "the transitions of " + element_name(*s.elem);
        if (s.prop)      return s.prop->name;
        if (s.assign)    return element_name(*s.elem) + "." + s.assign->name;
        return "<slot>";""")

# ---- x and y after the parent -----------------------------------------------------------------
edit(S, """            Slot s;
            s.index     = (int)info.slots.size();
            s.parent_ov = (int)k;
            s.elem      = po.elem;
            s.geometry  = true;
            s.deps.push_back(m.prop->slot);
            po.slot = s.index;
            info.slots.push_back(std::move(s));""", """            Slot s;
            s.index     = (int)info.slots.size();
            s.parent_ov = (int)k;
            s.elem      = po.elem;
            s.geometry  = true;
            s.deps.push_back(m.prop->slot);
            po.slot = s.index;

            // An x or a y the states give it is worked out once it has moved, so
            // a follower moving it is already in the new parent's terms.
            for (const StateOverride& o : info.overrides)
                if (o.elem == po.elem && o.spec && !o.inst && o.slot >= 0 &&
                    (std::string(o.spec->name) == "x" || std::string(o.spec->name) == "y"))
                    info.slots[(size_t)o.slot].deps.push_back(s.index);
            info.slots.push_back(std::move(s));""")

# ---- AnchorAnimation and ParentAnimation: what they take ----------------------------------------
edit(S, """        // Every property a transition moves goes through a follower.
        for (size_t ti = 0; ti < info.trans.size(); ++ti)""", """        // AnchorAnimation and ParentAnimation: the items they take.
        for (Element* e : info.elements)
        {
            if (e->pseudo || !e->in_transition ||
                (e->kind != "AnchorAnimation" && e->kind != "ParentAnimation"))
                continue;
            Element* top = e;
            while (top->kind != "Transition")
                top = top->parent;
            int ti = -1;
            for (size_t k = 0; k < info.trans.size(); ++k)
                if (info.trans[k].elem == top)
                    ti = (int)k;
            if (ti < 0)
                continue;
            const int           mi = info.trans[(size_t)ti].machine;
            const StateMachine& m  = info.machines[(size_t)mi];
            int li = 0;
            while (li < (int)m.trans.size() && m.trans[(size_t)li] != ti)
                ++li;
            if (e->kind == "AnchorAnimation")
                anchor_animation(c, info, *e, mi);
            else
                parent_animation(c, info, *e, mi, li);
        }

        // Every property a transition moves goes through a follower.
        for (size_t ti = 0; ti < info.trans.size(); ++ti)""")

edit(S, """    void script_action(Info& info, Element& e, const Assignment& sn, int ti)
    {""", """    void anchor_animation(Component& c, Info& info, Element& e, int mi)
    {
        std::vector<Element*> moved;
        for (const AnchorOverride& ao : info.anchor_ovs)
            if (ao.machine == mi)
                moved.push_back(ao.elem);

        const Assignment* const targets = find_assignment(e, "targets");
        if (targets && targets->value)
        {
            std::vector<Element*> named;
            anim_objects(c, info, e, *targets->value, named);
            for (Element* x : named)
            {
                if (std::find(moved.begin(), moved.end(), x) == moved.end())
                    d_.error(targets->value->loc, "'" + element_name(*x) + "' has no AnchorChanges in "
                                                  "these states, so there is nothing to move on it");
                else if (std::find(e.anim_items.begin(), e.anim_items.end(), x) == e.anim_items.end())
                    e.anim_items.push_back(x);
            }
            return;
        }
        e.anim_items = moved;
        if (moved.empty())
            d_.warn(e.loc, "this AnchorAnimation moves nothing: no state here has an AnchorChanges");
    }

    void parent_animation(Component& c, Info& info, Element& e, int mi, int li)
    {
        std::vector<Element*> moved;
        for (const ParentOverride& po : info.parent_ovs)
            if (po.machine == mi)
                moved.push_back(po.elem);

        Element* via = nullptr;
        Loc      via_at = e.loc;
        bool     named  = false;
        for (const Assignment& a : e.props)
        {
            if (!a.value)
                continue;
            if (a.name == "newParent")
            {
                d_.error(a.loc, "'newParent' is for a ParentAnimation run on its own; in a Transition "
                                "the ParentChange says where the item goes");
                continue;
            }
            if (a.name != "target" && a.name != "via")
                continue;
            std::vector<Element*> objs;
            anim_objects(c, info, e, *a.value, objs);
            if (objs.size() != 1)
            {
                if (!objs.empty())
                    d_.error(a.value->loc, "'" + a.name + "' is one element");
                continue;
            }
            if (a.name == "via")
            {
                via    = objs[0];
                via_at = a.value->loc;
                continue;
            }
            named = true;
            if (std::find(moved.begin(), moved.end(), objs[0]) == moved.end())
                d_.error(a.value->loc, "'" + element_name(*objs[0]) + "' has no ParentChange in these "
                                       "states, so there is nothing to move");
            else
                e.anim_items.push_back(objs[0]);
        }
        if (!named)
            e.anim_items = moved;
        if (!named && moved.empty())
            d_.warn(e.loc, "this ParentAnimation moves nothing: no state here has a ParentChange");

        if (!via)
            return;
        if (via->pseudo || via->is_handler || !via->attached_as.empty() || via->instance_of ||
            !is_free(kind_of(*via)) || via->owning_repeat || holds_repeat(*via))
        {
            d_.error(via_at, "'via' is an Item, a Rectangle, a MouseArea or a Flickable, which holds "
                             "the item on its way; '" + element_name(*via) + "' is a " +
                             written_kind(*via));
            return;
        }
        for (const Element* it : e.anim_items)
            for (const Element* up = via; up; up = up->parent)
                if (up == it)
                {
                    d_.error(via_at, "'" + element_name(*via) + "' is inside '" + element_name(*it) +
                                     "', which cannot hold itself");
                    return;
                }
        e.via = via;
        for (ParentOverride& po : info.parent_ovs)
        {
            if (po.machine != mi ||
                std::find(e.anim_items.begin(), e.anim_items.end(), po.elem) == e.anim_items.end())
                continue;
            po.routes.push_back({ li, &e });
            Element* const t = po.elem;
            if (via != t->parent &&
                std::find(t->alt_parents.begin(), t->alt_parents.end(), via) == t->alt_parents.end())
            {
                t->alt_parents.push_back(via);
                via->alt_children.push_back(t);
            }
        }
    }

    void script_action(Info& info, Element& e, const Assignment& sn, int ti)
    {""")

# ---- nothing to call on, or read from, a positioner's transition ---------------------------------
edit(S, """        if (on.kind == "Transition")
        {
            d_.error(e.loc, "a Transition runs when a state change picks it, not when it is told");
            return e.type = Type::Unknown;
        }""", """        if (on.kind == "Transition" && on.view_role)
        {
            d_.error(e.loc, "a positioner's transition runs when the positioner moves an item, not "
                            "when it is told");
            return e.type = Type::Unknown;
        }
        if (on.kind == "Transition")
        {
            d_.error(e.loc, "a Transition runs when a state change picks it, not when it is told");
            return e.type = Type::Unknown;
        }""")

edit(S, """    bool read_element(Expr& e, Element& el, const std::string& name, Env& env)
    {
        Slot* const s = env.slot;
""", """    bool read_element(Expr& e, Element& el, const std::string& name, Env& env)
    {
        Slot* const s = env.slot;

        if (el.view_role || el.view_top)
        {
            d_.error(e.loc, "'" + element_name(el) + "' is played again for each item its positioner "
                            "moves, so there is nothing in it to read");
            e.type = Type::Unknown;
            return true;
        }
""")

edit(S, """        const Element::AnimRef& r = e.anim_props[0];
        Type want = Type::Unknown;
        if (r.prop)
            want = r.prop->type;""", """        const Element::AnimRef& r = e.anim_props[0];
        Type want = Type::Unknown;
        if (r.view >= 0)
            want = Type::Real;
        else if (r.prop)
            want = r.prop->type;""")
