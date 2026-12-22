# v2.5 code generation: animation members, the per-frame step, writes through an
# animation, the states' override slots, `state` and `state = name`, transition
# specs, and names for the new slots.
#
# Also fixes a v2.4 bug the repeated-block case exposed: a width:/height: with a
# percentage read the component's properties without `o_->` inside a copy.
import io

ROOT = '.'

def patch(path, pairs):
    p = ROOT + path
    s = io.open(p, encoding='utf-8').read()
    for i, (old, new) in enumerate(pairs):
        assert s.count(old) == 1, '%s: anchor %d found %d times' % (path, i, s.count(old))
        s = s.replace(old, new, 1)
    io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
    print('patched', path)

HELPERS = r'''    //-------------------------------------------------------------------------
    // Animation and states
    //-------------------------------------------------------------------------

    static const AnimInfo* anim_of(const Info& info, const Element* e, const PropSpec* spec)
    {
        if (!e || !spec)
            return nullptr;
        for (const AnimInfo& a : info.anims)
            if (a.elem == e && a.spec && std::string(a.spec->field) == spec->field)
                return &a;
        return nullptr;
    }

    static const AnimInfo* anim_of_prop(const Info& info, const PropDecl* p)
    {
        for (const AnimInfo& a : info.anims)
            if (a.prop && a.prop == p)
                return &a;
        return nullptr;
    }

    static int anim_index(const Info& info, const AnimInfo* a)
    {
        return (int)(a - info.anims.data());
    }

    static const StateOverride* override_of(const Info& info, const Element* e, const PropSpec* spec)
    {
        if (!e || !spec)
            return nullptr;
        for (const StateOverride& o : info.overrides)
            if (o.elem == e && std::string(o.spec->field) == spec->field)
                return &o;
        return nullptr;
    }

    // The slot of a `Binding` over this property, or -1.
    static int binding_slot(const Info& info, const Element* e, const PropSpec* spec)
    {
        for (const Slot& s : info.slots)
            if (s.is_bind && s.elem->bind_elem == e && std::string(s.elem->bind_spec->field) == spec->field)
                return s.index;
        return -1;
    }

    static const char* anim_type(const AnimInfo& a)
    {
        if (a.prop)
            return a.prop->type.kind == TypeKind::Color ? "dil::AnimColor" : "dil::AnimReal";
        if (a.spec->sink == Sink::Size)
            return "dil::AnimSize";
        return a.spec->type == TypeKind::Color ? "dil::AnimColor" : "dil::AnimReal";
    }

    static std::string anim_label(const AnimInfo& a)
    {
        if (a.prop)
            return a.prop->name;
        return (a.elem->id.empty() ? a.elem->kind : a.elem->id) + "." + a.spec->name;
    }

    static const char* easing_cxx(Easing e)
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
    }

    // The slot a moving animation dirties: whichever writes the property.
    static int anim_slot(const Info& info, const AnimInfo& a)
    {
        if (a.prop)
            return a.prop->slot;
        if (a.ov >= 0)
            return info.overrides[(size_t)a.ov].slot;
        const int b = binding_slot(info, a.elem, a.spec);
        if (b >= 0)
            return b;
        for (const Assignment& x : a.elem->props)
            if (x.spec && std::string(x.spec->field) == a.spec->field)
                return x.slot;
        return -1;
    }

    static bool rep_has_anim(const Info& info, const Element* rep)
    {
        for (const AnimInfo& a : info.anims)
            if (a.elem && a.elem->owning_repeat == rep)
                return true;
        for (const Element* e : info.elements)
            if (e->owning_repeat == rep && e->instance_of && e->instance_of->has_anim)
                return true;
        return false;
    }

    // `f = v`, or through the animation `A` when there is one. `v` is in dp
    // when `length`, and scaled once on the way into the field.
    static std::string value_write(const std::string& f, const std::string& A, const std::string& sp,
                                   const std::string& v, bool length)
    {
        const std::string scale = length ? " * c.scale" : "";
        if (A.empty())
            return f + " = " + v + scale + ";";
        return "{ " + A + ".to(" + v + ", " + sp + "); " + f + " = " + A + ".value()" + scale + "; }";
    }

    // A width or a height: fraction and dp offset, moved together.
    static std::string size_write(const std::string& f, const std::string& frame, const std::string& A,
                                  const std::string& sp, const std::string& frac, const std::string& off)
    {
        if (A.empty())
            return "{ " + f + "_mode = dil::SizeMode::Affine; " + f + "_frac = " + frac + "; " + f +
                   "_off = " + off + " * c.scale; }";
        // Coming from `content` or `fill`, it starts from the size layout gave it.
        return "{ if (" + f + "_mode != dil::SizeMode::Affine) { " + A + ".set(0.0f, " + frame +
               " / c.scale); " + f + "_mode = dil::SizeMode::Affine; } " + A + ".to(" + frac + ", " +
               off + ", " + sp + "); " + f + "_frac = " + A + ".frac(); " + f + "_off = " + A +
               ".off() * c.scale; }";
    }

    // One value written into an element's property: a state's, the element's
    // own binding's, or a handler's.
    std::string write_value(const PropSpec* spec, const Element& e, const Expr& v, const AnimInfo* an,
                            const std::string& sp, const Ek& k) const
    {
        const std::string on = k.of(&e);
        const std::string f  = on + e.var + "." + spec->field;
        const std::string A  = an ? on + an->var : std::string();
        if (spec->sink == Sink::Size)
        {
            if (v.ref == Ref::Keyword)
                return f + "_mode = " +
                       (v.text == "content" ? "dil::SizeMode::Content" : "dil::SizeMode::Fill") + ";";
            const std::string frac = has_pct(v) ? "(" + with_pct(v, true, k) + ") - (" +
                                                  with_pct(v, false, k) + ")"
                                                : std::string("0.0f");
            return size_write(f, on + e.var + ".frame." + spec->field, A, sp, frac,
                              "(" + with_pct(v, false, k) + ")");
        }
        if (spec->length)
            return value_write(f, A, sp, "(" + ex(v, k.scaled()) + ")", true);
        return value_write(f, A, sp, ex(v, k.plain()), false);
    }

    // What a property a state changes goes back to when its own binding is not
    // the answer: the value it was built with, or what a handler wrote since.
    std::string rest_write(const Info& info, const StateOverride& ov, const std::string& sp, const Ek& k) const
    {
        const int         i  = (int)(&ov - info.overrides.data());
        const Element&    e  = *ov.elem;
        const std::string on = k.of(&e);
        const std::string f  = on + e.var + "." + ov.spec->field;
        const std::string R  = std::string(k.out()) + "dil_rest" + std::to_string(i) + "_";
        const AnimInfo*   an = ov.anim >= 0 ? &info.anims[(size_t)ov.anim] : nullptr;
        const std::string A  = an ? on + an->var : std::string();
        if (ov.spec->sink == Sink::Size)
            return "if (" + R + "mode_ != dil::SizeMode::Affine) { " + f + "_mode = " + R + "mode_; } else " +
                   size_write(f, on + e.var + ".frame." + ov.spec->field, A, sp, R + "frac_",
                              "(" + R + "off_ / c.scale)");
        if (ov.spec->length)
            return value_write(f, A, sp, "(" + R + " / c.scale)", true);
        return value_write(f, A, sp, R, false);
    }

    // The states' slot for one property: the active state's value, or what the
    // element says itself.
    std::string override_stmt(const Info& info, const Slot& s, const Ek& k) const
    {
        const StateOverride& ov = info.overrides[(size_t)s.state_ov];
        const Element&       e  = *ov.elem;
        const AnimInfo*      an = ov.anim >= 0 ? &info.anims[(size_t)ov.anim] : nullptr;
        const std::string    sp = an ? spec_of(*an, ov.anim, k.out()) : std::string();
        const std::string    en = info.comp->state_enum;

        std::string r = "{ switch (" + std::string(k.out()) + "state_) { ";
        for (const auto& pv : ov.values)
            r += "case " + en + "::" + pv.first->name + ": " +
                 write_value(ov.spec, e, *pv.second->value, an, sp, k) + " break; ";
        r += "default: ";

        const Assignment* own = nullptr;
        for (const Assignment& a : e.props)
            if (a.spec && std::string(a.spec->field) == ov.spec->field)
                own = &a;

        if (ov.rest_bound && own && own->value)
        {
            const std::string bound = write_value(ov.spec, e, *own->value, an, sp, k);
            const Slot&       os    = info.slots[(size_t)ov.own_slot];
            if (os.breakable)
                r += "if (" + std::string(k.out()) + "broken_.test(" + info.comp->name + "_g::" +
                     slot_id(os) + ")) { " + rest_write(info, ov, sp, k) + " } else { " + bound + " }";
            else
                r += bound;
        }
        else
        {
            r += rest_write(info, ov, sp, k);
        }
        r += " break; } }";
        return r;
    }

    // `state`: recomputed like any derived property, and a change remembers
    // where it came from so a transition can tell leaving from entering.
    std::string state_stmt(const Info& info, const Slot& s, const Ek& k) const
    {
        const std::string g = info.comp->name + "_g";
        std::string r = "{ const " + cxx_type(s.prop->type) + " v_ = " + ex(*s.prop->init, k) +
                        "; if (state_ != v_) { ";
        if (info.transitions)
            r += "dil_state_from_ = state_; dil_state_moved_ = true; ";
        r += "state_ = v_;";
        if (changed_handler(info, s.prop))
            r += " changed_.set(" + g + "::" + slot_id(s) + ");";
        r += " } }";
        return r;
    }

    // A handler writing a property a state changes: it lands in what the
    // property goes back to, and the states' slot decides what shows.
    void override_write(std::ostringstream& o, const std::string& in, const Info& info,
                        const StateOverride& ov, const Expr& v, const Ek& k) const
    {
        const int         i     = (int)(&ov - info.overrides.data());
        const std::string R     = std::string(k.out()) + "dil_rest" + std::to_string(i) + "_";
        const Ek          plain = k.plain();
        if (ov.spec->sink == Sink::Size)
        {
            if (v.ref == Ref::Keyword)
            {
                o << in << R << "mode_ = "
                  << (v.text == "content" ? "dil::SizeMode::Content" : "dil::SizeMode::Fill") << ";\n";
            }
            else
            {
                o << in << R << "mode_ = dil::SizeMode::Affine;\n"
                  << in << R << "frac_ = "
                  << (has_pct(v) ? "(" + with_pct(v, true, k) + ") - (" + with_pct(v, false, k) + ")"
                                 : std::string("0.0f")) << ";\n"
                  << in << R << "off_ = (" << with_pct(v, false, k) << ") * c.scale;\n";
            }
        }
        else if (ov.spec->length)
        {
            o << in << R << " = " << length_ex(v, plain) << ";\n";
        }
        else
        {
            o << in << R << " = " << ex(v, plain) << ";\n";
        }

        const std::string g = info.comp->name + "_g";
        if (ov.own_slot >= 0 && info.slots[(size_t)ov.own_slot].breakable)
            o << in << k.out() << "broken_.set(" << g << "::"
              << slot_id(info.slots[(size_t)ov.own_slot]) << ");\n";
        o << in << k.out() << "dirty_.or_mask(" << g << "::kMasks[" << g << "::"
          << slot_id(info.slots[(size_t)ov.slot]) << "]);\n";
    }

    void anim_members(std::ostringstream& o, const Info& info) const
    {
        const Component& c = *info.comp;

        bool any = false;
        for (const AnimInfo& a : info.anims)
        {
            if (a.elem && a.elem->owning_repeat)
                continue;
            if (!any)
                o << "\n    // animations: each animated property, on its way to where it was last told\n";
            any = true;
            o << "    " << anim_type(a) << " " << a.var << ";\n";
        }
        for (size_t i = 0; i < info.anims.size(); ++i)
            if (!info.anims[i].ins.empty() || !info.anims[i].outs.empty())
                o << "    dil::AnimSpec dil_spec" << i << "_() const;   // "
                  << anim_label(info.anims[i]) << ", during a state change\n";

        if (!info.overrides.empty())
            o << "\n    // what each property a state changes goes back to\n";
        for (size_t i = 0; i < info.overrides.size(); ++i)
        {
            const StateOverride& ov = info.overrides[i];
            if (ov.spec->sink == Sink::Size)
                o << "    dil::SizeMode dil_rest" << i << "_mode_ = dil::SizeMode::Fill;\n"
                     "    float         dil_rest" << i << "_frac_ = 0.0f;\n"
                     "    float         dil_rest" << i << "_off_  = 0.0f;\n";
            else
                o << "    " << cxx_type(Type(ov.spec->type)) << " dil_rest" << i << "_"
                  << default_init(Type(ov.spec->type)) << ";\n";
        }

        if (info.state_prop)
        {
            o << "    " << c.state_enum << " dil_state_set_ = " << c.state_enum
              << "::base;   // what a handler last assigned\n";
            if (info.transitions)
                o << "    " << c.state_enum << " dil_state_from_ = " << c.state_enum << "::base;\n"
                     "    bool dil_state_moved_ = false;   // `state` changed this frame: transitions apply\n";
        }
    }

    // Where each animation starts. One whose property a binding, a Binding or
    // a state writes starts at that first value, which to() takes as a jump;
    // every other starts where its property is, so the first change after
    // construction animates.
    void anim_seeds(std::ostringstream& o, const Info& info, const Element* rep) const
    {
        for (const AnimInfo& a : info.anims)
        {
            if (a.prop)
            {
                if (rep || info.slots[(size_t)a.prop->slot].derived)
                    continue;
                o << "    " << a.var << ".set(" << a.prop->name << "_);\n";
                continue;
            }
            if (a.elem->owning_repeat != rep || a.ov >= 0 || binding_slot(info, a.elem, a.spec) >= 0)
                continue;
            bool bound = false;
            for (const Assignment& x : a.elem->props)
                if (x.spec && std::string(x.spec->field) == a.spec->field && x.value && x.slot >= 0 &&
                    !info.slots[(size_t)x.slot].source)
                    bound = true;
            if (bound)
                continue;
            const std::string f = a.elem->var + "." + a.spec->field;
            if (a.spec->sink == Sink::Size)
                o << "    " << a.var << ".set(" << f << "_frac, " << f << "_off);\n";
            else
                o << "    " << a.var << ".set(" << f << ");\n";
        }
    }

    void rest_captures(std::ostringstream& o, const Info& info) const
    {
        for (size_t i = 0; i < info.overrides.size(); ++i)
        {
            const StateOverride& ov = info.overrides[i];
            const std::string    f  = ov.elem->var + "." + ov.spec->field;
            if (ov.spec->sink == Sink::Size)
                o << "    dil_rest" << i << "_mode_ = " << f << "_mode;\n"
                     "    dil_rest" << i << "_frac_ = " << f << "_frac;\n"
                     "    dil_rest" << i << "_off_  = " << f << "_off;\n";
            else
                o << "    dil_rest" << i << "_ = " << f << ";\n";
        }
    }

    // Advances what this component, or one copy of a repeated block, is
    // animating: writes where each got to and dirties what reads it.
    void step_def(std::ostringstream& o, const Info& info, const std::string& cls, const Element* rep,
                  const std::vector<const Element*>& nested) const
    {
        const std::string g = info.comp->name + "_g";
        o << "\nbool " << cls << "::dil_step_anims_(const dil::Ctx& c)\n{\n"
             "    bool moved_ = false;\n";
        if (!rep && info.transitions)
            o << "    dil_state_moved_ = false;   // a transition belongs to the frame its state changed in\n";

        for (const AnimInfo& a : info.anims)
        {
            if (a.prop ? rep != nullptr : a.elem->owning_repeat != rep)
                continue;
            o << "    if (" << a.var << ".step(c.dt))   // " << anim_label(a) << "\n    {\n";
            if (a.prop)
            {
                o << "        " << a.prop->name << "_ = " << a.var << ".value();\n";
            }
            else
            {
                const std::string f = a.elem->var + "." + a.spec->field;
                if (a.spec->sink == Sink::Size)
                    o << "        " << f << "_frac = " << a.var << ".frac();\n"
                         "        " << f << "_off  = " << a.var << ".off() * c.scale;\n";
                else if (a.spec->length)
                    o << "        " << f << " = " << a.var << ".value() * c.scale;\n";
                else
                    o << "        " << f << " = " << a.var << ".value();\n";
            }
            const int slot = anim_slot(info, a);
            if (slot >= 0)
            {
                const Slot& s = info.slots[(size_t)slot];
                o << "        dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
                if (a.prop && changed_handler(info, a.prop))
                    o << "        changed_.set(" << g << "::" << slot_id(s) << ");\n";
            }
            else if (a.spec && a.spec->geometry)
            {
                o << "        layout_dirty_ = true;\n";
            }
            o << "        moved_ = true;\n    }\n";
        }

        if (!rep)
            for (const Element* r : info.repeats)
                if (rep_has_anim(info, r))
                    o << "    for (auto& r_ : rep" << r->repeat_index << "_)\n"
                         "        if (r_->dil_step_anims_(c))\n            moved_ = true;\n";
        for (const Element* e : nested)
        {
            if (!rep && e->owning_repeat)
                continue;
            if (e->instance_of && e->instance_of->has_anim)
                o << "    if (" << e->var << ".dil_step_anims_(c))\n        moved_ = true;\n";
        }
        o << "    return moved_;\n}\n";
    }

    void spec_defs(std::ostringstream& o, const Info& info) const
    {
        const Component&  c  = *info.comp;
        const std::string en = c.state_enum;
        for (size_t i = 0; i < info.anims.size(); ++i)
        {
            const AnimInfo& a = info.anims[i];
            if (a.ins.empty() && a.outs.empty())
                continue;
            o << "\n// " << anim_label(a) << ": entering a state with an `in` for it, or leaving one\n"
                 "// with an `out`, uses that animation for the change.\n"
                 "dil::AnimSpec " << c.name << "::dil_spec" << i << "_() const\n{\n"
                 "    if (dil_state_moved_)\n    {\n";
            if (!a.ins.empty())
            {
                o << "        switch (state_)\n        {\n";
                for (const auto& pa : a.ins)
                    o << "        case " << en << "::" << pa.first->name << ": return "
                      << spec_cxx(pa.second) << ";\n";
                o << "        default: break;\n        }\n";
            }
            if (!a.outs.empty())
            {
                o << "        switch (dil_state_from_)\n        {\n";
                for (const auto& pa : a.outs)
                    o << "        case " << en << "::" << pa.first->name << ": return "
                      << spec_cxx(pa.second) << ";\n";
                o << "        default: break;\n        }\n";
            }
            o << "    }\n    return " << spec_cxx(a.own) << ";\n}\n";
        }
    }

    static std::string states_label(const Info& info, const Slot& s)
    {
        const StateOverride& ov = info.overrides[(size_t)s.state_ov];
        return (ov.elem->id.empty() ? ov.elem->kind : ov.elem->id) + "." + ov.spec->name + " (states)";
    }

    // A C++ identifier, so the dots of a grouped or attached name'''

E = 'dil/compiler/dil_emit.cpp'
patch(E, [
# ---- includes --------------------------------------------------------------
(r'''        o << "#include \"dil/runtime/dil.h\"\n";
''',
r'''        o << "#include \"dil/runtime/dil.h\"\n";

        // Only a file whose components animate pulls in the animation runtime.
        bool any_anim = false;
        for (const Info* info : own_infos_)
            any_anim = any_anim || info->comp->has_anim;
        if (any_anim)
            o << "#include \"dil/runtime/dil_anim.h\"\n";
'''),

# ---- declarations ----------------------------------------------------------
(r'''             "    const char* type_name() const override { return " << cxx_string(c.name) << "; }\n";
''',
r'''             "    const char* type_name() const override { return " << cxx_string(c.name) << "; }\n";
        if (c.has_anim)
            o << "\n    // Advances every animation this component, and anything inside it,\n"
                 "    // is running. First thing in a frame, so what moved is recomputed in it.\n"
                 "    bool dil_step_anims_(const dil::Ctx& c);\n";
'''),
(r'''        for (const PropDecl& p : c.props)
            if (!p.is_alias)
                o << "    " << cxx_type(p.type) << " " << p.name << "_" << default_init(p.type) << ";\n";

        repeat_classes(o, info);''',
r'''        for (const PropDecl& p : c.props)
            if (!p.is_alias)
                o << "    " << cxx_type(p.type) << " " << p.name << "_" << default_init(p.type) << ";\n";

        anim_members(o, info);

        repeat_classes(o, info);'''),
(r'''            for (const Element* e : info.elements)
                if (e->owning_repeat == rep)
                    o << "        " << element_type(*e) << " " << e->var << ";\n";
''',
r'''            for (const Element* e : info.elements)
                if (e->owning_repeat == rep)
                    o << "        " << element_type(*e) << " " << e->var << ";\n";

            if (rep_has_anim(info, rep))
                o << "        bool dil_step_anims_(const dil::Ctx& c);\n";
            for (const AnimInfo& a : info.anims)
                if (a.elem && a.elem->owning_repeat == rep)
                    o << "        " << anim_type(a) << " " << a.var << ";\n";
'''),

# ---- constructors ----------------------------------------------------------
(r'''            o << "\n    dirty_.set_all();   // a new copy has computed nothing yet\n}\n";''',
r'''            anim_seeds(o, info, rep);
            o << "\n    dirty_.set_all();   // a new copy has computed nothing yet\n}\n";'''),
(r'''        // Every binding is computed in the first frame anyway, so the globals
        // start level with whatever they hold now.''',
r'''        anim_seeds(o, info, nullptr);
        rest_captures(o, info);

        // Every binding is computed in the first frame anyway, so the globals
        // start level with whatever they hold now.'''),

# ---- the step, per copy and per component ---------------------------------
(r'''            o << "    return moved_;\n}\n";

            // ---- this copy's share of the recompute ----''',
r'''            o << "    return moved_;\n}\n";

            if (rep_has_anim(info, rep))
                step_def(o, info, cls, rep, nested);

            // ---- this copy's share of the recompute ----'''),
(r'''        o << "    return moved_;\n}\n";

        // ---- update / layout ------------------------------------------------''',
r'''        o << "    return moved_;\n}\n";

        if (c.has_anim)
            step_def(o, info, c.name, nullptr, instances);
        spec_defs(o, info);

        // ---- update / layout ------------------------------------------------'''),
(r'''             "        dirty_.or_mask(" << g << "::kMasks[" << g << "::S_bounds]);\n"
             "    }\n\n"
             "    // Taps are dispatched before the recompute, against last frame's\n"''',
r'''             "        dirty_.or_mask(" << g << "::kMasks[" << g << "::S_bounds]);\n"
             "    }\n\n";
        if (c.has_anim)
            o << "    // Animations first: whatever they moved is recomputed below, in this frame.\n"
                 "    dil_step_anims_(c);\n\n";
        o << "    // Taps are dispatched before the recompute, against last frame's\n"'''),

# ---- slot statements -------------------------------------------------------
(r'''        if (s.is_scale || s.is_bounds || s.is_scroll || s.source || s.is_global || s.is_index)''',
r'''        if (s.is_scale || s.is_bounds || s.is_scroll || s.source || s.is_global || s.is_index ||
            s.is_state_set)'''),
(r'''            auto write = [&](const Expr& src) {
                return b.bind_spec->length ? f + " = " + length_ex(src, member) + ";"
                                           : f + " = " + ex(src, member) + ";";
            };''',
r'''            const AnimInfo* an = anim_of(info, &on, b.bind_spec);
            auto write = [&](const Expr& src) -> std::string {
                if (an)
                    return value_write(f, member.of(&on) + an->var,
                                       spec_of(*an, anim_index(info, an), member.out()),
                                       b.bind_spec->length ? "(" + ex(src, member.scaled()) + ")"
                                                           : ex(src, member),
                                       b.bind_spec->length);
                return b.bind_spec->length ? f + " = " + length_ex(src, member) + ";"
                                           : f + " = " + ex(src, member) + ";";
            };'''),
(r'''            return "{ if (" + ex(*when->value, member) + ") { " + write(*val->value) +
                   " } else { " + write(*rest->value) + " } }";
        }
''',
r'''            return "{ if (" + ex(*when->value, member) + ") { " + write(*val->value) +
                   " } else { " + write(*rest->value) + " } }";
        }

        if (s.state_ov >= 0)
            return override_stmt(info, s, member);
'''),
(r'''        if (s.is_prop)
        {
            if (!s.derived || !s.prop->init)
                return std::string();
''',
r'''        if (s.is_prop)
        {
            if (!s.derived || !s.prop->init)
                return std::string();

            if (s.prop->is_state)
                return state_stmt(info, s, member);

            // Animated: heads for the new value, and the storage holds where it
            // has got to, which is what everything reading it sees.
            if (const AnimInfo* an = anim_of_prop(info, s.prop))
            {
                const std::string sp = spec_of(*an, anim_index(info, an), "");
                const std::string to = an->var + ".to(" + ex(*s.prop->init, member) + ", " + sp + "); ";
                if (changed_handler(info, s.prop))
                    return "{ " + to + "const " + cxx_type(s.prop->type) + " v_ = " + an->var +
                           ".value(); if (" + s.prop->name + "_ != v_) { " + s.prop->name +
                           "_ = v_; changed_.set(" + info.comp->name + "_g::" + slot_id(s) + "); } }";
                return "{ " + to + s.prop->name + "_ = " + an->var + ".value(); }";
            }
'''),
(r'''        if (a.inst_prop)
            return on + e.var + ".set_" + a.name + "(" + ex(*a.value, member) + ");";
''',
r'''        if (a.inst_prop)
            return on + e.var + ".set_" + a.name + "(" + ex(*a.value, member) + ");";

        // A property a state changes is written by the states' slot, which
        // recomputes this binding itself whenever no state is active.
        if (override_of(info, &e, a.spec))
            return std::string();

        if (const AnimInfo* an = anim_of(info, &e, a.spec))
        {
            // A Binding over it always writes, through the same animation; this
            // binding writing too would restart the animation every frame.
            if (binding_slot(info, &e, a.spec) >= 0)
                return std::string();
            const std::string sp = spec_of(*an, anim_index(info, an), member.out());
            const std::string f  = on + e.var + "." + a.spec->field;
            if (a.spec->sink == Sink::Size)
            {
                const std::string frac = a.size_frac_const
                    ? cxx_float(a.size_frac)
                    : "(" + with_pct(*a.value, true, member) + ") - (" + with_pct(*a.value, false, member) + ")";
                return size_write(f, on + e.var + ".frame." + a.spec->field, on + an->var, sp, frac,
                                  "(" + with_pct(*a.value, false, member) + ")");
            }
            if (a.spec->length)
                return value_write(f, on + an->var, sp, "(" + ex(*a.value, member.scaled()) + ")", true);
            return value_write(f, on + an->var, sp, ex(*a.value, member), false);
        }
'''),
(r'''            const std::string off = f + "_off = (" + with_pct(*a.value, false) + ") * c.scale;";
            if (a.size_frac_const)
                return off;
            return "{ " + off + " " + f + "_frac = (" + with_pct(*a.value, true) +
                   ") - (" + with_pct(*a.value, false) + "); }";''',
r'''            const std::string off = f + "_off = (" + with_pct(*a.value, false, member) + ") * c.scale;";
            if (a.size_frac_const)
                return off;
            return "{ " + off + " " + f + "_frac = (" + with_pct(*a.value, true, member) +
                   ") - (" + with_pct(*a.value, false, member) + "); }";'''),

# ---- statements ------------------------------------------------------------
(r'''        case Target::ElemProp:
            break;''',
r'''        case Target::State:
            o << in << k.out() << "dil_state_set_ = " << ex(*s.value, plain) << ";\n"
              << in << k.out() << "dirty_.or_mask(" << info.comp->name << "_g::kMasks["
              << info.comp->name << "_g::S_state_set]);\n";
            return;

        case Target::ElemProp:
            break;'''),
(r'''        const std::string f = k.of(s.elem) + s.elem->var + "." + s.spec->field;
        if (s.spec->sink == Sink::ImageSrc)''',
r'''        const std::string f = k.of(s.elem) + s.elem->var + "." + s.spec->field;

        // A property a state changes keeps its own value beside the states', so
        // the write lands there and the states' slot decides what shows.
        if (const StateOverride* ov = override_of(info, s.elem, s.spec))
        {
            override_write(o, in, info, *ov, *s.value, k);
            return;
        }

        if (const AnimInfo* an = anim_of(info, s.elem, s.spec))
        {
            o << in << write_value(s.spec, *s.elem, *s.value, an,
                                   spec_of(*an, anim_index(info, an), k.out()), k) << "\n";
        }
        else if (s.spec->sink == Sink::ImageSrc)'''),
(r'''                    o << in << f << "_frac = (" << with_pct(*s.value, true, k.self) << ") - ("
                      << with_pct(*s.value, false, k.self) << ");\n";
                else
                    o << in << f << "_frac = 0.0f;\n";
                o << in << f << "_off = (" << with_pct(*s.value, false, k.self) << ") * c.scale;\n";''',
r'''                    o << in << f << "_frac = (" << with_pct(*s.value, true, k) << ") - ("
                      << with_pct(*s.value, false, k) << ");\n";
                else
                    o << in << f << "_frac = 0.0f;\n";
                o << in << f << "_off = (" << with_pct(*s.value, false, k) << ") * c.scale;\n";'''),

# ---- setters and aliases ---------------------------------------------------
(r'''            const Slot& s = info.slots[(size_t)p.slot];
            if (s.derived)
                continue;
            o << "\nvoid " << c.name << "::set_" << p.name << "(" << cxx_param(p.type) << " v)\n{\n"
                 "    if (" << p.name << "_ == v)\n        return;\n"''',
r'''            const Slot& s = info.slots[(size_t)p.slot];
            if (s.derived)
                continue;
            if (const AnimInfo* an = anim_of_prop(info, &p))
            {
                // Heads for the new value; the frames after this move it there.
                o << "\nvoid " << c.name << "::set_" << p.name << "(" << cxx_param(p.type) << " v)\n{\n"
                     "    " << an->var << ".to(v, " << spec_of(*an, anim_index(info, an), "") << ");\n"
                     "    const " << cxx_type(p.type) << " n_ = " << an->var << ".value();\n"
                     "    if (" << p.name << "_ == n_)\n        return;\n"
                     "    " << p.name << "_ = n_;\n"
                     "    dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
                if (changed_handler(info, &p))
                    o << "    changed_.set(" << g << "::" << slot_id(s) << ");\n";
                o << "}\n";
                continue;
            }
            o << "\nvoid " << c.name << "::set_" << p.name << "(" << cxx_param(p.type) << " v)\n{\n"
                 "    if (" << p.name << "_ == v)\n        return;\n"'''),
(r'''                const std::string f = p.alias_elem->var + "." + p.alias_spec->field;
                o << "    " << f << " = " << (p.alias_spec->length ? "dil_to_px_(v)" : "v") << ";\n";''',
r'''                const std::string    f   = p.alias_elem->var + "." + p.alias_spec->field;
                const StateOverride* aov = override_of(info, p.alias_elem, p.alias_spec);
                const AnimInfo*      aan = anim_of(info, p.alias_elem, p.alias_spec);
                if (aov)
                {
                    // Lands in what the property goes back to; the states' slot
                    // decides what shows.
                    o << "    dil_rest" << (aov - info.overrides.data()) << "_ = "
                      << (p.alias_spec->length ? "dil_to_px_(v)" : "v") << ";\n"
                         "    dirty_.or_mask(" << g << "::kMasks[" << g << "::"
                      << slot_id(info.slots[(size_t)aov->slot]) << "]);\n";
                }
                else if (aan)
                {
                    o << "    " << aan->var << ".to(v, " << spec_of(*aan, anim_index(info, aan), "") << ");\n"
                         "    " << f << " = "
                      << (p.alias_spec->length ? "dil_to_px_(" + aan->var + ".value())" : aan->var + ".value()")
                      << ";\n";
                }
                else
                {
                    o << "    " << f << " = " << (p.alias_spec->length ? "dil_to_px_(v)" : "v") << ";\n";
                }'''),

# ---- reading the assigned state --------------------------------------------
(r'''        case Ref::RepeatVar:
            return std::string(k.self) + "i_";
''',
r'''        case Ref::RepeatVar:
            return std::string(k.self) + "i_";

        case Ref::StateSet:
            return std::string(k.out()) + "dil_state_set_";
'''),

# ---- with_pct, keeping which object it reads ------------------------------
(r'''    std::string with_pct(const Expr& e, bool as_fraction, const char* self = "") const
    {''',
r'''    // The same, keeping `outer` and `repeat`: a copy of a repeated block reads
    // the component's properties through o_, which a bare `self` loses.
    std::string with_pct(const Expr& e, bool as_fraction, const Ek& k) const
    {
        const bool saved = pct_unit_;
        pct_unit_ = as_fraction;
        std::string s = ex(e, k.scaled());
        pct_unit_ = saved;
        return s;
    }

    std::string with_pct(const Expr& e, bool as_fraction, const char* self = "") const
    {'''),

# ---- names -----------------------------------------------------------------
(r'''        if (s.is_prop)   return "S_" + s.prop->name;
        return "B" + std::to_string(s.index) + "_" + s.elem->var + ident_of(s.assign->name);''',
r'''        if (s.is_state_set) return "S_state_set";
        if (s.state_ov >= 0) return "S_states" + std::to_string(s.index) + "_" + s.elem->var;
        if (s.is_prop)   return "S_" + s.prop->name;
        return "B" + std::to_string(s.index) + "_" + s.elem->var + ident_of(s.assign->name);'''),
(r'''        if (s.is_prop)   return s.prop->name;
        return elem + "." + s.assign->name;''',
r'''        if (s.is_state_set) return "state (assigned)";
        if (s.state_ov >= 0) return elem + " (states)";
        if (s.is_prop)   return s.prop->name;
        return elem + "." + s.assign->name;'''),
(r'''        else                  d = s.elem->kind + " " + s.elem->var + " ." + s.assign->name;''',
r'''        else if (s.is_state_set) d = "the assigned state";
        else if (s.state_ov >= 0) d = s.elem->kind + " " + s.elem->var + " (states)";
        else                  d = s.elem->kind + " " + s.elem->var + " ." + s.assign->name;'''),
(r'''            o << "    { " << cxx_string(slot_label(sl)) << ", " << sl.level << ", "''',
r'''            o << "    { " << cxx_string(sl.state_ov >= 0 ? states_label(info, sl) : slot_label(sl))
              << ", " << sl.level << ", "'''),

# ---- the helpers themselves ------------------------------------------------
(r'''    // A C++ identifier, so the dots of a grouped or attached name''', HELPERS),
])
