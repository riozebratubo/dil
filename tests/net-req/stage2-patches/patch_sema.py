import io

p = 'dil/compiler/dil_req_sema.cpp'
s = io.open(p, encoding='utf-8').read()

# --- 1. `use` also carries the result's shape --------------------------------
old = '''            if (src.has_result)
            {
                // Exactly one result, so a reused one is replaced rather than
                // added to.
                have_result = true;
                result      = src.result;
                result_loc  = src.result_loc;
            }'''
new = '''            if (src.has_result)
            {
                // Exactly one result, so a reused one is replaced rather than
                // added to -- and it comes whole, mapping and all.
                have_result = true;
                result      = src.result;
                result_loc  = src.result_loc;
                spec        = src.res;
            }'''
assert old in s
s = s.replace(old, new, 1)

old = '''        bool                  have_result = false;
        ReqResult             result      = ReqResult::None;
        Loc                   result_loc;'''
new = '''        bool                  have_result = false;
        ReqResult             result      = ReqResult::None;
        Loc                   result_loc;
        ReqResultSpec         spec;'''
assert old in s
s = s.replace(old, new, 1)

old = '''        if (!b.has_result && have_result)
        {
            b.has_result = true;
            b.result     = result;
            b.result_loc = result_loc;
        }'''
new = '''        if (!b.has_result && have_result)
        {
            b.has_result = true;
            b.result     = result;
            b.result_loc = result_loc;
            b.res        = spec;
        }'''
assert old in s
s = s.replace(old, new, 1)

# --- 2. the result checks ----------------------------------------------------
old = '''    void check(ReqBlock& b)
    {'''
new = r'''    //-- the result ----------------------------------------------------------

    // A JSON Pointer, as RFC 6901 writes one: empty, or a run of "/step",
    // where the only escapes are ~0 and ~1.
    void check_pointer(const std::string& p, Loc loc, const std::string& what)
    {
        if (p.empty())
            return;
        if (p[0] != '/')
        {
            d_.error(loc, "a path is a JSON Pointer, so it starts with a / : \"" + p +
                              "\" (" + what + ")");
            return;
        }
        for (size_t i = 0; i < p.size(); ++i)
            if (p[i] == '~' && (i + 1 >= p.size() || (p[i + 1] != '0' && p[i + 1] != '1')))
                d_.error(loc, "in a path, ~ escapes ~0 for a ~ and ~1 for a / : \"" + p + "\"");
    }

    // Everything two declarations of one generated type have to agree on, as
    // one string. A `use`d result is copied into the reusing block, so the
    // same struct is declared more than once by construction; what must not
    // happen is two different structs under one name.
    static std::string signature(const std::vector<ReqMember>& members)
    {
        std::string out;
        for (const ReqMember& m : members)
        {
            out += req_member_kind_name(m.kind);
            out += ' ';
            out += m.name;
            out += ' ';
            out += m.path;
            out += m.omit ? " null " : (m.has_default ? " =" + m.def + " " : " ! ");
            if (!m.cxx.empty())
            {
                out += m.native ? "native " : "own ";
                out += m.cxx;
                out += '{';
                out += signature(m.members);
                out += '}';
            }
            out += ';';
        }
        return out;
    }

    // One mapped type: its `type` line, then its members, then the types
    // nested inside them.
    void check_map_type(const ReqBlock& b, bool native, const std::string& cxx,
                        std::vector<ReqMember>& members, Loc loc, const std::string& what)
    {
        if (cxx.empty())
        {
            d_.error(loc, what + " names no type; say `type native \"app::Person\"` for a class "
                                 "the app already has, or `type \"Person\"` for one dilc should "
                                 "write");
        }
        else if (!native)
        {
            // dilc writes this one, so its name is a C++ identifier and two
            // different structs may not share it.
            if (!is_identifier(cxx))
                d_.error(loc, "\"" + cxx + "\" is a struct dilc writes, so it has to be an "
                                           "identifier; `type native \"" + cxx +
                                  "\"` is how a class the app already has is named");
            else
            {
                const std::string sig = signature(members);
                auto              at  = owned_.find(cxx);
                if (at == owned_.end())
                    owned_[cxx] = sig;
                else if (at->second != sig)
                    d_.error(loc, "two different structs are both called \"" + cxx +
                                      "\"; dilc writes one type per name");
            }
        }

        if (members.empty())
            d_.error(loc, what + " maps into " + (cxx.empty() ? std::string("a type") : cxx) +
                              " but names no member, so nothing would be read out of the answer");

        std::map<std::string, Loc> seen;

        for (ReqMember& m : members)
        {
            if (m.name.empty())
            {
                d_.error(m.loc, "a member needs a name");
                continue;
            }
            // The name is the C++ member it is written to, so it is an
            // identifier; where it comes from is `path`, which defaults to it.
            if (!is_identifier(m.name))
                d_.error(m.loc, "\"" + m.name + "\" is the member it is written to, so it has to "
                                                "be an identifier; `path` is where it comes from");

            auto other = seen.find(m.name);
            if (other != seen.end())
                d_.error(m.loc, "\"" + m.name + "\" is already a member, on line " +
                                    std::to_string(other->second.line));
            else
                seen[m.name] = m.loc;

            if (!m.has_path)
                m.path = "/" + m.name;
            check_pointer(m.path, m.loc, m.name);

            const bool nested =
                m.kind == ReqMemberKind::Object || m.kind == ReqMemberKind::ObjectList;

            if (!nested && !m.param.empty())
                d_.error(m.loc, "\"" + m.name + "\" is a " + req_member_kind_name(m.kind) +
                                    ", which takes no <type>");

            if (nested)
            {
                // `list<app::Tag>` and `list` mean the same thing; what the
                // parameter is for is saying it twice and being held to it.
                if (!m.param.empty() && !m.cxx.empty() && m.param != m.cxx)
                    d_.error(m.loc, "\"" + m.name + "\" is declared " +
                                        req_member_kind_name(m.kind) + "<" + m.param +
                                        "> but its block says the type is " + m.cxx);

                check_map_type(b, m.native, m.cxx, m.members, m.loc,
                               "the member \"" + m.name + "\"");
            }
        }
    }

    void check_result(ReqBlock& b)
    {
        ReqResultSpec& r = b.res;

        const bool array = b.result == ReqResult::JsonArray || b.result == ReqResult::JsonModel;
        const bool typed = array || b.result == ReqResult::JsonObject;

        if (!typed)
        {
            // `result string`, `bytearray` or an untyped `json object`: there
            // is nothing here that could have been said.
            if (!r.model.empty())
                d_.error(r.model_loc, "`into model` maps a json array; this result is not one");
            if (!r.key.empty())
                d_.error(r.key_loc, "`key` merges the rows of a json array; this result is not "
                                    "one");
            return;
        }

        if (r.has_path)
            check_pointer(r.path, b.result_loc, "the result's path");
        else if (b.result == ReqResult::JsonObject)
            r.path.clear();   // the document itself

        check_map_type(b, r.native, r.cxx, r.members, b.result_loc, "the result of " + b.name);

        if (!array && !r.key.empty())
            d_.error(r.key_loc, "`key` merges the rows of a json array; this result is an object");

        if (!r.key.empty())
        {
            if (r.model.empty())
            {
                d_.error(r.key_loc, "`key` says how rows already in a model are matched up with "
                                    "the answer's, so it needs an `into model`");
            }
            else
            {
                const ReqMember* k = nullptr;
                for (const ReqMember& m : r.members)
                    if (m.name == r.key)
                        k = &m;
                if (!k)
                    d_.error(r.key_loc, "\"" + r.key + "\" is not a member of " + r.cxx +
                                            ", so there is nothing to merge by");
                else if (k->kind == ReqMemberKind::Object ||
                         k->kind == ReqMemberKind::ObjectList ||
                         k->kind == ReqMemberKind::StringList)
                    d_.error(r.key_loc, "\"" + r.key + "\" is a " +
                                            req_member_kind_name(k->kind) +
                                            ", and a key is a single value rows can be compared "
                                            "by");
            }
        }
    }

    void check(ReqBlock& b)
    {'''
assert old in s
s = s.replace(old, new, 1)

# call it at the end of check()
old = '''        // The certificate is read here and carried as bytes, so nothing on the
        // device goes looking for a file that is not in the APK.'''
new = '''        //-- the result -------------------------------------------------------

        if (b.has_result)
            check_result(b);

        // The certificate is read here and carried as bytes, so nothing on the
        // device goes looking for a file that is not in the APK.'''
assert old in s
s = s.replace(old, new, 1)

# the member table Sema keeps
old = '''    ReqFile&                          f_;
    Diags&                            d_;
    const ReqSemaOptions&             opt_;
    std::map<std::string, ReqBlock*>  by_name_;'''
new = '''    ReqFile&                             f_;
    Diags&                               d_;
    const ReqSemaOptions&                opt_;
    std::map<std::string, ReqBlock*>     by_name_;

    // The structs dilc writes for this file, by name: what each one is made
    // of, so that two blocks declaring the same name declare the same thing.
    std::map<std::string, std::string>   owned_;'''
assert old in s
s = s.replace(old, new, 1)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('sema patched')
