"""v9 stage 5, slice A compiler: `SortFilterModel { model; sortBy; ascending;
filter }`, a model value of its own, compiled into a dil::SortFilter with a
compare function per row struct and the filter's reads as a slot."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

m = Patch('dil/runtime/dil_model.h')
m.rep(r'''// A model a component holds, as the pointer a model<T> value is.''', r'''// Three-way comparison, for the compare functions dilc writes for a
// SortFilterModel's rows.
template <class T>
int cmp3(const T& a, const T& b)
{
    return a < b ? -1 : (b < a ? 1 : 0);
}

// A model a component holds, as the pointer a model<T> value is.''')
m.save()

a = Patch('dil/compiler/dil_ast.h')
a.rep(r'''    std::string              row_struct_name;
    const StructDecl*        row_struct   = nullptr;''', r'''    std::string              row_struct_name;
    const StructDecl*        row_struct   = nullptr;

    // v9 stage 5: a SortFilterModel -- its rows' type, the list property it
    // follows when that is its source, the function that filters, the key a
    // literal sortBy names (-1 none, -2 worked out while running), its three
    // slots (source, sort, filter), and how far resolving it has got.
    Type             sf_row;
    PropDecl*        sf_list   = nullptr;
    const FuncDecl*  sf_filter = nullptr;
    int              sf_key    = -1;
    int              sf_slot[3] = { -1, -1, -1 };
    int              sf_state  = 0;''')
a.save()

h = Patch('dil/compiler/dil_sema.h')
h.rep(r'''    bool is_created   = false;   // v9: what was created into a container, elem: polled''', r'''    bool is_created   = false;   // v9: what was created into a container, elem: polled
    char sf_what      = 0;       // v9: a SortFilterModel's (elem) 'm' source, 's' sort, 'f' filter''')
h.save()

s = Patch('dil/compiler/dil_sema.cpp')
# a pseudo element with an id
s.rep(r'''            else if (e->kind == "ListModel" || e->kind == "ListElement")
            {''', r'''            else if (e->kind == "SortFilterModel")
            {
                if (!e->parent)
                    d_.error(e->loc, "a component cannot be a SortFilterModel; write one inside it");
                if (e->owning_repeat)
                    d_.error(e->loc, "a SortFilterModel inside a repeated block would be one per copy; "
                                     "write it outside the block");
                if (e->id.empty())
                    d_.error(e->loc, "a SortFilterModel needs an id, which is how a view names it");
                if (!e->children.empty())
                    d_.error(e->children[0]->loc, "a SortFilterModel holds no elements");
                e->pseudo = true;
            }
            else if (e->kind == "ListModel" || e->kind == "ListElement")
            {''')
# its slots, beside the ListModels'
s.rep(r'''        // v9 stage 3: what DIL creates into each container, and a source slot
        // for each container whose count or children something reads.
        creations(c, info);''', r'''        // v9 stage 5: a SortFilterModel's revision, and its source, sort and
        // filter, each worked out as a binding is.
        for (Element* e : info.elements)
        {
            if (e->kind != "SortFilterModel")
                continue;
            Slot rev;
            rev.index        = (int)info.slots.size();
            rev.is_model_rev = true;
            rev.elem         = e;
            e->list_rev_slot = rev.index;
            info.slots.push_back(std::move(rev));
            for (int k = 0; k < 3; ++k)
            {
                Slot sl;
                sl.index      = (int)info.slots.size();
                sl.sf_what    = "msf"[k];
                sl.elem       = e;
                e->sf_slot[k] = sl.index;
                info.slots.push_back(std::move(sl));
            }
        }

        // v9 stage 3: what DIL creates into each container, and a source slot
        // for each container whose count or children something reads.
        creations(c, info);''')
s.rep(r'''        // The range. Reading anything here changes how many instances exist, so
        // it feeds the count slot.
        for (Element* rep : info.repeats)
        {''', r'''        // v9 stage 5: what each SortFilterModel follows, before a block reads one.
        for (Element* e : info.elements)
            if (e->kind == "SortFilterModel")
                sort_filter(c, info, *e);

        // The range. Reading anything here changes how many instances exist, so
        // it feeds the count slot.
        for (Element* rep : info.repeats)
        {''')
s.rep(r'''        fns_.assign(c.funcs.size(), FnInfo());
        for (size_t i = 0; i < c.funcs.size(); ++i)
            function(c, info, (int)i);
        close_functions(c);''', r'''        fns_.assign(c.funcs.size(), FnInfo());
        for (size_t i = 0; i < c.funcs.size(); ++i)
            function(c, info, (int)i);
        close_functions(c);

        // v9 stage 5: a SortFilterModel filters again whenever what its filter
        // function reads changes.
        for (Element* e : info.elements)
        {
            if (e->kind != "SortFilterModel" || !e->sf_filter || e->sf_slot[2] < 0)
                continue;
            const size_t fi = (size_t)(e->sf_filter - &c.funcs[0]);
            if (fi >= fns_.size())
                continue;
            if (!fns_[fi].all_writes.empty())
                d_.error(e->loc, "'" + e->sf_filter->name + "' " + fns_[fi].all_writes +
                                 ", so it cannot filter; a filter only reads");
            merge(info.slots[(size_t)e->sf_slot[2]], fns_[fi].all);
        }''')
# checking one
s.rep(r'''    // `section.property: "group"`, `section.criteria: ViewSection.FirstCharacter`,''', r'''    // A SortFilterModel's model, sortBy, ascending and filter, checked once,
    // before anything reads it -- another SortFilterModel included.
    void sort_filter(Component& c, Info& info, Element& sf)
    {
        if (sf.sf_state == 2)
            return;
        if (sf.sf_state == 1)
        {
            d_.error(sf.loc, "'" + sf.id + "' is its own model, through another SortFilterModel");
            return;
        }
        sf.sf_state = 1;
        Assignment* model = nullptr;
        Assignment* sort  = nullptr;
        Assignment* asc   = nullptr;
        Assignment* filt  = nullptr;
        for (Assignment& a : sf.props)
        {
            if (a.name == "model")          model = &a;
            else if (a.name == "sortBy")    sort  = &a;
            else if (a.name == "ascending") asc   = &a;
            else if (a.name == "filter")    filt  = &a;
            else
                d_.error(a.loc, "a SortFilterModel takes model, sortBy, ascending and filter; not '" +
                                a.name + "'");
        }
        for (const Handler& hd : sf.handlers)
            d_.error(hd.loc, "a SortFilterModel has no handlers");

        Env env;
        env.comp = &c;
        env.info = &info;
        env.elem = sf.parent;

        if (!model || !model->value)
            d_.error(sf.loc, "a SortFilterModel needs a model: a model<T>, a ListModel, a list "
                             "property or another SortFilterModel");
        else
        {
            Slot tmp;
            env.slot = &tmp;
            const Type t = check(*model->value, env, Type::Unknown);
            const Expr& v = *model->value;
            if (t.kind == TypeKind::Model && t.elem)
                sf.sf_row = *t.elem;
            else if (t.kind == TypeKind::List && t.elem && v.ref == Ref::Prop && v.prop_index >= 0)
            {
                // A list property, followed exactly, as a block follows one.
                PropDecl& p  = c.props[(size_t)v.prop_index];
                p.as_model   = true;
                sf.sf_list   = &p;
                sf.sf_row    = *t.elem;
            }
            else if (t.kind != TypeKind::Unknown)
                d_.error(v.loc, "a SortFilterModel's model is a model<T>, a ListModel, a list property "
                                "or another SortFilterModel, not " + type_name(t));
            info.slots[(size_t)sf.sf_slot[0]].deps = std::move(tmp.deps);
        }

        const StructDecl* st = sf.sf_row.kind == TypeKind::Struct ? sf.sf_row.st : nullptr;
        Slot tmp;
        env.slot = &tmp;
        if (sort && sort->value)
        {
            const Type t = check(*sort->value, env, Type::String);
            require_assignable(t, Type::String, sort->value->loc, "'sortBy'");
            if (!st)
                d_.error(sort->value->loc, "sortBy names a field of the rows, and these rows have none");
            else if (sort->value->kind == ExprKind::StringLit)
            {
                const std::string& n = sort->value->text;
                sf.sf_key = -1;
                if (!n.empty())
                {
                    for (size_t i = 0; i < st->fields.size(); ++i)
                        if (st->fields[i].name == n)
                            sf.sf_key = (int)i;
                    if (sf.sf_key < 0)
                        d_.error(sort->value->loc, "'" + n + "' is not a field of " + st->name);
                    else if (!sortable(st->fields[(size_t)sf.sf_key].type))
                        d_.error(sort->value->loc, "'" + n + "' is " +
                                                   type_name(st->fields[(size_t)sf.sf_key].type) +
                                                   ", which does not sort; sort by a number, a string, "
                                                   "a bool or an enum");
                }
            }
            else
                sf.sf_key = -2;   // a field named while running
        }
        if (asc && asc->value)
        {
            const Type t = check(*asc->value, env, Type::Bool);
            require_assignable(t, Type::Bool, asc->value->loc, "'ascending'");
        }
        info.slots[(size_t)sf.sf_slot[1]].deps = std::move(tmp.deps);

        if (filt && filt->value)
        {
            const Expr& v = *filt->value;
            const FuncDecl* fn = v.kind == ExprKind::Ident ? find_func(c, v.text) : nullptr;
            if (!fn)
                d_.error(v.loc, "a SortFilterModel's filter is a function of this component, taking a "
                                "row and returning bool, as in filter: adults");
            else if (fn->params.size() != 1 || fn->ret != Type::Bool ||
                     (sf.sf_row.kind != TypeKind::Unknown && fn->params[0].type != sf.sf_row))
                d_.error(v.loc, "'" + fn->name + "' filters rows of " + type_name(sf.sf_row) +
                                ": it takes one, as in function " + fn->name + "(row: " +
                                type_name(sf.sf_row) + ") -> bool");
            else
                sf.sf_filter = fn;
        }
        sf.sf_state = 2;
    }

    static bool sortable(const Type& t)
    {
        return t.kind == TypeKind::Int || t.kind == TypeKind::Real || t.kind == TypeKind::Bool ||
               t.kind == TypeKind::String || t.kind == TypeKind::Enum;
    }

    // A SortFilterModel by its id, as a value.
    Type sort_filter_value(Expr& e, Element& sf, Env& env)
    {
        if (env.comp && env.info)
            sort_filter(*env.comp, *env.info, sf);
        e.ref      = Ref::ModelElem;
        e.ref_elem = &sf;
        if (sf.sf_row.kind == TypeKind::Unknown)
            return e.type = Type::Unknown;
        return e.type = Type::model_of(sf.sf_row);
    }

    // `section.property: "group"`, `section.criteria: ViewSection.FirstCharacter`,''')
s.rep(r'''        // A ListModel by its id, as a value: a Repeater's model.
        if (env.info)
            if (Element* lm = find_id(*env.info, e.text, env.elem))
                if (lm->kind == "ListModel")
                    return list_model_value(e, *lm, env);''', r'''        // A ListModel by its id, as a value: a Repeater's model. A
        // SortFilterModel too.
        if (env.info)
            if (Element* lm = find_id(*env.info, e.text, env.elem))
            {
                if (lm->kind == "ListModel")
                    return list_model_value(e, *lm, env);
                if (lm->kind == "SortFilterModel")
                    return sort_filter_value(e, *lm, env);
            }''')
s.rep(r'''            if (Element* lm = find_id(*env.info, base.text, env.elem))
                if (lm->kind == "ListModel")
                {''', r'''            if (Element* lm = find_id(*env.info, base.text, env.elem))
                if (lm->kind == "SortFilterModel")
                {
                    if (e.text != "count")
                    {
                        d_.error(e.loc, "a SortFilterModel has count, get(i), mapToSource(i) and "
                                        "mapFromSource(i); not '" + e.text + "'");
                        return e.type = Type::Unknown;
                    }
                    sort_filter_value(base, *lm, env);
                    return model_count(e, env);
                }
            if (Element* lm = find_id(*env.info, base.text, env.elem))
                if (lm->kind == "ListModel")
                {''')
s.rep(r'''        if (on.kind == "ListModel")
            return list_model_method(e, on, env);''', r'''        if (on.kind == "ListModel")
            return list_model_method(e, on, env);
        if (on.kind == "SortFilterModel")
        {
            sort_filter_value(*e.object, on, env);
            if (e.text == "get")
            {
                if (on.sf_row.kind == TypeKind::Unknown)
                {
                    check_args(e, env, nullptr);
                    return e.type = Type::Unknown;
                }
                return model_get(e, env, on.sf_row);
            }
            if (e.text == "mapToSource" || e.text == "mapFromSource")
            {
                e.callee   = Callee::ElementMethod;
                e.ref_elem = &on;
                e.ref_what = 'S';
                std::vector<Param> ps(1);
                ps[0].name = "index";
                ps[0].type = Type::Int;
                check_args(e, env, &ps);
                if (env.slot && on.list_rev_slot >= 0)
                    env.slot->deps.push_back(on.list_rev_slot);
                return e.type = Type::Int;
            }
            d_.error(e.loc, "a SortFilterModel has get(i), mapToSource(i) and mapFromSource(i); not '" +
                            e.text + "'");
            check_args(e, env, nullptr);
            return e.type = Type::Unknown;
        }''')
s.rep(r'''        if (s.is_created) return "what was created into " + element_name(*s.elem);''', r'''        if (s.is_created) return "what was created into " + element_name(*s.elem);
        if (s.sf_what)    return std::string(s.sf_what == 'm' ? "the model of " : s.sf_what == 's'
                                                               ? "the order of " : "the filter of ") +
                                 element_name(*s.elem);''')
s.rep(r'''        for (const Slot& s : info.slots)
            c.has_scroll = c.has_scroll || s.is_scroll || s.is_enabled || s.is_poll ||
                           (s.is_model_rev && s.prop);''', r'''        for (const Slot& s : info.slots)
            c.has_scroll = c.has_scroll || s.is_scroll || s.is_enabled || s.is_poll ||
                           (s.is_model_rev && (s.prop || (s.elem && s.elem->kind == "SortFilterModel")));''')
s.save()

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''bool has_scroll(const Info& info)
{
    for (const Slot& s : info.slots)
        if (s.is_scroll || s.is_enabled || s.is_poll || (s.is_model_rev && s.prop))
            return true;
    return false;
}''', r'''bool has_scroll(const Info& info)
{
    for (const Slot& s : info.slots)
        if (s.is_scroll || s.is_enabled || s.is_poll ||
            (s.is_model_rev && (s.prop || (s.elem && s.elem->kind == "SortFilterModel"))))
            return true;
    return false;
}''')
e.rep(r'''        for (const Element* e : info.elements)
            if (e->kind == "ListModel" && e->row_struct)
                return true;
        for (const Element* rep : info.repeats)
            if (follows_model(*rep))
                return true;
        return false;
    }''', r'''        for (const Element* e : info.elements)
            if ((e->kind == "ListModel" && e->row_struct) || e->kind == "SortFilterModel")
                return true;
        for (const Element* rep : info.repeats)
            if (follows_model(*rep))
                return true;
        return false;
    }''')
# members
e.rep(r'''        for (const Element* e : info.elements)
            if (e->kind == "ListModel" && e->row_struct)
                o << "    dil::" << (e->list_mutated ? "VecModel<" : "ArrayModel<") << e->row_struct->cxx
                  << "> " << e->var << ";   // ListModel " << e->id
                  << (e->list_mutated ? ", changed by handlers" : ", as written") << "\n";''', r'''        for (const Element* e : info.elements)
            if (e->kind == "ListModel" && e->row_struct)
                o << "    dil::" << (e->list_mutated ? "VecModel<" : "ArrayModel<") << e->row_struct->cxx
                  << "> " << e->var << ";   // ListModel " << e->id
                  << (e->list_mutated ? ", changed by handlers" : ", as written") << "\n";
        // After the ListModels, so it goes before what it follows.
        for (const Element* e : info.elements)
            if (e->kind == "SortFilterModel" && e->sf_row.kind != TypeKind::Unknown)
            {
                o << "    dil::SortFilter<" << cxx_type(e->sf_row) << "> " << e->var
                  << ";   // SortFilterModel " << e->id << "\n"
                     "    uint32_t seen_rev_" << e->var << " = 0;\n";
                if (e->sf_filter)
                    o << "    static bool dil_keep" << e->index << "_(void* self_, const "
                      << cxx_type(e->sf_row) << "& row_);\n";
            }''')
# polling its revision
e.rep(r'''    void poll_models(std::ostringstream& o, const Info& info, const char* moved = nullptr) const
    {
        const std::string g = info.comp->name + "_g";''', r'''    void poll_models(std::ostringstream& o, const Info& info, const char* moved = nullptr) const
    {
        const std::string g = info.comp->name + "_g";
        for (const Element* e : info.elements)
        {
            if (e->kind != "SortFilterModel" || e->sf_row.kind == TypeKind::Unknown || e->list_rev_slot < 0)
                continue;
            o << "    if (" << e->var << ".revision() != seen_rev_" << e->var << ")\n    {\n"
                 "        seen_rev_" << e->var << " = " << e->var << ".revision();\n"
                 "        dirty_.or_mask(" << g << "::kMasks[" << g << "::"
              << slot_id(info.slots[(size_t)e->list_rev_slot]) << "]);\n";
            if (moved)
                o << "        " << moved << " = true;\n";
            o << "    }\n";
        }''')
# its three slots
e.rep(r'''        if (s.is_scale || s.is_bounds || s.is_scroll || s.source || s.is_global || s.is_index ||
            s.is_state_set || s.is_enabled || s.is_poll || s.is_motion || s.is_row ||
            s.is_model_rev || s.is_created)
            return std::string();''', r'''        if (s.is_scale || s.is_bounds || s.is_scroll || s.source || s.is_global || s.is_index ||
            s.is_state_set || s.is_enabled || s.is_poll || s.is_motion || s.is_row ||
            s.is_model_rev || s.is_created)
            return std::string();

        // v9 stage 5: a SortFilterModel's source, order and filter.
        if (s.sf_what)
        {
            const Element&    sf = *s.elem;
            const std::string v  = member.out() + sf.var;
            if (sf.sf_row.kind == TypeKind::Unknown)
                return std::string();
            if (s.sf_what == 'm')
            {
                if (sf.sf_list)
                    return v + ".set_source(&" + member.out() + "dil_list_" + sf.sf_list->name + "_);";
                const Assignment* a = assignment_of(sf, "model");
                return a && a->value ? v + ".set_source(" + ex(*a->value, member) + ");" : std::string();
            }
            if (s.sf_what == 's')
            {
                const Assignment* by  = assignment_of(sf, "sortBy");
                const Assignment* asc = assignment_of(sf, "ascending");
                std::string key = std::to_string(sf.sf_key);
                if (sf.sf_key == -2 && by && by->value)
                    key = "dil_key_" + cmp_name(sf) + "(" + ex(*by->value, member) + ")";
                const std::string up = asc && asc->value ? ex(*asc->value, member) : std::string("true");
                return v + ".set_sort(" + key + ", " + up + ");";
            }
            return sf.sf_filter ? v + ".refilter();" : std::string();
        }''')
e.rep(r'''        if (s.is_created)
            return "S_created_" + s.elem->var;''', r'''        if (s.is_created)
            return "S_created_" + s.elem->var;
        if (s.sf_what)
            return std::string("S_sf") + s.sf_what + "_" + s.elem->var;''')
e.rep(r'''        if (s.is_created) return elem + " (created)";''', r'''        if (s.is_created) return elem + " (created)";
        if (s.sf_what)    return elem + (s.sf_what == 'm' ? ".model" : s.sf_what == 's' ? ".sortBy" : ".filter");''')
e.rep(r'''        else if (s.is_created) d = "what was created into " + s.elem->var;''', r'''        else if (s.is_created) d = "what was created into " + s.elem->var;
        else if (s.sf_what) d = std::string(s.sf_what == 'm' ? "the model of " : s.sf_what == 's'
                                            ? "the order of " : "the filter of ") + s.elem->var;''')
# mapToSource / mapFromSource
e.rep(r'''            // A ListView's. Positions in dp, as bindings write them.
            if (e.ref_what == 'V')''', r'''            // A SortFilterModel's.
            if (e.ref_what == 'S')
                return k.of(e.ref_elem) + e.ref_elem->var +
                       (e.text == "mapToSource" ? ".map_to_source(" : ".map_from_source(") + args + ")";

            // A ListView's. Positions in dp, as bindings write them.
            if (e.ref_what == 'V')''')
# the compare, key and filter functions, and the constructor's wiring
e.rep(r'''    // v9 stage 4: what a view gets for its block's copies.''', r'''    // v9 stage 5: what a SortFilterModel's row struct compares by, per
    // component: its sortable fields, numbered as the struct declares them.
    static std::string cmp_name(const Element& sf)
    {
        return sf.sf_row.kind == TypeKind::Struct ? mangle(sf.sf_row) : std::string("row");
    }

    void sort_filter_defs(std::ostringstream& o, const Info& info) const
    {
        const Component& c = *info.comp;
        std::vector<std::string> done;
        for (const Element* sf : info.elements)
        {
            if (sf->kind != "SortFilterModel" || sf->sf_row.kind == TypeKind::Unknown)
                continue;
            const std::string row = cxx_type(sf->sf_row);
            const std::string nm  = cmp_name(*sf);
            if (std::find(done.begin(), done.end(), nm) == done.end() && sf->sf_row.st)
            {
                done.push_back(nm);
                o << "\n// " << sf->sf_row.name << "'s fields, as a SortFilterModel compares them.\n"
                     "static int dil_cmp_" << nm << "(const " << row << "& a_, const " << row
                  << "& b_, int key_)\n{\n    switch (key_)\n    {\n";
                const auto& fs = sf->sf_row.st->fields;
                for (size_t i = 0; i < fs.size(); ++i)
                {
                    const TypeKind k = fs[i].type.kind;
                    if (k == TypeKind::Int || k == TypeKind::Real || k == TypeKind::Bool ||
                        k == TypeKind::String || k == TypeKind::Enum)
                        o << "    case " << i << ": return dil::cmp3(a_." << fs[i].cxx << ", b_." << fs[i].cxx
                          << ");\n";
                }
                o << "    default: return 0;\n    }\n}\n"
                     "\n[[maybe_unused]] static int dil_key_" << nm << "(const std::string& n_)\n{\n";
                for (size_t i = 0; i < fs.size(); ++i)
                    o << "    if (n_ == " << cxx_string(fs[i].name) << ")\n        return " << i << ";\n";
                o << "    return -1;\n}\n";
            }
            if (sf->sf_filter)
            {
                o << "\nbool " << c.name << "::dil_keep" << sf->index << "_(void* self_, const " << row
                  << "& row_)\n{\n"
                     "    " << c.name << "& self = *static_cast<" << c.name << "*>(self_);\n";
                if (sf->sf_filter->uses_ctx)
                    o << "    const dil::Ctx no_frame_{};\n"
                         "    const dil::Ctx& c = self.ctx_ ? *self.ctx_ : no_frame_;\n"
                         "    return self.fn_" << sf->sf_filter->name << "(c, row_);\n}\n";
                else
                    o << "    return self.fn_" << sf->sf_filter->name << "(row_);\n}\n";
            }
        }
    }

    // v9 stage 4: what a view gets for its block's copies.''')
e.save()
print('ok')
