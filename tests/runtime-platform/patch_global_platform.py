# lets a global's binding read platform facts (Screen.*,
# and `14sp`, which reads Screen.fontScale), and makes `sp` valid in any real
# context. Applied once to dil_ast.h, dil_sema.cpp and dil_emit.cpp; kept as a
# record of the change. Run from the repository root.
import io


def edit(p, pairs):
    s = io.open(p, encoding='utf-8').read()
    for a, b in pairs:
        assert s.count(a) == 1, (p, s.count(a), a[:70])
        s = s.replace(a, b, 1)
    io.open(p, 'w', encoding='utf-8', newline='').write(s)


edit('dil/compiler/dil_ast.h', [(
'''    std::vector<std::vector<std::pair<const GlobalDecl*, int>>> inputs;
};''', '''    std::vector<std::vector<std::pair<const GlobalDecl*, int>>> inputs;

    // v11 stage 3: per property, the platform facts its binding reads --
    // `property real fontSize: 14sp` reads Screen.fontScale -- as rows of
    // dilc's kPlatform table. They make it derived just as a global input does.
    std::vector<std::vector<int>> platform_inputs;
};''')])

edit('dil/compiler/dil_sema.cpp', [
('''    std::vector<std::pair<const GlobalDecl*, int>>*     global_reads = nullptr;
''', '''    std::vector<std::pair<const GlobalDecl*, int>>*     global_reads = nullptr;
    // v11: ...and every platform fact it reads, Screen.fontScale for a `14sp`.
    std::vector<int>*                                   platform_reads = nullptr;
'''),
('''            g.inputs.assign(g.props.size(), {});
''', '''            g.inputs.assign(g.props.size(), {});
            g.platform_inputs.assign(g.props.size(), {});
'''),
('''                env.global_reads = &g.inputs[i];
''', '''                env.global_reads = &g.inputs[i];
                env.platform_reads = &g.platform_inputs[i];
'''),
('''                p.derived = !g.inputs[i].empty();''',
 '''                p.derived = !g.inputs[i].empty() || !g.platform_inputs[i].empty();'''),
('''        const int row = (int)(&p - kPlatform);
        if (!env.comp)
        {
            // A global's own binding has no component to hang a slot on, and
            // nothing would dirty it when the platform moved.
            d_.error(e.loc, "'" + std::string(p.ns) + "." + p.name +
                            "' cannot be read here; read it in a component");
            return e.type = Type::Unknown;
        }
        e.ref        = Ref::Platform;
        e.prop_index = row;''', '''        const int row = (int)(&p - kPlatform);
        if (!env.comp)
        {
            // A global's own binding: recorded as one of its inputs, which the
            // generated refresh compares against the fact's version counter.
            // Anywhere else outside a component there is nothing to dirty.
            if (!env.platform_reads)
            {
                d_.error(e.loc, "'" + std::string(p.ns) + "." + p.name +
                                "' cannot be read here; read it in a component or a global");
                return e.type = Type::Unknown;
            }
            note_platform_read(*env.platform_reads, row);
            e.ref        = Ref::Platform;
            e.prop_index = row;
            return e.type = Type(p.type);
        }
        e.ref        = Ref::Platform;
        e.prop_index = row;'''),
('''    // The slot standing for one platform fact inside this component, created''',
 '''    static void note_platform_read(std::vector<int>& reads, int row)
    {
        if (std::find(reads.begin(), reads.end(), row) == reads.end())
            reads.push_back(row);
    }

    // The slot standing for one platform fact inside this component, created'''),
('''            // v11: 16sp is 16dp times the system font-size setting, so it only
            // means something where a length is wanted -- anywhere else the
            // multiplication would be silently dropped -- and the binding that
            // wrote it depends on that setting the way one reading
            // Screen.fontScale by hand would.
            if (e.unit == Unit::Sp)
            {
                if (!env.length)
                {
                    d_.error(e.loc, "a length like 16sp only means something where a length "
                                    "is wanted; write 16 * Screen.fontScale to scale a plain "
                                    "number by the same setting");
                    return e.type = Type::Unknown;
                }
                if (env.slot && env.info && font_scale_prop() >= 0)
                    env.slot->deps.push_back(platform_slot(*env.info, font_scale_prop()));
                return e.type = Type::Real;
            }''', '''            // v11: 16sp is 16dp times the system font-size setting: a real,
            // written out as that product wherever it appears -- a length, or a
            // plain `real` a length is later made from, such as a theme's
            // `property real fontSize: 14sp`. The binding that wrote it depends
            // on the setting the way one reading Screen.fontScale by hand would.
            // A duration or a whole number is no place for it.
            if (e.unit == Unit::Sp)
            {
                if (env.duration || want.kind == TypeKind::Int)
                {
                    d_.error(e.loc, std::string("16sp is a size that follows the system font "
                                                "scale; it is not ") +
                                    (env.duration ? "a duration" : "a whole number"));
                    return e.type = Type::Unknown;
                }
                e.is_int = false;
                const int fs = font_scale_prop();
                if (!env.comp && env.platform_reads && fs >= 0)
                    note_platform_read(*env.platform_reads, fs);
                else if (env.slot && env.info && fs >= 0)
                    env.slot->deps.push_back(platform_slot(*env.info, fs));
                return e.type = Type::Real;
            }'''),
])

edit('dil/compiler/dil_emit.cpp', [
('''                    const auto&       ins = g.inputs[i];
                    const std::string ret = type_is_heavy(p.type) ? "const " + cxx_type(p.type) + "&"
                                                                  : cxx_type(p.type);
                    o << "uint32_t " << g.name << "::" << p.name << "_seen_[" << ins.size() << "] = {};\\n"''',
 '''                    const auto&       ins  = g.inputs[i];
                    const auto&       pins = g.platform_inputs[i];   // v11: platform facts
                    const size_t      all  = ins.size() + pins.size();
                    const std::string ret = type_is_heavy(p.type) ? "const " + cxx_type(p.type) + "&"
                                                                  : cxx_type(p.type);
                    o << "uint32_t " << g.name << "::" << p.name << "_seen_[" << all << "] = {};\\n"'''),
('''                    for (size_t k = 0; k < ins.size(); ++k)
                        o << "    const uint32_t v" << k << "_ = " << ins[k].first->name << "::"
                          << ins[k].first->props[(size_t)ins[k].second].name << "_version();\\n";
                    o << "    if (" << p.name << "_ready_";
                    for (size_t k = 0; k < ins.size(); ++k)
                        o << " && " << p.name << "_seen_[" << k << "] == v" << k << "_";
                    o << ")\\n        return;\\n";
                    for (size_t k = 0; k < ins.size(); ++k)
                        o << "    " << p.name << "_seen_[" << k << "] = v" << k << "_;\\n";''',
 '''                    for (size_t k = 0; k < ins.size(); ++k)
                        o << "    const uint32_t v" << k << "_ = " << ins[k].first->name << "::"
                          << ins[k].first->props[(size_t)ins[k].second].name << "_version();\\n";
                    for (size_t k = 0; k < pins.size(); ++k)
                        o << "    const uint32_t v" << ins.size() + k << "_ = "
                          << platform_version_cxx(pins[k]) << ";   // "
                          << platform_label(pins[k]) << "\\n";
                    o << "    if (" << p.name << "_ready_";
                    for (size_t k = 0; k < all; ++k)
                        o << " && " << p.name << "_seen_[" << k << "] == v" << k << "_";
                    o << ")\\n        return;\\n";
                    for (size_t k = 0; k < all; ++k)
                        o << "    " << p.name << "_seen_[" << k << "] = v" << k << "_;\\n";'''),
('''                    o << "    static uint32_t " << p.name << "_seen_[" << g.inputs[i].size() << "];\\n"''',
 '''                    o << "    static uint32_t " << p.name << "_seen_["
                      << g.inputs[i].size() + g.platform_inputs[i].size() << "];\\n"'''),
])
print("ok")
