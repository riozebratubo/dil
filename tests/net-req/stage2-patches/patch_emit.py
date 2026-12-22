import io

p = 'dil/compiler/dil_req_emit.cpp'
s = io.open(p, encoding='utf-8').read()

# ---------------------------------------------------------------------------
# 1. result_enum, and the little helpers the mapping needs
# ---------------------------------------------------------------------------
old = '''const char* result_enum(ReqResult r)
{
    switch (r)
    {
    case ReqResult::None:  return "ResultKind::None";
    case ReqResult::Text:  return "ResultKind::Text";
    case ReqResult::Bytes: return "ResultKind::Bytes";
    }
    return "ResultKind::None";
}'''

new = r'''const char* result_enum(ReqResult r)
{
    switch (r)
    {
    case ReqResult::None:       return "ResultKind::None";
    case ReqResult::Text:       return "ResultKind::Text";
    case ReqResult::Bytes:      return "ResultKind::Bytes";
    case ReqResult::Json:       return "ResultKind::Json";
    case ReqResult::JsonObject: return "ResultKind::JsonObject";
    case ReqResult::JsonArray:  return "ResultKind::JsonArray";
    case ReqResult::JsonModel:  return "ResultKind::JsonModel";
    }
    return "ResultKind::None";
}

bool maps_json(ReqResult r)
{
    return r == ReqResult::Json || r == ReqResult::JsonObject || r == ReqResult::JsonArray ||
           r == ReqResult::JsonModel;
}

bool is_array(ReqResult r) { return r == ReqResult::JsonArray || r == ReqResult::JsonModel; }

// What the mapping writes into a member of this kind, as C++.
const char* member_cxx(ReqMemberKind k)
{
    switch (k)
    {
    case ReqMemberKind::String:     return "std::string";
    case ReqMemberKind::Int:        return "int64_t";
    case ReqMemberKind::Real:       return "double";
    case ReqMemberKind::Bool:       return "bool";
    case ReqMemberKind::StringList: return "std::vector<std::string>";
    default:                        break;
    }
    return "void";
}

// A member's default, as an expression in its own type.
std::string default_expr(const ReqMember& m)
{
    switch (m.kind)
    {
    case ReqMemberKind::String: return "std::string(" + cxx_string(m.def) + ")";
    case ReqMemberKind::Int:    return "(int64_t)" + m.def;
    case ReqMemberKind::Real:   return "(double)" + m.def;
    case ReqMemberKind::Bool:   return m.def;
    default:                    break;
    }
    return "{}";
}'''
assert old in s
s = s.replace(old, new, 1)

# ---------------------------------------------------------------------------
# 2. the Emitter: type spellings, generated structs, mapping functions
# ---------------------------------------------------------------------------
old = '''private:
    //-- the header -----------------------------------------------------------

    std::string header() const
    {'''

new = r'''private:
    //-- types ----------------------------------------------------------------

    // A mapped type, as the generated code spells it. A native one is
    // global-qualified, because the generated code sits inside a namespace of
    // its own and `app::Person` there would find a `req::app` first if the
    // .req ever declared one. A type dilc writes lives in this file's own
    // nested namespace, so two .req files may both have a `Person`.
    std::string type_of(bool native, const std::string& cxx) const
    {
        if (native)
            return cxx.compare(0, 2, "::") == 0 ? cxx : "::" + cxx;
        return opt_.file_ns + "::" + cxx;
    }

    std::string type_of(const ReqMember& m) const { return type_of(m.native, m.cxx); }

    // What a generated struct holds for this member.
    std::string field_of(const ReqMember& m) const
    {
        if (m.kind == ReqMemberKind::Object)
            return type_of(m);
        if (m.kind == ReqMemberKind::ObjectList)
            return "std::vector<" + type_of(m) + ">";
        return member_cxx(m.kind);
    }

    // "app::Person.age at /person/age" -- what a message about this member says.
    static std::string where_of(const std::string& cxx, const ReqMember& m)
    {
        return cxx + "." + m.name + " at " + (m.path.empty() ? "the answer" : m.path);
    }

    //-- the structs dilc writes ----------------------------------------------

    // Every `type "Name"` in the file, innermost first, each one once. A
    // reused result is a copy of the same declaration, which sema has already
    // held to being the same declaration, so a name is emitted once however
    // many blocks carry it.
    void collect_owned(const std::vector<ReqMember>& members, bool native,
                       const std::string& cxx, int line,
                       std::vector<const ReqMember*>& out_nested)
    {
        for (const ReqMember& m : members)
            if (m.kind == ReqMemberKind::Object || m.kind == ReqMemberKind::ObjectList)
                collect_owned(m.members, m.native, m.cxx, m.loc.line, out_nested);

        if (native || cxx.empty() || owned_.count(cxx))
            return;
        owned_.insert(cxx);
        owned_order_.push_back({ cxx, line, &members });
        (void)out_nested;
    }

    void owned_structs(std::ostringstream& o)
    {
        std::vector<const ReqMember*> ignored;
        for (const ReqBlock& b : f_.blocks)
            if (maps_json(b.result))
                collect_owned(b.res.members, b.res.native, b.res.cxx, b.result_loc.line, ignored);

        if (owned_order_.empty())
            return;

        o << "\n//-----------------------------------------------------------------------------\n";
        o << "// The structs dilc writes\n";
        o << "//-----------------------------------------------------------------------------\n"
             "//\n"
             "// What a `type \"Name\"` in a result asked for. They sit in a namespace named\n"
             "// after the file, so two .req files may both declare a Person.\n\n";
        o << "namespace " << opt_.file_ns << " {\n";

        for (const Owned& t : owned_order_)
        {
            o << "\n// " << opt_.source_name << ":" << t.line << "\n";
            o << "struct " << t.name << "\n{\n";
            for (const ReqMember& m : *t.members)
            {
                o << "    " << field_of(m) << " " << m.name;
                if (m.has_default)
                    o << " = " << (m.kind == ReqMemberKind::String ? cxx_string(m.def) : m.def);
                else if (m.kind == ReqMemberKind::Int || m.kind == ReqMemberKind::Real)
                    o << " = 0";
                else if (m.kind == ReqMemberKind::Bool)
                    o << " = false";
                o << ";\n";
            }
            o << "};\n";
        }

        o << "\n} // namespace " << opt_.file_ns << "\n";
    }

    //-- the mapping ----------------------------------------------------------

    // One member, read out of `n_` and written into `o_`. Every one gets a
    // scope of its own so the three locals inside can keep short names.
    void map_member(std::ostringstream& o, const std::string& cxx, const ReqMember& m,
                    const std::string& fn)
    {
        const std::string where = cxx_string(where_of(cxx, m));

        o << "\n    // " << opt_.source_name << ":" << m.loc.line << " -- member "
          << req_member_kind_name(m.kind) << " " << cxx_string(m.name) << "\n";
        o << "    {\n";
        o << "        bool f_ = false;\n";
        o << "        const ::dil::json::Value& v_ = jmap::at(n_, " << cxx_string(m.path)
          << ", f_);\n";
        o << "        if (f_)\n        {\n";

        switch (m.kind)
        {
        case ReqMemberKind::String:
        case ReqMemberKind::Int:
        case ReqMemberKind::Real:
        case ReqMemberKind::Bool:
        {
            const char* reader = m.kind == ReqMemberKind::String ? "as_string"
                               : m.kind == ReqMemberKind::Int    ? "as_int"
                               : m.kind == ReqMemberKind::Real   ? "as_real"
                                                                 : "as_bool";
            o << "            " << member_cxx(m.kind) << " x_ = "
              << (m.kind == ReqMemberKind::String ? "std::string()"
                  : m.kind == ReqMemberKind::Bool ? "false"
                                                  : "0")
              << ";\n";
            o << "            if (!jmap::" << reader << "(v_, " << where << ", x_, ctx_))\n";
            o << "                return false;\n";
            o << "            DIL_REQ_SET(o_, " << m.name << ", std::move(x_));\n";
            break;
        }

        case ReqMemberKind::StringList:
            o << "            std::vector<std::string> x_;\n";
            o << "            if (!jmap::as_string_list(v_, " << where << ", x_, ctx_))\n";
            o << "                return false;\n";
            o << "            DIL_REQ_SET(o_, " << m.name << ", std::move(x_));\n";
            break;

        case ReqMemberKind::Object:
            o << "            if (!jmap::expect_object(v_, " << where << ", ctx_))\n";
            o << "                return false;\n";
            o << "            " << type_of(m) << " x_{};\n";
            o << "            if (!" << fn << "(v_, x_, ctx_))\n";
            o << "                return false;\n";
            o << "            DIL_REQ_SET(o_, " << m.name << ", std::move(x_));\n";
            break;

        case ReqMemberKind::ObjectList:
            o << "            if (!jmap::expect_array(v_, " << where << ", ctx_))\n";
            o << "                return false;\n";
            o << "            std::vector<" << type_of(m) << "> x_;\n";
            o << "            x_.reserve(v_.size());\n";
            o << "            for (const ::dil::json::Value& e_ : v_)\n            {\n";
            o << "                " << type_of(m) << " one_{};\n";
            o << "                if (!" << fn << "(e_, one_, ctx_))\n";
            o << "                    return false;\n";
            o << "                x_.push_back(std::move(one_));\n";
            o << "            }\n";
            o << "            DIL_REQ_SET(o_, " << m.name << ", std::move(x_));\n";
            break;
        }

        o << "        }\n";

        if (m.has_default)
        {
            o << "        else\n";
            o << "            DIL_REQ_SET(o_, " << m.name << ", " << default_expr(m) << ");\n";
        }
        else if (!m.omit)
        {
            o << "        else\n        {\n";
            o << "            jmap::missing(ctx_, " << where << ");\n";
            o << "            return false;\n        }\n";
        }
        // `: null` -- the member is simply left as the object already has it.

        o << "    }\n";
    }

    // The mapping function for one type, with the ones its members need
    // emitted before it. Gives back its name.
    std::string map_fn(std::ostringstream& o, const ReqBlock& b, bool native,
                       const std::string& cxx, const std::vector<ReqMember>& members, int line)
    {
        // Innermost first, so nothing needs a forward declaration.
        std::vector<std::string> nested(members.size());
        for (size_t i = 0; i < members.size(); ++i)
        {
            const ReqMember& m = members[i];
            if (m.kind == ReqMemberKind::Object || m.kind == ReqMemberKind::ObjectList)
                nested[i] = map_fn(o, b, m.native, m.cxx, m.members, m.loc.line);
        }

        const std::string name = "map_" + b.name + "_" + std::to_string(fns_++);
        const std::string type = type_of(native, cxx);

        o << "\n// " << opt_.source_name << ":" << line << " -- " << cxx << ", from the answer.\n";
        o << "// A member this class does not have is an error on the line that writes it,\n";
        o << "// and the comment above that line says which .req line asked for it.\n";
        o << "bool " << name << "(const ::dil::json::Value& n_, " << type
          << "& o_, jmap::Ctx& ctx_)\n{\n";

        if (members.empty())
            o << "    (void)n_;\n    (void)o_;\n    (void)ctx_;\n";

        for (size_t i = 0; i < members.size(); ++i)
            map_member(o, cxx, members[i], nested[i]);

        o << "\n    return true;\n}\n";
        return name;
    }

    //-- the header -----------------------------------------------------------

    std::string header()
    {'''
assert old in s
s = s.replace(old, new, 1)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('emit part 1 patched')
