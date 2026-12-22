#!/usr/bin/env python3
"""v8 stage 2, emitter: Behavior trees, springs and smoothing, and animate's
new options.

  - A property a Behavior moves through a tree is a dil::AnimTreeReal, Size or
    Color; its spec is AnimSpec::follow(), or, when the Behavior has `enabled`,
    a function that returns a jump while it is off.
  - The animations in the tree that name no target write into that follower.
  - AnimSpec carries the whole curve, the delay, the iteration count and the
    direction; bezier points live in a function-local static array.
  - A Behavior rewritten as `animate` emits nothing of its own.
"""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patch import edit

E = "dil/compiler/dil_emit.cpp"

edit(E, '''bool anim_top(const Element& e)
{
    return is_anim_elem(e) && !(e.parent && is_anim_elem(*e.parent));
}''', '''bool anim_top(const Element& e)
{
    return is_anim_elem(e) && !e.pseudo &&
           !(e.parent && (is_anim_elem(*e.parent) || e.parent->attached_as == "behavior"));
}''')

edit(E, '''        if (is_anim_elem(*e) && !e->owning_repeat)
            return true;
    return false;
}''', '''        if (is_anim_elem(*e) && !e->owning_repeat && !e->pseudo)
            return true;
    return false;
}''')

# declarations: no trampolines for a pseudo animation, or for a Behavior's follower
edit(E, '''        // What each animation element writes and reads, as floats.
        for (const Element* e : info.elements)
        {
            if (!is_anim_elem(*e) || e->owning_repeat)
                continue;
            if (e->kind == "PropertyAction")
                o << "    static void dil_act" << e->index << "_(void* self_);\\n";
            else
                for (size_t i = 0; i < e->anim_props.size(); ++i)
                    o << "    static void dil_aw" << anim_id(*e, i) << "(void* self_, const float* v_);\\n"
                         "    static void dil_ar" << anim_id(*e, i) << "(void* self_, float* v_);\\n";
        }''', '''        // What each animation element writes and reads, as floats.
        for (const Element* e : info.elements)
        {
            if (!is_anim_elem(*e) || e->owning_repeat || e->pseudo)
                continue;
            if (e->kind == "PropertyAction")
                o << "    static void dil_act" << e->index << "_(void* self_);\\n";
            else
                for (size_t i = 0; i < e->anim_props.size(); ++i)
                    if (!e->anim_props[i].behavior)
                        o << "    static void dil_aw" << anim_id(*e, i) << "(void* self_, const float* v_);\\n"
                             "    static void dil_ar" << anim_id(*e, i) << "(void* self_, float* v_);\\n";
        }''')

edit(E, '''        for (const Element* e : info.elements)
        {
            if (!is_anim_elem(*e) || e->owning_repeat)
                continue;
            for (size_t i = 0; i < e->anim_props.size(); ++i)
            {
                const Element::AnimRef& r = e->anim_props[i];
                if (r.inst)
                    continue;   // its setter does this inside the instance''', '''        for (const Element* e : info.elements)
        {
            if (!is_anim_elem(*e) || e->owning_repeat || e->pseudo)
                continue;
            for (size_t i = 0; i < e->anim_props.size(); ++i)
            {
                const Element::AnimRef& r = e->anim_props[i];
                if (r.inst || r.behavior)
                    continue;   // its setter, or the component's step, does this''')

# constructor: a rewritten Behavior and its animation emit nothing
edit(E, '''            if (e->pseudo && e->kind == "Binding")
                continue;   // its own slot does the writing
            element_defaults(o, *e);
            anchor_wiring(o, *e, nullptr);''', '''            if (e->pseudo && e->kind == "Binding")
                continue;   // its own slot does the writing
            if (e->pseudo && (is_anim_elem(*e) || e->attached_as == "behavior"))
                continue;   // a Behavior that became an `animate`
            element_defaults(o, *e);
            anchor_wiring(o, *e, nullptr);''')

edit(E, '''            if (is_anim_elem(*e))
                animation_wiring(o, info, *e);
        }''', '''            if (is_anim_elem(*e) || e->attached_as == "behavior")
                animation_wiring(o, info, *e);
        }''')

edit(E, '''        if (a.spec->sink == Sink::RotDirEnum)
        {''', '''        if (a.spec->sink == Sink::ReversingEnum)
        {
            o << "    " << e.var << ".reversing = dil::SmoothedAnimation::Reversing::" << a.literal
              << ";\\n";
            return;
        }
        if (a.spec->sink == Sink::RotDirEnum)
        {''')

# ---- types and specs ----------------------------------------------------------------

edit(E, '''    static const char* anim_type(const AnimInfo& a)
    {
        if (a.prop)
            return a.prop->type.kind == TypeKind::Color ? "dil::AnimColor" : "dil::AnimReal";
        if (a.spec->sink == Sink::Size)
            return "dil::AnimSize";
        return a.spec->type == TypeKind::Color ? "dil::AnimColor" : "dil::AnimReal";
    }''', '''    static const char* anim_type(const AnimInfo& a)
    {
        const bool tree = a.behavior != nullptr;
        if (a.prop)
            return a.prop->type.kind == TypeKind::Color ? (tree ? "dil::AnimTreeColor" : "dil::AnimColor")
                                                        : (tree ? "dil::AnimTreeReal" : "dil::AnimReal");
        if (a.spec->sink == Sink::Size)
            return tree ? "dil::AnimTreeSize" : "dil::AnimSize";
        return a.spec->type == TypeKind::Color ? (tree ? "dil::AnimTreeColor" : "dil::AnimColor")
                                               : (tree ? "dil::AnimTreeReal" : "dil::AnimReal");
    }

    // How many floats a Behavior's follower is: what its tree's animations move.
    static int anim_channels(const AnimInfo& a)
    {
        const std::string t = anim_type(a);
        return t.find("Color") != std::string::npos ? 4 : t.find("Size") != std::string::npos ? 2 : 1;
    }

    // A Behavior with `enabled` decides at run time whether a change moves.
    static bool behavior_switch(const AnimInfo& a)
    {
        if (!a.behavior)
            return false;
        for (const Assignment& x : a.behavior->props)
            if (x.name == "enabled" && x.value)
                return true;
        return false;
    }

    // Whether how a change moves is decided when it happens: a state change's
    // transition, or a Behavior that can be switched off.
    static bool spec_is_dynamic(const AnimInfo& a)
    {
        return !a.ins.empty() || !a.outs.empty() || behavior_switch(a);
    }''')

edit(E, '''    static const char* easing_cxx(Easing e)
    {
        switch (e)
        {
        case Easing::EaseIn:    return "dil::Easing::EaseIn";
        case Easing::EaseOut:   return "dil::Easing::EaseOut";
        case Easing::EaseInOut: return "dil::Easing::EaseInOut";
        default:                return "dil::Easing::Linear";
        }
    }

    // No declaration is a jump: a property animated only by transitions moves
    // at once whenever it changes for any other reason.
    static std::string spec_cxx(const AnimateDecl* d)
    {
        if (!d)
            return "dil::AnimSpec{}";
        return "dil::AnimSpec{ " + cxx_float(d->ms) + ", " + easing_cxx(d->easing) + " }";
    }

    // How a write to this property moves. With transitions naming it, that is
    // decided when it happens; otherwise it is a constant.
    static std::string spec_of(const AnimInfo& a, int index, const std::string& out)
    {
        if (a.ins.empty() && a.outs.empty())
            return spec_cxx(a.own);
        return out + "dil_spec" + std::to_string(index) + "_()";
    }''', '''    // No declaration is a jump: a property animated only by transitions moves
    // at once whenever it changes for any other reason. The curve is a plain
    // enumerator unless it has shaping numbers or points; points live in a
    // function-local static array, so the spec stays one expression.
    static std::string spec_cxx(const AnimateDecl* d)
    {
        if (!d)
            return "dil::AnimSpec{}";
        std::string curve = "dil::Easing::" + d->easing;
        const bool shaped = !d->points.empty() || d->amplitude != 1.0 || d->period != 0.3 ||
                            d->overshoot != 1.70158;
        if (shaped)
        {
            std::string pts = "nullptr";
            if (!d->points.empty())
            {
                pts = "[]() -> const float* { static const float k_[] = {";
                for (size_t i = 0; i < d->points.size(); ++i)
                    pts += (i ? ", " : " ") + cxx_float(d->points[i]);
                pts += " }; return k_; }()";
            }
            curve = "dil::EasingCurve(" + curve + ", " + cxx_float(d->amplitude) + ", " +
                    cxx_float(d->period) + ", " + cxx_float(d->overshoot) + ", " + pts + ", " +
                    std::to_string(d->points.size()) + ")";
        }
        std::string s = "dil::AnimSpec{ " + cxx_float(d->ms) + ", " + curve;
        if (d->delay != 0.0 || d->iterations != 1 || d->direction != 0)
            s += ", " + cxx_float(d->delay) + ", " + std::to_string(d->iterations) + ", " +
                 std::to_string(d->direction);
        return s + " }";
    }

    // What a change moves along when no state change is deciding: the declared
    // curve, or a Behavior's own tree.
    static std::string own_spec(const AnimInfo& a)
    {
        return a.behavior ? std::string("dil::AnimSpec::follow()") : spec_cxx(a.own);
    }

    // How a write to this property moves. With transitions naming it, or a
    // Behavior that can be off, that is decided when it happens; otherwise it
    // is a constant.
    static std::string spec_of(const AnimInfo& a, int index, const std::string& out)
    {
        if (!spec_is_dynamic(a))
            return own_spec(a);
        return out + "dil_spec" + std::to_string(index) + "_()";
    }''')

edit(E, '''        for (size_t i = 0; i < info.anims.size(); ++i)
            if (!info.anims[i].ins.empty() || !info.anims[i].outs.empty())
                o << "    dil::AnimSpec dil_spec" << i << "_() const;   // "
                  << anim_label(info.anims[i]) << ", during a state change\\n";''', '''        for (size_t i = 0; i < info.anims.size(); ++i)
            if (spec_is_dynamic(info.anims[i]))
                o << "    dil::AnimSpec dil_spec" << i << "_() const;   // "
                  << anim_label(info.anims[i])
                  << (behavior_switch(info.anims[i]) ? ", while its Behavior is enabled\\n"
                                                     : ", during a state change\\n");''')

edit(E, '''        for (size_t i = 0; i < info.anims.size(); ++i)
        {
            const AnimInfo& a = info.anims[i];
            if (a.ins.empty() && a.outs.empty())
                continue;
            o << "\\n// " << anim_label(a) << ": entering a state with an `in` for it, or leaving one\\n"
                 "// with an `out`, uses that animation for the change.\\n"
                 "dil::AnimSpec " << c.name << "::dil_spec" << i << "_() const\\n{\\n"
                 "    if (dil_state_moved_)\\n    {\\n";''', '''        for (size_t i = 0; i < info.anims.size(); ++i)
        {
            const AnimInfo& a = info.anims[i];
            if (!spec_is_dynamic(a))
                continue;
            o << "\\n// " << anim_label(a) << ": "
              << (a.ins.empty() && a.outs.empty()
                      ? "moved by its Behavior while that is enabled, and a jump while not.\\n"
                      : "entering a state with an `in` for it, or leaving one\\n"
                        "// with an `out`, uses that animation for the change.\\n")
              << "dil::AnimSpec " << c.name << "::dil_spec" << i << "_() const\\n{\\n";
            if (behavior_switch(a))
                o << "    if (!" << a.behavior->var << ".enabled)\\n        return dil::AnimSpec{};\\n";
            if (a.ins.empty() && a.outs.empty())
            {
                o << "    return " << own_spec(a) << ";\\n}\\n";
                continue;
            }
            o << "    if (dil_state_moved_)\\n    {\\n";''')

edit(E, '''            o << "    }\\n    return " << spec_cxx(a.own) << ";\\n}\\n";''',
'''            o << "    }\\n    return " << own_spec(a) << ";\\n}\\n";''')

# ---- trampolines, and wiring ------------------------------------------------------------

edit(E, '''    void animation_defs(std::ostringstream& o, const Info& info) const
    {
        const std::string cls = info.comp->name;
        for (const Element* e : info.elements)
        {
            if (!is_anim_elem(*e) || e->owning_repeat)
                continue;''', '''    void animation_defs(std::ostringstream& o, const Info& info) const
    {
        const std::string cls = info.comp->name;
        for (const Element* e : info.elements)
        {
            if (!is_anim_elem(*e) || e->owning_repeat || e->pseudo)
                continue;''')

edit(E, '''            if (e->kind != "NumberAnimation" && e->kind != "ColorAnimation" &&
                e->kind != "RotationAnimation")
                continue;
            for (size_t i = 0; i < e->anim_props.size(); ++i)
            {
                const Element::AnimRef& r = e->anim_props[i];''', '''            if (e->kind != "NumberAnimation" && e->kind != "ColorAnimation" &&
                e->kind != "RotationAnimation" && e->kind != "SpringAnimation" &&
                e->kind != "SmoothedAnimation")
                continue;
            for (size_t i = 0; i < e->anim_props.size(); ++i)
            {
                const Element::AnimRef& r = e->anim_props[i];
                if (r.behavior)
                    continue;   // it writes into the Behavior's follower''')

edit(E, '''    void animation_wiring(std::ostringstream& o, const Info& info, const Element& e) const
    {
        const std::string cls = info.comp->name;
        if (e.parent && is_anim_elem(*e.parent))
            o << "    " << e.parent->var << ".add(&" << e.var << ");\\n";
''', '''    void animation_wiring(std::ostringstream& o, const Info& info, const Element& e) const
    {
        const std::string cls = info.comp->name;

        // A Behavior: its property's follower is driven by the animation inside.
        if (e.attached_as == "behavior")
        {
            for (const AnimInfo& a : info.anims)
                if (a.behavior == &e && !e.children.empty())
                    o << "    " << a.var << ".bind(&" << e.children[0]->var << ");\\n";
            return;
        }

        if (e.parent && is_anim_elem(*e.parent))
            o << "    " << e.parent->var << ".add(&" << e.var << ");\\n";

        // Moving a Behavior's property: into its follower.
        if (!e.anim_props.empty() && e.anim_props[0].behavior)
        {
            const AnimInfo* follow = nullptr;
            for (const AnimInfo& a : info.anims)
                if (a.behavior == e.anim_props[0].behavior)
                    follow = &a;
            if (follow)
                o << "    {\\n        static const dil::AnimProp kProps[] = {\\n"
                     "            { &dil::AnimTree::write_cb, &dil::AnimTree::read_cb, "
                     "&dil::AnimTree::target_cb, " << anim_channels(*follow) << " },\\n"
                     "        };\\n        " << e.var << ".set_props(kProps, 1, &" << follow->var
                  << ");\\n    }\\n";
            const Assignment* from = assignment_of(e, "from");
            const Assignment* to   = assignment_of(e, "to");
            if (from && from->value)
                o << "    " << e.var << ".has_from = true;\\n";
            if (to && to->value)
                o << "    " << e.var << ".has_to = true;\\n";
            return;
        }
''')

edit(E, '''        else if ((e.kind == "NumberAnimation" || e.kind == "ColorAnimation" ||
                  e.kind == "RotationAnimation") && !e.anim_props.empty())''', '''        else if ((e.kind == "NumberAnimation" || e.kind == "ColorAnimation" ||
                  e.kind == "RotationAnimation" || e.kind == "SpringAnimation" ||
                  e.kind == "SmoothedAnimation") && !e.anim_props.empty())''')

# reflection: a Behavior is not an item either
edit(E, '''           at == "shaderEffect" || at == "animation";''', '''           at == "shaderEffect" || at == "animation" || at == "behavior";''')
