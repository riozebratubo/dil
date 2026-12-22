import io

p = 'dil/compiler/dil_req_parser.cpp'
s = io.open(p, encoding='utf-8').read()

old = '''    void parse_result(ReqBlock& b, Loc loc)
    {
        if (b.has_result)
            err(loc, "a request has exactly one result");

        b.has_result = true;
        b.result_loc = loc;

        if (eat_ident("string"))
        {
            b.result = ReqResult::Text;
            return;
        }
        if (eat_ident("bytearray"))
        {
            b.result = ReqResult::Bytes;
            return;
        }
        if (is_ident("json") || is_ident("file"))
        {
            err(cur().loc, "`result " + cur().text +
                               "` is not built yet; stage 1 has `result string` and "
                               "`result bytearray`");
            skip_item();
            return;
        }
        err(cur().loc, "a result is `string` or `bytearray`");
        skip_item();
    }
'''

new = r'''    // A C++ type as a .req writes it bare: app::Tag, or Created. The shared
    // lexer has no `::` token, so this is an identifier followed by as many
    // `: :` pairs as there are qualifiers.
    bool type_name(std::string& out)
    {
        if (cur().kind != Tok::Ident)
        {
            err(cur().loc, "expected a type name");
            return false;
        }
        out = cur().text;
        next();
        while (is_punct(":") && peek().kind == Tok::Punct && peek().text == ":")
        {
            next();
            next();
            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "expected a name after ::");
                return false;
            }
            out += "::";
            out += cur().text;
            next();
        }
        return true;
    }

    // What follows a ':' in a member declaration. An object or a list takes
    // `: null` and nothing else -- there is no way to spell a literal one.
    bool member_default(ReqMember& m)
    {
        if (is_ident("null"))
        {
            m.omit = true;
            next();
            return true;
        }

        if (m.kind == ReqMemberKind::Object || m.kind == ReqMemberKind::ObjectList ||
            m.kind == ReqMemberKind::StringList)
        {
            err(cur().loc, std::string("a ") + req_member_kind_name(m.kind) +
                               " member takes `: null` and no other default");
            return false;
        }

        m.has_default = true;

        switch (m.kind)
        {
        case ReqMemberKind::String:
            return string_value(m.def);

        case ReqMemberKind::Bool:
            if (is_ident("true"))  { m.def = "true";  next(); return true; }
            if (is_ident("false")) { m.def = "false"; next(); return true; }
            err(cur().loc, "a bool default is true or false");
            return false;

        case ReqMemberKind::Int:
        case ReqMemberKind::Real:
        {
            bool negative = false;
            if (eat_punct("-"))
                negative = true;
            if (cur().kind != Tok::Number)
            {
                err(cur().loc,
                    std::string("a ") + req_member_kind_name(m.kind) + " default is a number");
                return false;
            }
            if (m.kind == ReqMemberKind::Int && !cur().is_int)
            {
                err(cur().loc, "an int default is a whole number");
                return false;
            }
            char buf[40];
            if (m.kind == ReqMemberKind::Int)
                snprintf(buf, sizeof(buf), "%lld", (long long)(negative ? -cur().num : cur().num));
            else
                snprintf(buf, sizeof(buf), "%.17g", negative ? -cur().num : cur().num);
            m.def = buf;
            next();
            return true;
        }

        default:
            break;
        }
        return false;
    }

    // `member <kind> "name" [path "/a/b"] [: default] [{ ... }]`
    void parse_member(std::vector<ReqMember>& into, Loc loc)
    {
        ReqMember m;
        m.loc = loc;

        if (cur().kind != Tok::Ident)
        {
            err(cur().loc, "a member's type is string, int, real, bool, list or object");
            skip_item();
            return;
        }

        const std::string kind = cur().text;
        next();

        if (kind == "string")      m.kind = ReqMemberKind::String;
        else if (kind == "int")    m.kind = ReqMemberKind::Int;
        else if (kind == "real")   m.kind = ReqMemberKind::Real;
        else if (kind == "bool")   m.kind = ReqMemberKind::Bool;
        else if (kind == "list" || kind == "object")
        {
            // `list<app::Tag>` and a bare `list` are the same thing: the
            // element type is the nested block's, and the parameter -- which
            // is what the plan writes -- is checked against it rather than
            // replacing it. `list<string>` is the one that needs no block.
            if (eat_punct("<"))
            {
                if (!type_name(m.param))
                {
                    skip_item();
                    return;
                }
                if (!eat_punct(">"))
                {
                    err(cur().loc, "expected > after " + m.param);
                    skip_item();
                    return;
                }
            }
            if (kind == "list" && m.param == "string")
            {
                m.kind = ReqMemberKind::StringList;
                m.param.clear();
            }
            else
                m.kind = kind == "list" ? ReqMemberKind::ObjectList : ReqMemberKind::Object;
        }
        else
        {
            err(loc, "\"" + kind +
                         "\" is not a member type: string, int, real, bool, list or object");
            skip_item();
            return;
        }

        if (!string_value(m.name))
        {
            skip_item();
            return;
        }

        if (eat_ident("path"))
        {
            if (!string_value(m.path))
            {
                skip_item();
                return;
            }
            m.has_path = true;
        }

        if (eat_punct(":") && !member_default(m))
        {
            skip_item();
            return;
        }

        if (m.kind == ReqMemberKind::Object || m.kind == ReqMemberKind::ObjectList)
        {
            if (!is_punct("{"))
            {
                err(m.loc, "\"" + m.name + "\" is a " + req_member_kind_name(m.kind) +
                               " member, so it needs a { } saying what one is made of");
                skip_item();
                return;
            }
            next();
            parse_map_body(m.native, m.cxx, m.members, m.loc);
        }

        into.push_back(std::move(m));
    }

    // The inside of a mapped result, or of a nested member: one `type` line
    // and the members. The opening brace has been eaten.
    void parse_map_body(bool& native, std::string& cxx, std::vector<ReqMember>& members, Loc loc)
    {
        bool has_type = false;

        for (;;)
        {
            if (at_end())
            {
                err(loc, "unterminated result block");
                return;
            }
            if (eat_punct("}"))
                return;

            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "a result block holds `type` and `member` lines");
                skip_item();
                continue;
            }

            const std::string kw = cur().text;
            const Loc         at = cur().loc;
            next();

            if (kw == "type")
            {
                if (has_type)
                    err(at, "a result block names one type");
                has_type = true;
                native   = eat_ident("native");
                if (!string_value(cxx))
                    skip_item();
                continue;
            }

            if (kw == "member")
            {
                parse_member(members, at);
                continue;
            }

            err(at, "\"" + kw + "\" is not something a result block holds; it takes `type` and "
                                "`member` lines");
            skip_item();
        }
    }

    void parse_result(ReqBlock& b, Loc loc)
    {
        if (b.has_result)
            err(loc, "a request has exactly one result");

        b.has_result = true;
        b.result_loc = loc;
        b.res        = ReqResultSpec();

        if (eat_ident("string"))
        {
            b.result = ReqResult::Text;
            return;
        }
        if (eat_ident("bytearray"))
        {
            b.result = ReqResult::Bytes;
            return;
        }
        if (eat_ident("file"))
        {
            err(loc, "`result file` is stage 3's; stage 2 has the json forms");
            skip_item();
            return;
        }
        if (!eat_ident("json"))
        {
            err(cur().loc, "a result is `string`, `bytearray` or `json`");
            skip_item();
            return;
        }

        if (eat_ident("object"))
        {
            // Untyped unless a block follows: a dil::json::Value, which keeps
            // the nesting and the types and cannot fail to be read.
            if (!is_punct("{"))
            {
                b.result = ReqResult::Json;
                return;
            }
            next();
            b.result = ReqResult::JsonObject;
            parse_map_body(b.res.native, b.res.cxx, b.res.members, loc);
            b.res.has_type = !b.res.cxx.empty();
            b.res.type_loc = loc;
            return;
        }

        if (!eat_ident("array"))
        {
            err(cur().loc, "a json result is `object` or `array`");
            skip_item();
            return;
        }

        b.result = ReqResult::JsonArray;

        // path, into model and key, in whatever order they were written.
        for (;;)
        {
            if (is_ident("path"))
            {
                const Loc at = cur().loc;
                next();
                if (b.res.has_path)
                    err(at, "a result names one path");
                if (!string_value(b.res.path))
                {
                    skip_item();
                    return;
                }
                b.res.has_path = true;
                continue;
            }
            if (is_ident("into"))
            {
                const Loc at = cur().loc;
                next();
                if (!eat_ident("model"))
                {
                    err(cur().loc, "`into` takes `model \"<expression>\"`");
                    skip_item();
                    return;
                }
                if (!string_value(b.res.model))
                {
                    skip_item();
                    return;
                }
                b.result        = ReqResult::JsonModel;
                b.res.model_loc = at;
                continue;
            }
            if (is_ident("key"))
            {
                const Loc at = cur().loc;
                next();
                if (!string_value(b.res.key))
                {
                    skip_item();
                    return;
                }
                b.res.key_loc = at;
                continue;
            }
            break;
        }

        if (!is_punct("{"))
        {
            err(loc, "a json array result says what one element is made of: "
                     "result json array path \"/people\" { type native \"app::Person\" ... }");
            skip_item();
            return;
        }
        next();
        parse_map_body(b.res.native, b.res.cxx, b.res.members, loc);
        b.res.has_type = !b.res.cxx.empty();
        b.res.type_loc = loc;
    }
'''

assert old in s
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('parser patched')
