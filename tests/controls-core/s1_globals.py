"""v10 stage 1: bindings in globals, bare names inside a global's own
bindings, and handlers writing globals."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patchlib import Patch

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')
C = os.path.join(ROOT, 'dil', 'compiler')

# ---------------------------------------------------------------- AST
p = Patch(os.path.join(C, 'dil_ast.h'))
p.rep(r'''// `global Theme { property color accent: "#7a5af0" }` at file scope: one static
// instance per UI, readable from any component and settable from C++. Its
// properties hold plain values -- a binding between two globals would need an
// order to evaluate them in, which is v10's problem, with themes.
struct GlobalDecl
{
    Loc                   loc;
    std::string           name;
    std::vector<PropDecl> props;
    bool                  imported = false;
};''', r'''// `global Theme { property color accent: "#7a5af0" }` at file scope: one static
// instance per UI, readable from any component and settable from C++ and from
// handlers. Since v10 a property may be bound to others, of this global or of
// another one (`property color window: dark ? "#111" : "#fff"`): it is then
// derived, has no setter, and is recomputed when it is next read after one of
// its inputs changed. A cycle is a compile error.
struct GlobalDecl
{
    Loc                   loc;
    std::string           name;
    std::vector<PropDecl> props;
    bool                  imported = false;

    // Filled in by sema: per property, the global properties its binding reads,
    // in the order it first reads them. Empty for a constant.
    std::vector<std::vector<std::pair<const GlobalDecl*, int>>> inputs;
};''')
p.rep(r'''    DelegateGroup, // `DelegateModel.in<Group> = v` in a delegate: elem the block, group_bit
};''', r'''    DelegateGroup, // `DelegateModel.in<Group> = v` in a delegate: elem the block, group_bit
    Global,     // v10: `Theme.dark = v`: global, prop
};''')
p.rep(r'''    int             group_bit = -1;    // Target::DelegateGroup
''', r'''    int             group_bit = -1;    // Target::DelegateGroup
    const GlobalDecl* global = nullptr;  // Target::Global
''')
p.save()

# ---------------------------------------------------------------- sema
p = Patch(os.path.join(C, 'dil_sema.cpp'))
p.rep(r'''    bool*                     view_read = nullptr;   // where ViewTransition.* may be read:
                                                     // set once it is, through every copy
''', r'''    bool*                     view_read = nullptr;   // where ViewTransition.* may be read:
                                                     // set once it is, through every copy

    // v10: a global's own binding. Its sibling properties are in scope by their
    // bare names, and every global property it reads is recorded here.
    GlobalDecl*                                         global_self  = nullptr;
    std::vector<std::pair<const GlobalDecl*, int>>*     global_reads = nullptr;
''')

p.rep(r'''        // A global's initialiser is a plain value: a constant, evaluated once
        // when the program starts, with nothing to read it from.
        for (GlobalDecl& g : f.globals)
            for (PropDecl& p : g.props)
            {
                if (!p.init)
                    continue;
                Env env;
                Slot sink;
                env.slot = &sink;
                const Type got = check_constant(*p.init, env, p.type);
                require_assignable(got, p.type, p.init->loc, "property '" + p.name + "'");
                reject_percent(*p.init);
                if (!sink.deps.empty() || !sink.geo_reads.empty() || !sink.prop_reads.empty() ||
                    !sink.implicit_reads.empty())
                    d_.error(p.init->loc, "a global's initial value must be a constant; '" +
                                          p.name + "' reads something else");
            }
    }''', r'''        // A global's initialiser is a constant, evaluated once when the program
        // starts -- or, since v10, a binding over other global properties,
        // which makes the property derived.
        for (GlobalDecl& g : f.globals)
        {
            g.inputs.assign(g.props.size(), {});
            for (size_t i = 0; i < g.props.size(); ++i)
            {
                PropDecl& p = g.props[i];
                if (!p.init)
                    continue;
                Env env;
                Slot sink;
                env.slot         = &sink;
                env.global_self  = &g;
                env.global_reads = &g.inputs[i];
                const Type got = check_constant(*p.init, env, p.type);
                require_assignable(got, p.type, p.init->loc, "property '" + p.name + "'");
                reject_percent(*p.init);
                if (!sink.deps.empty() || !sink.geo_reads.empty() || !sink.prop_reads.empty() ||
                    !sink.implicit_reads.empty())
                    d_.error(p.init->loc, "a global's binding can read only global properties; '" +
                                          p.name + "' reads something else");
                p.derived = !g.inputs[i].empty();
            }
        }

        // A derived global property is worked out from its inputs whenever it
        // is read after one of them changed, so the inputs cannot lead back to
        // it.
        for (GlobalDecl& g : f.globals)
            for (size_t i = 0; i < g.props.size(); ++i)
            {
                std::vector<std::pair<const GlobalDecl*, int>> path;
                if (global_cycle(g, (int)i, &g, (int)i, path))
                {
                    std::string chain = g.name + "." + g.props[i].name;
                    for (const auto& step : path)
                        chain += " -> " + step.first->name + "." +
                                 step.first->props[(size_t)step.second].name;
                    d_.error(g.props[i].loc, "global bindings form a cycle: " + chain);
                    return;
                }
            }
    }

    // Whether following `from`'s inputs reaches `target`.
    static bool global_cycle(const GlobalDecl& from, int prop, const GlobalDecl* target, int tprop,
                             std::vector<std::pair<const GlobalDecl*, int>>& path)
    {
        if (path.size() > 64 || (size_t)prop >= from.inputs.size())
            return false;
        for (const auto& in : from.inputs[(size_t)prop])
        {
            path.push_back(in);
            if (in.first == target && in.second == tprop)
                return true;
            if (global_cycle(*in.first, in.second, target, tprop, path))
                return true;
            path.pop_back();
        }
        return false;
    }''')

p.rep(r'''            // No component in scope means this is a global's own initial value,
            // which has to be a constant: two globals computing from each other
            // would need an order to be evaluated in.
            if (!env.comp)
            {
                d_.error(e.loc, "a global's initial value must be a constant, and '" + g.name +
                                "." + p.name + "' is another global");
                return e.type = Type::Unknown;
            }''', r'''            // No component in scope means this is a global's own binding,
            // which records what it reads.
            if (!env.comp)
            {
                if (!env.global_reads)
                {
                    d_.error(e.loc, "'" + g.name + "." + p.name + "' cannot be read here");
                    return e.type = Type::Unknown;
                }
                note_global_read(env, g, (int)i);
                e.ref        = Ref::Global;
                e.global     = &g;
                e.prop_index = (int)i;
                return e.type = p.type;
            }''')

p.rep(r'''    // The slot standing for one global property inside this component, created
    // the first time something reads it.''', r'''    static void note_global_read(Env& env, const GlobalDecl& g, int prop)
    {
        for (const auto& in : *env.global_reads)
            if (in.first == &g && in.second == prop)
                return;
        env.global_reads->push_back({ &g, prop });
    }

    // The slot standing for one global property inside this component, created
    // the first time something reads it.''')

# Bare names in a global's own binding.
p.rep(r'''        if (env.params)
            for (size_t i = 0; i < env.params->size(); ++i)
                if ((*env.params)[i].name == e.text)
                {
                    if (env.func)
                        env.func->param_used[i] = 1;
                    e.ref = Ref::Param;
                    return e.type = (*env.params)[i].type;
                }
''', r'''        if (env.params)
            for (size_t i = 0; i < env.params->size(); ++i)
                if ((*env.params)[i].name == e.text)
                {
                    if (env.func)
                        env.func->param_used[i] = 1;
                    e.ref = Ref::Param;
                    return e.type = (*env.params)[i].type;
                }

        // v10: a sibling property, inside a global's own binding.
        if (env.global_self && env.global_reads)
            for (size_t i = 0; i < env.global_self->props.size(); ++i)
                if (env.global_self->props[i].name == e.text)
                {
                    note_global_read(env, *env.global_self, (int)i);
                    e.ref        = Ref::Global;
                    e.global     = env.global_self;
                    e.prop_index = (int)i;
                    return e.type = env.global_self->props[i].type;
                }
''')

# Writes: `Theme.dark = v`.
p.rep(r'''            else if (q == env.comp->name || (!root->id.empty() && q == root->id))
            {
                on = root;
            }
            else if (!(on = find_id(*env.info, q, env.elem)))
            {
                d_.error(t.a[0]->loc, "no element with id '" + q + "'");
                return;
            }''', r'''            else if (q == env.comp->name || (!root->id.empty() && q == root->id))
            {
                on = root;
            }
            else if (GlobalDecl* g = find_global(q))
            {
                global_assignment(s, env, *g, name, t.loc);
                return;
            }
            else if (!(on = find_id(*env.info, q, env.elem)))
            {
                d_.error(t.a[0]->loc, "no element with id '" + q + "'");
                return;
            }''')

p.rep(r'''    void wrote(Env& env, const std::string& what)
    {''', r'''    // v10: a handler setting a global property, as C++ does with its setter.
    void global_assignment(Stmt& s, Env& env, GlobalDecl& g, const std::string& name, Loc loc)
    {
        for (PropDecl& p : g.props)
        {
            if (p.name != name)
                continue;
            if (p.derived)
            {
                d_.error(loc, "'" + g.name + "." + name + "' is computed from other global "
                              "properties, so it cannot be assigned");
                return;
            }
            s.tgt    = Target::Global;
            s.global = &g;
            s.prop   = &p;
            wrote(env, "assigns '" + g.name + "." + name + "'");
            const Type got = check(*s.value, env, p.type);
            reject_percent(*s.value);
            require_assignable(got, p.type, s.value->loc, "'" + g.name + "." + name + "'");
            return;
        }
        d_.error(loc, "global '" + g.name + "' has no property '" + name + "'");
    }

    void wrote(Env& env, const std::string& what)
    {''')
p.save()

# ---------------------------------------------------------------- emit
p = Patch(os.path.join(C, 'dil_emit.cpp'))
p.rep(r'''        case Target::Prop:
            o << in << k.out() << "set_" << s.prop->name << "(" << ex(*s.value, plain) << ");\n";
            return;
''', r'''        case Target::Prop:
            o << in << k.out() << "set_" << s.prop->name << "(" << ex(*s.value, plain) << ");\n";
            return;

        case Target::Global:
            o << in << s.global->name << "::set_" << s.prop->name << "(" << ex(*s.value, plain) << ");\n";
            return;
''')

p.rep(r'''    // One static instance per global, with a version counter per property. A
    // component that reads one compares the version once a frame, in sync(), and
    // dirties exactly the bindings that read that property -- so a global costs
    // one comparison per property actually read, and nothing else.
    void global_decls(std::ostringstream& o) const
    {
        for (const GlobalDecl* gp : own_globals_)
        {
            const GlobalDecl& g = *gp;
            o << "\n// global " << g.name << ", from " << opt_.source_name << ".\n"
                 "class " << g.name << "\n{\npublic:\n";
            for (const PropDecl& p : g.props)
            {
                const std::string ret = type_is_heavy(p.type) ? "const " + cxx_type(p.type) + "&"
                                                              : cxx_type(p.type);
                o << "    static " << ret << " " << p.name << "() { return " << p.name << "_; }\n"
                     "    static void set_" << p.name << "(" << cxx_param(p.type) << " v);\n"
                     "    // Bumped on every real change; a component compares it once a frame.\n"
                     "    static uint32_t " << p.name << "_version() { return " << p.name << "_ver_; }\n";
            }
            o << "\nprivate:\n";
            for (const PropDecl& p : g.props)
                o << "    static " << cxx_type(p.type) << " " << p.name << "_;\n"
                     "    static uint32_t " << p.name << "_ver_;\n";
            o << "};\n";
        }
    }''', r'''    // One static instance per global, with a version counter per property. A
    // component that reads one compares the version once a frame, in sync(), and
    // dirties exactly the bindings that read that property -- so a global costs
    // one comparison per property actually read, and nothing else.
    //
    // v10: a derived property is recomputed when it is read -- its value or its
    // version -- after the version of one of its inputs moved. Its version is
    // bumped only when the value really changed, so a component reading it is
    // dirtied exactly as for a plain one. Nothing depends on the order the
    // statics are initialised in.
    void global_decls(std::ostringstream& o) const
    {
        for (const GlobalDecl* gp : own_globals_)
        {
            const GlobalDecl& g = *gp;
            o << "\n// global " << g.name << ", from " << opt_.source_name << ".\n"
                 "class " << g.name << "\n{\npublic:\n";
            for (const PropDecl& p : g.props)
            {
                const std::string ret = type_is_heavy(p.type) ? "const " + cxx_type(p.type) + "&"
                                                              : cxx_type(p.type);
                if (p.derived)
                {
                    o << "    // computed from other global properties: no setter.\n"
                         "    static " << ret << " " << p.name << "();\n"
                         "    static uint32_t " << p.name << "_version();\n";
                    continue;
                }
                o << "    static " << ret << " " << p.name << "() { return " << p.name << "_; }\n"
                     "    static void set_" << p.name << "(" << cxx_param(p.type) << " v);\n"
                     "    // Bumped on every real change; a component compares it once a frame.\n"
                     "    static uint32_t " << p.name << "_version() { return " << p.name << "_ver_; }\n";
            }
            o << "\nprivate:\n";
            for (size_t i = 0; i < g.props.size(); ++i)
            {
                const PropDecl& p = g.props[i];
                o << "    static " << cxx_type(p.type) << " " << p.name << "_;\n"
                     "    static uint32_t " << p.name << "_ver_;\n";
                if (p.derived)
                    o << "    static uint32_t " << p.name << "_seen_[" << g.inputs[i].size() << "];\n"
                         "    static bool     " << p.name << "_ready_;\n"
                         "    static void     refresh_" << p.name << "_();\n";
            }
            o << "};\n";
        }
    }''')

p.rep(r'''            for (const PropDecl& p : g.props)
                o << "\nvoid " << g.name << "::set_" << p.name << "(" << cxx_param(p.type) << " v)\n{\n"
                     "    if (" << p.name << "_ == v)\n        return;\n"
                     "    " << p.name << "_ = v;\n"
                     "    ++" << p.name << "_ver_;\n}\n";
        }
    }''', r'''            for (size_t i = 0; i < g.props.size(); ++i)
            {
                const PropDecl& p = g.props[i];
                if (p.derived)
                {
                    const auto&       ins = g.inputs[i];
                    const std::string ret = type_is_heavy(p.type) ? "const " + cxx_type(p.type) + "&"
                                                                  : cxx_type(p.type);
                    o << "uint32_t " << g.name << "::" << p.name << "_seen_[" << ins.size() << "] = {};\n"
                         "bool     " << g.name << "::" << p.name << "_ready_ = false;\n"
                         "\nvoid " << g.name << "::refresh_" << p.name << "_()\n{\n";
                    for (size_t k = 0; k < ins.size(); ++k)
                        o << "    const uint32_t v" << k << "_ = " << ins[k].first->name << "::"
                          << ins[k].first->props[(size_t)ins[k].second].name << "_version();\n";
                    o << "    if (" << p.name << "_ready_";
                    for (size_t k = 0; k < ins.size(); ++k)
                        o << " && " << p.name << "_seen_[" << k << "] == v" << k << "_";
                    o << ")\n        return;\n";
                    for (size_t k = 0; k < ins.size(); ++k)
                        o << "    " << p.name << "_seen_[" << k << "] = v" << k << "_;\n";
                    o << "    " << cxx_type(p.type) << " n_ = " << ex(*p.init, Ek{}) << ";\n"
                         "    const bool was_ = " << p.name << "_ready_;\n"
                         "    " << p.name << "_ready_ = true;\n"
                         "    if (was_ && " << p.name << "_ == n_)\n        return;\n"
                         "    " << p.name << "_ = n_;\n"
                         "    if (was_)\n        ++" << p.name << "_ver_;\n}\n"
                         "\n" << ret << " " << g.name << "::" << p.name << "()\n{\n"
                         "    refresh_" << p.name << "_();\n"
                         "    return " << p.name << "_;\n}\n"
                         "\nuint32_t " << g.name << "::" << p.name << "_version()\n{\n"
                         "    refresh_" << p.name << "_();\n"
                         "    return " << p.name << "_ver_;\n}\n";
                    continue;
                }
                o << "\nvoid " << g.name << "::set_" << p.name << "(" << cxx_param(p.type) << " v)\n{\n"
                     "    if (" << p.name << "_ == v)\n        return;\n"
                     "    " << p.name << "_ = v;\n"
                     "    ++" << p.name << "_ver_;\n"
                     "    dil::want_next_frame();\n}\n";
            }
        }
    }''')

p.rep(r'''                o << cxx_type(p.type) << " " << g.name << "::" << p.name << "_";
                if (p.init)''', r'''                o << cxx_type(p.type) << " " << g.name << "::" << p.name << "_";
                if (p.derived)
                    o << default_init(p.type);
                else if (p.init)''')

p.rep(r'''                o << "\ndil::Value get_" << g.name << "_" << p.name << "()\n{\n"
                     "    return dil_types_r::to_value(" << g.name << "::" << p.name << "());\n}\n"
                     "void set_" << g.name << "_" << p.name << "(const dil::Value& v_)\n{\n"''',
      r'''                o << "\ndil::Value get_" << g.name << "_" << p.name << "()\n{\n"
                     "    return dil_types_r::to_value(" << g.name << "::" << p.name << "());\n}\n";
                if (p.derived)
                    continue;
                o << "void set_" << g.name << "_" << p.name << "(const dil::Value& v_)\n{\n"''')

p.rep(r'''                o << "    { " << cxx_string(p.name) << ", " << value_type(p.type) << ", " << desc
                  << ", &get_" << g.name << "_" << p.name << ", &set_" << g.name << "_" << p.name << " },\n";''',
      r'''                o << "    { " << cxx_string(p.name) << ", " << value_type(p.type) << ", " << desc
                  << ", &get_" << g.name << "_" << p.name << ", "
                  << (p.derived ? std::string("nullptr") : "&set_" + g.name + "_" + p.name) << " },\n";''')
p.save()
print('ok')
