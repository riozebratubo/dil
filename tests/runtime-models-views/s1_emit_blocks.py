import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('dil/compiler/dil_emit.cpp')

# ---- header includes ----
p.rep(r'''        o << "#pragma once\n\n";
        if (any_repeat)
            o << "// Repeated blocks own their copies, and a copy has to keep its address\n"
                 "// while the run of them grows and shrinks.\n"
                 "#include <memory>\n\n";
        o << "#include \"dil/runtime/dil.h\"\n";
''', r'''        o << "#pragma once\n\n";
        o << "#include \"dil/runtime/dil.h\"\n";
        if (any_repeat)
            o << "// Repeated blocks own their copies, and a copy has to keep its address\n"
                 "// while the run of them grows and shrinks.\n"
                 "#include \"dil/runtime/dil_pool.h\"\n";

        // v9: models, which only a file that follows one pulls in.
        bool any_model = false;
        for (const Info* info : own_infos_)
            any_model = any_model || uses_models(*info);
        if (any_model)
            o << "#include \"dil/runtime/dil_model.h\"\n";
''')

# ---- struct field flags ----
p.rep(r'''            o << "\nstruct " << s->name << "\n{\n";
            for (const FieldDecl& fd : s->fields)
                o << "    " << cxx_type(fd.type) << " " << fd.cxx << default_init(fd.type) << ";\n";
            o << "};\n";''', r'''            o << "\nstruct " << s->name << "\n{\n";
            for (const FieldDecl& fd : s->fields)
                o << "    " << cxx_type(fd.type) << " " << fd.cxx << default_init(fd.type) << ";\n";
            // v9: one flag per field, for a model's changed(): which fields a
            // change touched. Past 63 fields they share the last one.
            if (!s->fields.empty())
                o << "\n    // Fields, as a model's changed() names them.\n";
            for (size_t i = 0; i < s->fields.size(); ++i)
                o << "    static constexpr uint64_t F_" << s->fields[i].cxx << " = "
                  << (i < 63 ? "1ull << " + std::to_string(i) : std::string("~0ull << 63")) << ";\n";
            o << "};\n";''')

# ---- helpers: which blocks follow a model ----
p.rep(r'''    static bool has_repeat(const Element& e)
    {''', r'''    // v9: a block whose copies follow a model's notices rather than a count.
    static bool follows_model(const Element& rep)
    {
        return rep.model_kind == 'm' || rep.model_kind == 'l' || rep.model_kind == 'v';
    }

    static bool uses_models(const Info& info)
    {
        for (const PropDecl& p : info.comp->props)
            if (p.type.kind == TypeKind::Model)
                return true;
        for (const Element* e : info.elements)
            if (e->kind == "ListModel" && e->row_struct)
                return true;
        for (const Element* rep : info.repeats)
            if (follows_model(*rep))
                return true;
        return false;
    }

    static bool any_follower(const Info& info)
    {
        for (const Element* rep : info.repeats)
            if (follows_model(*rep))
                return true;
        return false;
    }

    // Which block a slot is evaluated in: a block's index and rows are its
    // copies'; its count is whatever holds it.
    static const Element* slot_block(const Slot& s)
    {
        if (!s.elem)
            return nullptr;
        if (s.is_index || s.is_row)
            return s.elem;
        return s.elem->owning_repeat;
    }

    // What a slot a copy dirties by itself -- its row changing -- dirties in
    // the component: the part of its mask that is not any block's. Empty when
    // nothing outside the copy reads what it changes.
    static std::vector<uint64_t> outer_part(const Info& info, int slot)
    {
        std::vector<uint64_t> m((size_t)info.words, 0ull);
        bool any = false;
        for (const Slot& s : info.slots)
        {
            const uint64_t bit = 1ull << (s.index & 63);
            if (!(info.masks[(size_t)slot][(size_t)(s.index >> 6)] & bit) || slot_block(s))
                continue;
            m[(size_t)(s.index >> 6)] |= bit;
            any = true;
        }
        if (!any)
            m.clear();
        return m;
    }

    static std::string row_type_cxx(const Element& rep)
    {
        return cxx_type(rep.row_type);
    }

    static bool has_repeat(const Element& e)
    {''')

# ---- Rep class declaration ----
p.rep(r'''                 "        void dil_set_index_(int i);\n"
                 "        dil::Item& item() { return " << element_item(*root, "") << "; }\n"''', r'''                 "        void dil_set_index_(int i);\n";
            if (follows_model(*rep))
                o << "        void dil_row_changed_(uint64_t fields);\n";
            o << "        dil::Item& item() { return " << element_item(*root, "") << "; }\n"''')
p.rep(r'''            o << "    };\n"
                 "    std::vector<std::unique_ptr<" << cls << ">> rep"
              << rep->repeat_index << "_;\n";
        }
    }''', r'''            o << "    };\n"
                 "    dil::Copies<" << cls << "> rep" << rep->repeat_index << "_;\n";

            // v9: what a block following a model listens through, and for a
            // list that is not a property, its own copy of the rows.
            if (follows_model(*rep))
            {
                const std::string n = std::to_string(rep->repeat_index);
                o << "    dil::ModelQueue rep" << n << "_q_;\n";
                if (rep->model_kind == 'v')
                    o << "    dil::VecModel<" << row_type_cxx(*rep) << "> rep" << n << "_own_;\n";
                o << "    const " << row_type_cxx(*rep) << "& dil_row" << n << "_(int i) const\n"
                     "    {\n"
                     "        return dil::row_at(static_cast<const dil::Model<" << row_type_cxx(*rep)
                  << ">*>(rep" << n << "_q_.model()), i);\n"
                     "    }\n";
            }
        }
    }''')

# ---- component decl: resize/apply, model members ----
p.rep(r'''        for (const Element* rep : info.repeats)
            o << "    void dil_rep" << rep->repeat_index << "_resize_(int n, int from);\n";''', r'''        for (const Element* rep : info.repeats)
        {
            if (follows_model(*rep))
                o << "    void dil_rep" << rep->repeat_index << "_apply_();\n";
            else
                o << "    void dil_rep" << rep->repeat_index << "_resize_(int n, int from);\n";
        }
        if (any_follower(info))
            o << "    void dil_models_();   // the changes the models announced, applied\n";''')
p.rep(r'''        if (!c.props.empty())
            o << "\n    // property storage\n";
        for (const PropDecl& p : c.props)
            if (!p.is_alias)
                o << "    " << cxx_type(p.type) << " " << p.name << "_" << default_init(p.type) << ";\n";
''', r'''        if (!c.props.empty())
            o << "\n    // property storage\n";
        for (const PropDecl& p : c.props)
            if (!p.is_alias)
                o << "    " << cxx_type(p.type) << " " << p.name << "_" << default_init(p.type) << ";\n";

        // v9: a list a repeated block follows, seen as a model; what each
        // model<T> held when this component last looked; and each ListModel.
        for (const PropDecl& p : c.props)
            if (p.as_model && p.type.elem)
                o << "    dil::ListRef<" << cxx_type(*p.type.elem) << "> dil_list_" << p.name
                  << "_{ &" << p.name << "_ };\n";
        for (const PropDecl& p : c.props)
            if (p.rev_slot >= 0)
                o << "    const dil::ModelBase* seen_model_" << p.name << "_ = nullptr;\n"
                     "    uint32_t              seen_rev_" << p.name << "_   = 0;\n";
        for (const Element* e : info.elements)
            if (e->kind == "ListModel" && e->row_struct)
                o << "    dil::" << (e->list_mutated ? "VecModel<" : "ArrayModel<") << e->row_struct->cxx
                  << "> " << e->var << ";   // ListModel " << e->id
                  << (e->list_mutated ? ", changed by handlers" : ", as written") << "\n";
''')
p.save()
