"""v9 stage 2: blocks inside blocks. The block machinery is emitted per scope --
the component, or a copy of an enclosing block -- rather than always on the
component. Replaces repeat_classes() and repeat_defs() whole."""
import re
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

p = Patch('dil/compiler/dil_emit.cpp')
s = p.s

# ---- replace repeat_classes() ----
a = s.index('    // A repeated block\'s instances. Each is an object of its own holding that\n')
b = s.index('    void component_decl(std::ostringstream& o, const Info& info) const\n')
new_classes = r'''    // Blocks whose copies live in `scope`: the component's own when it is null,
    // and otherwise those written inside a copy of `scope`.
    static std::vector<const Element*> blocks_in(const Info& info, const Element* scope)
    {
        std::vector<const Element*> out;
        for (const Element* rep : info.repeats)
            if (rep->owning_repeat == scope && !rep->children.empty())
                out.push_back(rep);
        return out;
    }

    static std::string rep_cls(const Element& rep)
    {
        return "Rep" + std::to_string(rep.repeat_index);
    }

    static std::string rep_vec(const Element& rep)
    {
        return "rep" + std::to_string(rep.repeat_index) + "_";
    }

    // The class a scope's code belongs to.
    static std::string scope_cls(const Info& info, const Element* scope)
    {
        return scope ? info.comp->name + "::" + rep_cls(*scope) : info.comp->name;
    }

    static bool follows_in(const Info& info, const Element* scope)
    {
        for (const Element* rep : blocks_in(info, scope))
            if (follows_model(*rep))
                return true;
        return false;
    }

    // The containers in a scope with a block among their children.
    static std::vector<const Element*> holders_in(const Info& info, const Element* scope)
    {
        std::vector<const Element*> out;
        for (const Element* e : info.elements)
            if (e->owning_repeat == scope && has_repeat(*e))
                out.push_back(e);
        return out;
    }

    // What a copy of `rep` is made with: the component, the copy it is inside,
    // and its index.
    static std::string make_args(const Element& rep, const std::string& at)
    {
        return rep.owning_repeat ? "o_, this, " + at : "this, " + at;
    }

    // The scopes around a block, innermost first, ending with the component
    // (null), and the path from one of its copies to each.
    static std::vector<const Element*> scopes_around(const Element& rep)
    {
        std::vector<const Element*> out;
        for (const Element* sc = rep.owning_repeat;; sc = sc->owning_repeat)
        {
            out.push_back(sc);
            if (!sc)
                break;
        }
        return out;
    }

    static std::string path_up(size_t depth, const Element* scope)
    {
        if (!scope)
            return "o_->";
        std::string p;
        for (size_t i = 0; i <= depth; ++i)
            p += "up_->";
        return p;
    }

    // What a scope holds for the blocks inside it: their copies; for one that
    // follows a model, its queue and its rows; the functions that change how
    // many copies there are; and those that refill a container holding one.
    void block_members(std::ostringstream& o, const Info& info, const Element* scope,
                       const std::string& ind) const
    {
        for (const Element* rep : blocks_in(info, scope))
        {
            const std::string n = std::to_string(rep->repeat_index);
            o << ind << "dil::Copies<" << rep_cls(*rep) << "> " << rep_vec(*rep) << ";   // "
              << block_name(*rep) << "\n";
            if (follows_model(*rep))
            {
                o << ind << "dil::ModelQueue rep" << n << "_q_;\n";
                if (rep->model_kind == 'v')
                    o << ind << "dil::VecModel<" << row_type_cxx(*rep) << "> rep" << n << "_own_;\n";
                o << ind << "const " << row_type_cxx(*rep) << "& dil_row" << n << "_(int i) const\n"
                  << ind << "{\n"
                  << ind << "    return dil::row_at(static_cast<const dil::Model<" << row_type_cxx(*rep)
                  << ">*>(rep" << n << "_q_.model()), i);\n"
                  << ind << "}\n"
                  << ind << "void dil_rep" << n << "_apply_();\n";
            }
            else
            {
                o << ind << "void dil_rep" << n << "_resize_(int n, int from);\n";
            }
        }
        if (follows_in(info, scope))
            o << ind << "void dil_models_();   // the changes the models announced, applied\n";
        for (const Element* e : holders_in(info, scope))
            o << ind << "void dil_rebuild_" << e->var << "_();\n";
    }

    // One statement for every copy of every block in a scope.
    void each_copy(std::ostringstream& o, const Info& info, const Element* scope,
                   const std::string& stmt, bool animated_only = false) const
    {
        for (const Element* rep : blocks_in(info, scope))
        {
            if (animated_only && !rep_has_anim(info, rep))
                continue;
            o << "    for (auto* r_ : " << rep_vec(*rep) << ")\n        " << stmt << "\n";
        }
    }

    // A repeated block's copies. Each is an object of its own holding that
    // block's elements and its own copy of the component's dirty bits -- the
    // same slot table, so the masks dilc computed are shared rather than
    // duplicated -- and the copies of the blocks written inside it. The classes
    // are nested in the component, which is what lets their bindings read its
    // private state through `o_`; a copy of a block inside another block also
    // reaches the copy it is in through `up_`.
    void repeat_classes(std::ostringstream& o, const Info& info) const
    {
        bool any = false;
        for (const Element* rep : info.repeats)
            if (!rep->children.empty())
            {
                if (!any)
                    o << "\n    // Declared first: a copy points at the copy it is inside.\n";
                any = true;
                o << "    class " << rep_cls(*rep) << ";\n";
            }

        // Innermost first: a copy holds the copies inside it by value.
        std::vector<const Element*>                order;
        std::function<void(const Element*)> visit = [&](const Element* scope) {
            for (const Element* rep : blocks_in(info, scope))
            {
                visit(rep);
                order.push_back(rep);
            }
        };
        visit(nullptr);
        for (const Element* rep : order)
            rep_class(o, info, *rep);
    }

    void rep_class(std::ostringstream& o, const Info& info, const Element& block) const
    {
        const Component&  c    = *info.comp;
        const Element*    rep  = &block;
        const std::string cls  = rep_cls(block);
        const Element*    root = block.children[0].get();
        const std::string up   = block.owning_repeat ? rep_cls(*block.owning_repeat) : std::string();

        o << "\n    // one copy of " << block_name(block) << "\n"
             "    class " << cls << "\n    {\n    public:\n"
             "        " << cls << "(" << c.name << "* o, " << (up.empty() ? "" : up + "* up, ")
          << "int i);\n"
             "        void dil_attach_(const dil::Ctx* c);\n"
             "        void dil_sync_(const dil::Ctx& c);\n"
             "        void dil_run_changed_(const dil::Ctx& c);\n"
             "        void dil_run_later_(const dil::Ctx& c);\n"
             "        bool dil_flush_(const dil::Ctx& c, int level);\n"
             "        bool dil_poll_scroll_();\n"
             "        bool dil_pending_() const;\n"
             "        void dil_set_index_(int i);\n";
        if (follows_model(block))
            o << "        void dil_row_changed_(uint64_t fields);\n";
        o << "        dil::Item& item() { return " << element_item(*root, "") << "; }\n"
             "\n        " << c.name << "* o_ = nullptr;\n";
        if (!up.empty())
            o << "        " << up << "* up_ = nullptr;   // the copy this one is inside\n";
        o << "        int i_ = 0;\n";

        for (const Element* e : info.elements)
            if (e->owning_repeat == rep && !e->pseudo)
            {
                o << "        " << element_type(*e) << " " << e->var << ";\n";
                if (e->has_anchors)
                    o << "        dil::Anchors " << e->var << "anchors_;\n";
                if (e->has_layout)
                    o << "        dil::LayoutAttached " << e->var << "layout_;\n";
                if (e->has_layer)
                    o << "        dil::LayerAttached " << e->var << "layer_;\n";
                if (e->has_drag)
                    o << "        dil::DragAttached " << e->var << "drag_;\n";
                if (e->has_transform)
                    o << "        dil::TransformList " << e->var << "transform_;\n";
                if (e->has_keys)
                    o << "        dil::KeysAttached " << e->var << "keys_;\n";
                if (e->has_keynav)
                    o << "        dil::KeyNavigationAttached " << e->var << "keynav_;\n";
            }
        for (const Element* e : info.elements)
            if (e->owning_repeat == rep)
                for (const Handler& h : e->handlers)
                    if (h.kind == HandlerKind::Clicked)
                        o << "        dil::TapHandler tap" << h.index << "_;   // onClicked\n";

        if (!blocks_in(info, rep).empty())
            o << "\n        // the blocks written inside this one\n";
        block_members(o, info, rep, "        ");

        if (rep_has_anim(info, rep))
            o << "        bool dil_step_anims_(const dil::Ctx& c);\n";
        for (const AnimInfo& a : info.anims)
            if (a.elem && a.elem->owning_repeat == rep)
                o << "        " << anim_type(a) << " " << a.var << ";\n";

        o << "\n        dil::Bits<" << info.words << "> dirty_;\n"
             "        bool            layout_dirty_ = true;\n"
             "        const dil::Ctx* ctx_          = nullptr;\n";

        for (const Slot& s : info.slots)
        {
            if (!s.elem || s.elem->owning_repeat != rep)
                continue;
            if (s.is_scroll)
                o << "        float           seen_" << s.elem->var
                  << " = 0.0f;   // last polled scroll offset\n";
            if (s.is_enabled)
                o << "        bool            seen_enabled_" << s.elem->var
                  << " = true;   // last polled effective enabled\n";
            if (s.is_poll)
                o << "        " << poll_type(s.poll_spec->type) << " " << poll_seen(s)
                  << "{};   // " << s.elem->var << "." << s.poll_spec->name
                  << ", as last polled\n";
        }
        for (const Slot& s : info.slots)
            if (s.breakable && s.elem && s.elem->owning_repeat == rep)
            {
                o << "        dil::Bits<" << info.words
                  << "> broken_;   // bindings a handler has replaced\n";
                break;
            }

        bool any_handler = false;
        for (const Element* e : info.elements)
            if (e->owning_repeat == rep)
                for (const Handler& h : e->handlers)
                {
                    if (!any_handler)
                        o << "\n    private:\n";
                    any_handler = true;
                    o << "        static void h" << h.index << "_(" << handler_params(h) << ");\n";
                }

        o << "    };\n";
    }

'''
s = s[:a] + new_classes + s[b:]

# ---- replace apply_def() .. end of repeat_defs() ----
a = s.index('    // v9: a block following a model. Its copies are made, removed and moved as\n')
b = s.index('    //-------------------------------------------------------------------------\n    // Reflection\n')
new_defs = r'''    // v9: a block following a model. Its copies are made, removed and moved as
    // the model's notices say, at the start of a recompute, where no handler is
    // running; a copy whose row changed hears which fields. Anything that does
    // not add up -- the notices and the model disagreeing -- starts again.
    void apply_def(std::ostringstream& o, const Info& info, const Element& rep) const
    {
        const Component&  c   = *info.comp;
        const std::string g   = c.name + "_g";
        const std::string n   = std::to_string(rep.repeat_index);
        const std::string cls = c.name + "::Rep" + n;
        const std::string vec = rep_vec(rep);
        const std::string row = row_type_cxx(rep);

        // What one copy does when its row changed: its own bindings that read
        // those fields, and whatever reads them from outside it -- a column's
        // height a label shows -- in the scopes around it.
        const std::vector<const Element*> around = scopes_around(rep);
        o << "\nvoid " << cls << "::dil_row_changed_(uint64_t fields)\n{\n"
             "    (void)fields;\n";
        for (const auto& rs : rep.row_slots)
        {
            const Slot& s  = info.slots[(size_t)rs.second];
            std::string at = "    ";
            if (rs.first >= 0 && rep.row_type.st)
            {
                o << "    if (fields & " << rep.row_type.st->cxx << "::F_"
                  << rep.row_type.st->fields[(size_t)rs.first].cxx << ")\n    {\n";
                at = "        ";
            }
            o << at << "dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
            for (size_t k = 0; k < around.size(); ++k)
                if (!outer_part(info, rs.second, around[k]).empty())
                    o << at << path_up(k, around[k]) << "dirty_.or_mask(" << g << "::kX" << rs.second
                      << "_" << k << ");\n";
            if (rs.first >= 0 && rep.row_type.st)
                o << "    }\n";
        }
        o << "}\n";

        o << "\nvoid " << scope_cls(info, rep.owning_repeat) << "::dil_rep" << n << "_apply_()\n{\n"
             "    const std::vector<dil::ModelOp> ops_ = " << vec << "q_.ops();\n"
             "    " << vec << "q_.clear();\n"
             "    const int rows_ = dil::count_of(static_cast<const dil::Model<" << row << ">*>("
          << vec << "q_.model()));\n"
             "    auto make_ = [this](int at_) {\n"
             "        Rep" << n << "* r_ = " << vec << ".pool().make(" << make_args(rep, "at_") << ");\n"
             "        r_->dil_attach_(ctx_);\n"
             "        return r_;\n"
             "    };\n"
             "    auto drop_ = [this](Rep" << n << "* r_) { " << vec << ".pool().drop(r_); };\n"
             "    bool made_ = false;   // copies came, went or moved\n"
             "    bool fits_ = true;\n"
             "    for (const dil::ModelOp& op_ : ops_)\n"
             "    {\n"
             "        if (op_.kind == dil::ModelOp::Change)\n"
             "        {\n"
             "            for (int k_ = op_.first; k_ <= op_.last && k_ < (int)" << vec << ".size(); ++k_)\n"
             "                if (k_ >= 0)\n"
             "                    " << vec << "[(size_t)k_]->dil_row_changed_(op_.fields);\n"
             "            continue;\n"
             "        }\n"
             "        made_ = true;\n"
             "        if (op_.kind == dil::ModelOp::Reset || !dil::apply_op(" << vec
          << ".items(), op_, make_, drop_))\n"
             "        {\n"
             "            fits_ = false;\n"
             "            break;\n"
             "        }\n"
             "    }\n"
             "    if (!fits_ || (int)" << vec << ".size() != rows_)\n"
             "    {\n"
             "        " << vec << ".clear();\n"
             "        for (int k_ = 0; k_ < rows_; ++k_)\n"
             "            " << vec << ".push_back(" << make_args(rep, "k_") << ")->dil_attach_(ctx_);\n"
             "        made_ = true;\n"
             "    }\n"
             "    if (!made_)\n"
             "        return;\n"
             "    for (int k_ = 0; k_ < (int)" << vec << ".size(); ++k_)\n"
             "        " << vec << "[(size_t)k_]->dil_set_index_(k_);\n";
        if (rep.parent)
            o << "    dil_rebuild_" << rep.parent->var << "_();\n";
        o << "    dirty_.or_mask(" << g << "::kMasks[" << g << "::"
          << slot_id(info.slots[(size_t)rep.repeat_count_slot]) << "]);\n"
             "}\n";
    }

    // How many copies a counted block has: made or removed at the end.
    void resize_def(std::ostringstream& o, const Info& info, const Element& rep) const
    {
        const std::string vec = rep_vec(rep);
        o << "\nvoid " << scope_cls(info, rep.owning_repeat) << "::dil_rep" << rep.repeat_index
          << "_resize_(int n, int from)\n{\n"
             "    const bool resized_ = (int)" << vec << ".size() != n;\n"
             "    while ((int)" << vec << ".size() > n)\n"
             "        " << vec << ".pop_back();\n"
             "    while ((int)" << vec << ".size() < n)\n"
             "    {\n"
             "        const int at_ = from + (int)" << vec << ".size();\n"
             "        " << vec << ".push_back(" << make_args(rep, "at_") << ")->dil_attach_(ctx_);\n"
             "    }\n"
             "    for (int k_ = 0; k_ < n; ++k_)\n"
             "        " << vec << "[(size_t)k_]->dil_set_index_(from + k_);\n";
        if (rep.parent)
            o << "    if (resized_)\n        dil_rebuild_" << rep.parent->var << "_();\n";
        else
            o << "    (void)resized_;\n";
        o << "}\n";
    }

    // What a scope does for the blocks it holds: change their copies, apply
    // what their models said, and refill the containers holding them.
    void scope_defs(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        const std::string cls = scope_cls(info, scope);
        for (const Element* rep : blocks_in(info, scope))
        {
            if (follows_model(*rep))
                apply_def(o, info, *rep);
            else
                resize_def(o, info, *rep);
        }

        if (follows_in(info, scope))
        {
            o << "\nvoid " << cls << "::dil_models_()\n{\n";
            for (const Element* rep : blocks_in(info, scope))
                if (follows_model(*rep))
                    o << "    if (rep" << rep->repeat_index << "_q_.pending())\n"
                         "        dil_rep" << rep->repeat_index << "_apply_();\n";
            o << "}\n";
        }

        for (const Element* e : holders_in(info, scope))
        {
            o << "\nvoid " << cls << "::dil_rebuild_" << e->var << "_()\n{\n"
                 "    " << e->var << ".children.clear();\n";
            for (const ElementPtr& ch : e->children)
            {
                if (ch->pseudo || ch->is_handler || !ch->attached_as.empty())
                    continue;   // attached once, in the constructor
                if (!ch->repeat)
                {
                    o << "    " << e->var << ".add(&" << element_item(*ch, "") << ");\n";
                    continue;
                }
                if (ch->children.empty())
                    continue;
                o << "    for (auto* r_ : " << rep_vec(*ch) << ")\n"
                     "        " << e->var << ".add(&r_->item());\n";
            }
            o << "}\n";
        }
    }

    // What a scope's constructor does for the blocks it holds: a block over a
    // list follows it from the start, and a container holding a block is
    // filled once before any copy exists, so what else it holds is there.
    void block_ctor(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        for (const Element* rep : blocks_in(info, scope))
        {
            const std::string n = std::to_string(rep->repeat_index);
            if (rep->model_kind == 'l' && rep->list_prop)
                o << "    rep" << n << "_q_.follow(&" << (scope ? "o_->" : "") << "dil_list_"
                  << rep->list_prop->name << "_);\n";
            if (rep->model_kind == 'v')
                o << "    rep" << n << "_q_.follow(&rep" << n << "_own_);\n";
        }
        for (const Element* e : holders_in(info, scope))
            o << "    dil_rebuild_" << e->var << "_();\n";
    }

    // The class of each repeated block, and what the component does with the
    // blocks it holds itself.
    void repeat_defs(std::ostringstream& o, const Info& info) const
    {
        for (const Element* rep : info.repeats)
            if (!rep->children.empty())
                rep_defs(o, info, *rep);
        scope_defs(o, info, nullptr);
    }

    void rep_defs(std::ostringstream& o, const Info& info, const Element& block) const
    {
        const Component&  c   = *info.comp;
        const std::string g   = c.name + "_g";
        const Element*    rep = &block;
        const std::string cls = c.name + "::" + rep_cls(block);
        const std::string up  = block.owning_repeat ? rep_cls(*block.owning_repeat) : std::string();
        const Ek          in_it{ "", false, "o_->", rep };

        std::vector<const Element*> own;
        std::vector<const Element*> nested;
        for (const Element* e : info.elements)
            if (e->owning_repeat == rep)
            {
                own.push_back(e);
                if (e->instance_of)
                    nested.push_back(e);
            }

        // ---- the constructor ----
        o << "\n" << cls << "::" << rep_cls(block) << "(" << c.name << "* o, "
          << (up.empty() ? "" : up + "* up, ") << "int i)\n"
             "    : o_(o), " << (up.empty() ? "" : "up_(up), ") << "i_(i)\n{\n";
        for (const Element* e : own)
        {
            if (e->pseudo || has_repeat(*e))
                continue;   // a container holding a block is filled by its rebuild
            const char* add = e->instance_of ? ".dil_add_content_(&" : ".add(&";
            for (const ElementPtr& ch : e->children)
                if (!ch->pseudo && !ch->is_handler && ch->attached_as.empty() && !ch->repeat)
                    o << "    " << e->var << add << element_item(*ch, "") << ");\n";
        }
        for (const Element* e : own)
            if (e->is_handler && e->parent)
                o << "    " << e->var << ".attach("
                  << element_item(*e->parent, in_it.of(e->parent)) << ");\n";
        for (const Element* e : own)
            if (!e->attached_as.empty() && !attached_by_hand(e->attached_as) && e->parent)
                o << "    " << e->var << ".attach_to(" << in_it.of(e->parent) << e->parent->var
                  << ", " << (e->attached_as.find(".vertical") != std::string::npos ? "true" : "false")
                  << ");\n";
        for (const Element* e : own)
        {
            if (e->pseudo)
                continue;
            element_defaults(o, *e);
            anchor_wiring(o, *e, rep);
            for (const Assignment& a : e->props)
                ctor_assignment(o, info, *e, a);
            for (const Handler& h : e->handlers)
                hook_handler(o, cls, *e, h, "this");
        }
        block_ctor(o, info, rep);
        anim_seeds(o, info, rep);
        o << "\n    dirty_.set_all();   // a new copy has computed nothing yet\n}\n";

        // ---- handlers ----
        for (const Element* e : own)
            for (const Handler& h : e->handlers)
            {
                o << "\nvoid " << cls << "::h" << h.index << "_(" << handler_params(h) << ")\n{\n";
                const Ek in_handler{ "self.", false, "self.o_->", rep };
                if (h.is_native)
                {
                    // C++ in a copy sees what C++ anywhere in the component
                    // sees -- `self` is the component, every element by its
                    // id -- with the elements of this copy and of the copies it
                    // is inside, and their indexes and rows.
                    o << "    " << rep_cls(block) << "& copy_ = *static_cast<" << rep_cls(block)
                      << "*>(self_);\n"
                         "    [[maybe_unused]] " << c.name << "& self = *copy_.o_;\n"
                         "    const dil::Ctx& c = *copy_.ctx_;   // handlers only run inside build()\n"
                         "    (void)c;\n"
                      << unused_params(h);
                    const Ek at{ "copy_.", false, "copy_.o_->", rep };
                    for (const Element* x : info.elements)
                        if (!x->id.empty() && !x->pseudo && encloses(x->owning_repeat, rep))
                            o << "    [[maybe_unused]] " << element_type(*x) << "& " << x->id << " = "
                              << (x->owning_repeat ? at.of(x) : std::string("self.")) << x->var << ";\n";
                    for (const Element* r = rep; r; r = r->owning_repeat)
                    {
                        if (!r->repeat_var.empty())
                            o << "    [[maybe_unused]] const int " << r->repeat_var << " = "
                              << at.copy_of(r) << "i_;\n";
                        if (follows_model(*r) && !r->repeat_row.empty())
                            o << "    [[maybe_unused]] const " << row_type_cxx(*r) << "& " << r->repeat_row
                              << " = " << (r->owning_repeat ? at.copy_of(r->owning_repeat) : std::string("self."))
                              << "dil_row" << r->repeat_index << "_(" << at.copy_of(r) << "i_);\n";
                    }
                    native_body(o, h.native, h.native_line);
                }
                else
                {
                    o << "    " << rep_cls(block) << "& self = *static_cast<" << rep_cls(block)
                      << "*>(self_);\n"
                         "    const dil::Ctx& c = *self.ctx_;   // handlers only run inside build()\n"
                         "    (void)c;\n"
                      << unused_params(h);
                    block(o, h.body.stmts, h.body, in_handler, info, 1);
                }
                o << "}\n";
            }

        // ---- the index ----
        o << "\nvoid " << cls << "::dil_set_index_(int i)\n{\n"
             "    if (i_ == i)\n        return;\n"
             "    i_ = i;\n"
             "    dirty_.or_mask(" << g << "::kMasks[" << g << "::"
          << slot_id(info.slots[(size_t)block.repeat_index_slot]) << "]);\n}\n";

        o << "\nvoid " << cls << "::dil_attach_(const dil::Ctx* c)\n{\n    ctx_ = c;\n";
        for (const Element* e : nested)
            o << "    " << e->var << ".dil_attach_(c);\n";
        each_copy(o, info, rep, "r_->dil_attach_(c);");
        o << "}\n";

        // What the component does each frame for the instances and copies it
        // holds, done by the copy for the ones inside it.
        o << "\nvoid " << cls << "::dil_sync_(const dil::Ctx& c)\n{\n    (void)c;\n";
        for (const Element* e : nested)
            o << "    " << e->var << ".dil_sync_(c);\n";
        each_copy(o, info, rep, "r_->dil_sync_(c);");
        o << "}\n";
        o << "\nvoid " << cls << "::dil_run_changed_(const dil::Ctx& c)\n{\n    (void)c;\n";
        for (const Element* e : nested)
            o << "    " << e->var << ".dil_run_changed_(c);\n";
        each_copy(o, info, rep, "r_->dil_run_changed_(c);");
        o << "}\n";
        o << "\nvoid " << cls << "::dil_run_later_(const dil::Ctx& c)\n{\n    (void)c;\n";
        for (const Element* e : nested)
            if (e->instance_of->has_later)
                o << "    " << e->var << ".dil_run_later_(c);\n";
        each_copy(o, info, rep, "r_->dil_run_later_(c);");
        o << "}\n";

        o << "\nbool " << cls << "::dil_poll_scroll_()\n{\n    bool moved_ = false;\n";
        for (const Slot& s : info.slots)
        {
            if (s.is_poll && s.elem && s.elem->owning_repeat == rep)
            {
                const std::string seen = poll_seen(s);
                const std::string got  = poll_read(s);
                o << "    if (" << got << " != " << seen << ")\n    {\n"
                     "        " << seen << " = " << got << ";\n"
                     "        dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(s)
                  << "]);\n"
                     "        moved_ = true;\n    }\n";
                continue;
            }
            if (s.is_enabled && s.elem && s.elem->owning_repeat == rep)
            {
                const std::string seen = "seen_enabled_" + s.elem->var;
                o << "    if (" << element_item(*s.elem, "") << ".effective_enabled() != " << seen
                  << ")\n    {\n"
                     "        " << seen << " = !" << seen << ";\n"
                     "        dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n"
                     "        moved_ = true;\n    }\n";
                continue;
            }
            if (!s.is_scroll || !s.elem || s.elem->owning_repeat != rep)
                continue;
            const std::string v = s.elem->var;
            o << "    if (" << v << scroll_probe(*s.elem) << " != seen_" << v << ")\n    {\n"
                 "        seen_" << v << " = " << v << scroll_probe(*s.elem) << ";\n"
                 "        dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n"
                 "        moved_ = true;\n    }\n";
        }
        for (const Element* e : nested)
            if (e->instance_of->has_scroll)
                o << "    if (" << e->var << ".dil_poll_scroll_())\n        moved_ = true;\n";
        each_copy(o, info, rep, "if (r_->dil_poll_scroll_())\n            moved_ = true;");
        o << "    return moved_;\n}\n";

        o << "\nbool " << cls << "::dil_pending_() const\n{\n"
             "    if (layout_dirty_)\n        return true;\n"
             "    for (int l_ = 0; l_ <= " << g << "::kPasses; ++l_)\n"
             "        if (dirty_.intersects(" << g << "::kLevels[l_]))\n            return true;\n";
        for (const Element* e : nested)
            o << "    if (" << e->var << ".dil_pending_())\n        return true;\n";
        for (const Element* r : blocks_in(info, rep))
            if (follows_model(*r))
                o << "    if (rep" << r->repeat_index << "_q_.pending())\n        return true;\n";
        each_copy(o, info, rep, "if (r_->dil_pending_())\n            return true;");
        o << "    return false;\n}\n";

        if (rep_has_anim(info, rep))
            step_def(o, info, cls, rep, nested);

        // ---- this copy's share of the recompute ----
        o << "\nbool " << cls << "::dil_flush_(const dil::Ctx& c, int level)\n{\n"
             "    (void)c;\n";
        if (follows_in(info, rep))
            o << "    if (level == 0)\n        dil_models_();\n";
        if (!blocks_in(info, rep).empty())
            o << "    // The copies inside share the slot table too.\n";
        each_copy(o, info, rep, "r_->dirty_.or_mask(dirty_.w);");
        o << "    const uint64_t* const due = level <= " << g << "::kPasses\n"
             "                              ? " << g << "::kLevels[level] : nullptr;\n"
             "    if (due && dirty_.intersects(due))\n    {\n"
             "        if (dirty_.intersects_both(due, " << g << "::kLayoutMask))\n"
             "            layout_dirty_ = true;\n"
             "        switch (level)\n        {\n";
        for (int lv = 0; lv <= info.passes; ++lv)
        {
            bool any = false;
            for (int idx : info.order)
            {
                const Slot& s = info.slots[(size_t)idx];
                if (s.level != lv || !s.elem || slot_block(s) != rep || s.is_index || s.is_row)
                    continue;
                const std::string stmt = slot_stmt_in(s, in_it, info);
                if (stmt.empty())
                    continue;
                if (!any)
                    o << "        case " << lv << ":\n";
                any = true;
                o << "            if (dirty_.test(" << g << "::" << slot_id(s) << ")"
                  << (s.breakable ? " && !broken_.test(" + g + "::" + slot_id(s) + ")"
                                  : std::string())
                  << ")\n                " << stmt << "\n";
            }
            if (any)
                o << "            break;\n";
        }
        o << "        default:\n            break;\n        }\n"
             "        dirty_.clear_mask(due);\n    }\n"
             "    bool need_ = layout_dirty_;\n"
             "    layout_dirty_ = false;\n";
        for (const Element* e : nested)
            o << "    if (" << e->var << ".dil_flush_(c, level))\n        need_ = true;\n";
        each_copy(o, info, rep, "if (r_->dil_flush_(c, level))\n            need_ = true;");
        o << "    return need_;\n}\n";

        scope_defs(o, info, rep);
    }

    // Whether `outer` is `inner` or a block around it; null, the component,
    // is around everything.
    static bool encloses(const Element* outer, const Element* inner)
    {
        if (!outer)
            return true;
        for (const Element* r = inner; r; r = r->owning_repeat)
            if (r == outer)
                return true;
        return false;
    }

'''
s = s[:a] + new_defs + s[b:]
p.s = s

# ---- component_decl: the scope's members instead of the old declarations ----
p.rep(r'''        for (const Element* rep : info.repeats)
        {
            if (follows_model(*rep))
                o << "    void dil_rep" << rep->repeat_index << "_apply_();\n";
            else
                o << "    void dil_rep" << rep->repeat_index << "_resize_(int n, int from);\n";
        }
        if (any_follower(info))
            o << "    void dil_models_();   // the changes the models announced, applied\n";
        for (const Element* e : info.elements)
            if (has_repeat(*e))
                o << "    void dil_rebuild_" << e->var << "_();\n";
''', r'''''')
p.rep(r'''        repeat_classes(o, info);
''', r'''        repeat_classes(o, info);
        block_members(o, info, nullptr, "    ");
''')

# ---- export masks per scope ----
p.rep(r'''        // v9: what a copy's row changing dirties in the component itself.
        for (const Element* rep : info.repeats)
            for (const auto& rs : rep->row_slots)
            {
                const std::vector<uint64_t> x = outer_part(info, rs.second);
                if (x.empty())
                    continue;
                o << "const uint64_t kX" << rs.second << "[" << info.words << "] = ";
                words(o, x);
                o << ";  // what reads " << slot_label(info.slots[(size_t)rs.second])
                  << " from outside its copy\n";
            }
''', r'''        // v9: what a copy's row changing dirties in each scope around it.
        for (const Element* rep : info.repeats)
        {
            const std::vector<const Element*> around = scopes_around(*rep);
            for (const auto& rs : rep->row_slots)
                for (size_t k = 0; k < around.size(); ++k)
                {
                    const std::vector<uint64_t> x = outer_part(info, rs.second, around[k]);
                    if (x.empty())
                        continue;
                    o << "const uint64_t kX" << rs.second << "_" << k << "[" << info.words << "] = ";
                    words(o, x);
                    o << ";  // what reads " << slot_label(info.slots[(size_t)rs.second]) << " in "
                      << (around[k] ? block_name(*around[k]) : std::string("the component")) << "\n";
                }
        }
''')
p.rep(r'''    static std::vector<uint64_t> outer_part(const Info& info, int slot)
    {
        std::vector<uint64_t> m((size_t)info.words, 0ull);
        bool any = false;
        for (const Slot& s : info.slots)
        {
            const uint64_t bit = 1ull << (s.index & 63);
            if (!(info.masks[(size_t)slot][(size_t)(s.index >> 6)] & bit) || slot_block(s))
                continue;''', r'''    static std::vector<uint64_t> outer_part(const Info& info, int slot, const Element* scope)
    {
        std::vector<uint64_t> m((size_t)info.words, 0ull);
        bool any = false;
        for (const Slot& s : info.slots)
        {
            const uint64_t bit = 1ull << (s.index & 63);
            if (!(info.masks[(size_t)slot][(size_t)(s.index >> 6)] & bit) || slot_block(s) != scope)
                continue;''')
p.rep(r'''    // What a slot a copy dirties by itself -- its row changing -- dirties in
    // the component: the part of its mask that is not any block's. Empty when
    // nothing outside the copy reads what it changes.''', r'''    // What a slot a copy dirties by itself -- its row changing -- dirties in
    // one scope around it: the part of its mask that scope evaluates. Empty
    // when nothing there reads what it changes.''')

# ---- component constructor: its blocks ----
p.rep(r'''        for (const Element* rep : info.repeats)
        {
            if (rep->model_kind == 'l' && rep->list_prop)
                o << "    rep" << rep->repeat_index << "_q_.follow(&dil_list_" << rep->list_prop->name
                  << "_);\n";
            if (rep->model_kind == 'v')
                o << "    rep" << rep->repeat_index << "_q_.follow(&rep" << rep->repeat_index << "_own_);\n";
        }

        anim_seeds(o, info, nullptr);''', r'''        block_ctor(o, info, nullptr);

        anim_seeds(o, info, nullptr);''')
p.save()
print('ok')
