// dilc: the .req parser.
//
// Recursive descent over the tokens the shared lexer produced. A .req is much
// smaller than a .dil -- no expressions, no bindings, no nesting past a
// result's members -- so this is a flat loop over keywords rather than a
// grammar of precedence levels.
//
// Errors are reported through Diags and the item is skipped to the next line
// that starts with a keyword, so one mistyped line does not cascade into
// twenty.

#include "dil_req_ast.h"
#include "dil_qry_ast.h"   // qry_whole_number: an int default read from its digits

#include "dil/net/dil_net.h"

#include <stdio.h>
#include <string.h>

namespace dilc {

const char* req_type_name(ReqType t)
{
    switch (t)
    {
    case ReqType::String:     return "string";
    case ReqType::Int:        return "int";
    case ReqType::Real:       return "real";
    case ReqType::Bool:       return "bool";
    case ReqType::StringList: return "list<string>";
    case ReqType::File:       return "file";
    }
    return "?";
}

const char* req_body_name(ReqBody b)
{
    switch (b)
    {
    case ReqBody::Form:      return "form";
    case ReqBody::Json:      return "json";
    case ReqBody::Multipart: return "multipart";
    case ReqBody::Raw:       return "raw";
    case ReqBody::File:      return "file";
    }
    return "?";
}

const char* req_place_name(ReqPlace p)
{
    switch (p)
    {
    case ReqPlace::Header: return "header";
    case ReqPlace::Query:  return "param get";
    case ReqPlace::Post:   return "param post";
    case ReqPlace::Interp: return "param";
    }
    return "?";
}

const char* req_member_kind_name(ReqMemberKind k)
{
    switch (k)
    {
    case ReqMemberKind::String:     return "string";
    case ReqMemberKind::Int:        return "int";
    case ReqMemberKind::Real:       return "real";
    case ReqMemberKind::Bool:       return "bool";
    case ReqMemberKind::StringList: return "list<string>";
    case ReqMemberKind::Object:     return "object";
    case ReqMemberKind::ObjectList: return "list";
    }
    return "?";
}

const char* req_method_name(int m)
{
    switch ((dil::net::Method)m)
    {
    case dil::net::Method::Get:    return "GET";
    case dil::net::Method::Head:   return "HEAD";
    case dil::net::Method::Post:   return "POST";
    case dil::net::Method::Put:    return "PUT";
    case dil::net::Method::Patch:  return "PATCH";
    case dil::net::Method::Delete: return "DELETE";
    }
    return "GET";
}

void ReqSettings::inherit(const ReqSettings& o)
{
    connect_ms.inherit(o.connect_ms);
    read_ms.inherit(o.read_ms);
    first_byte_ms.inherit(o.first_byte_ms);
    stall_ms.inherit(o.stall_ms);
    retry.inherit(o.retry);
    redirects.inherit(o.redirects);
    cookies.inherit(o.cookies);
    proxy.inherit(o.proxy);
    agent.inherit(o.agent);
    auth.inherit(o.auth);
    auth_a.inherit(o.auth_a);
    auth_b.inherit(o.auth_b);
    ca_pem.inherit(o.ca_pem);
    ca_from.inherit(o.ca_from);
    cleartext.inherit(o.cleartext);
    if (!pins_set && o.pins_set)
    {
        pins     = o.pins;
        pins_set = true;
        pins_loc = o.pins_loc;
    }
}

namespace {

// A string literal's escapes, which the lexer left alone.
std::string unescape(const std::string& raw)
{
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i)
    {
        if (raw[i] != '\\' || i + 1 >= raw.size())
        {
            out += raw[i];
            continue;
        }
        const char c = raw[++i];
        switch (c)
        {
        case 'n':  out += '\n'; break;
        case 't':  out += '\t'; break;
        case 'r':  out += '\r'; break;
        case '0':  out += '\0'; break;
        case '\\': out += '\\'; break;
        case '"':  out += '"';  break;
        default:   out += c;    break;
        }
    }
    return out;
}

// The keywords a block's items start with. Used to find the next line after an
// error, so recovery lands somewhere sensible.
bool starts_item(const std::string& s)
{
    static const char* const kWords[] = { "id",      "use",    "base",     "url",   "verb",
                                          "header",  "param",  "timeout",  "retry", "redirects",
                                          "cookies", "proxy",  "agent",    "tls",   "auth",
                                          "result",  "discard",  "body",
                                          // and what a result's block holds
                                          "type",    "member" };
    for (const char* w : kWords)
        if (s == w)
            return true;
    return false;
}

class Parser
{
public:
    Parser(const std::vector<Token>& toks, Diags& d)
        : t_(toks)
        , d_(d)
    {
    }

    ReqFile run()
    {
        ReqFile f;

        for (;;)
        {
            if (at_end())
                break;

            if (is_ident("native"))
            {
                const Loc loc = cur().loc;
                next();
                if (cur().kind != Tok::Raw)
                {
                    err(loc, "native must be followed by a { } block");
                    skip_to_block_start();
                    continue;
                }
                NativeBlock nb;
                nb.line = cur().loc.line;
                nb.text = cur().text;
                f.natives.push_back(nb);
                if (!f.native.empty())
                    f.native += "\n";
                f.native += cur().text;
                next();
                continue;
            }

            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "a .req is a list of request blocks; expected a block name");
                next();
                continue;
            }

            ReqBlock b;
            b.loc  = cur().loc;
            b.name = cur().text;
            next();

            if (!eat_punct("{"))
            {
                err(b.loc, "expected { after the block name " + b.name);
                skip_to_block_start();
                continue;
            }

            parse_block(b);
            f.blocks.push_back(std::move(b));
        }
        return f;
    }

private:
    //-- the token stream -----------------------------------------------------

    const Token& cur() const { return t_[i_ < t_.size() ? i_ : t_.size() - 1]; }
    const Token& peek(size_t n = 1) const
    {
        const size_t at = i_ + n;
        return t_[at < t_.size() ? at : t_.size() - 1];
    }
    bool at_end() const { return cur().kind == Tok::End; }
    void next() { if (i_ + 1 < t_.size()) ++i_; }

    bool is_ident(const char* s) const { return cur().kind == Tok::Ident && cur().text == s; }
    bool is_punct(const char* s) const { return cur().kind == Tok::Punct && cur().text == s; }

    bool next_is_punct(const char* s) const
    {
        return i_ + 1 < t_.size() && t_[i_ + 1].kind == Tok::Punct && t_[i_ + 1].text == s;
    }

    bool eat_ident(const char* s)
    {
        if (!is_ident(s))
            return false;
        next();
        return true;
    }
    bool eat_punct(const char* s)
    {
        if (!is_punct(s))
            return false;
        next();
        return true;
    }

    void err(Loc loc, const std::string& msg) { d_.error(loc, msg); }

    // After a bad item: forward to the next thing that looks like the start of
    // one, or to the block's closing brace.
    void skip_item()
    {
        while (!at_end() && !is_punct("}") &&
               !(cur().kind == Tok::Ident && starts_item(cur().text)))
            next();
    }

    void skip_to_block_start()
    {
        while (!at_end() && !is_punct("}"))
            next();
        eat_punct("}");
    }

    //-- pieces ---------------------------------------------------------------

    bool string_value(std::string& out)
    {
        if (cur().kind != Tok::String)
        {
            err(cur().loc, "expected a quoted string");
            return false;
        }
        out = unescape(cur().text);
        next();
        return true;
    }

    bool int_value(int& out)
    {
        if (cur().kind != Tok::Number || !cur().is_int)
        {
            err(cur().loc, "expected a whole number");
            return false;
        }
        // (int) of a double past INT_MAX is undefined: INT_MIN on x86, INT_MAX
        // on ARM, and either way a misleading "0 to 16" for `retry 99999999999`
        // (dilc review 2026-10-19 RN-11).
        if (cur().num > 2147483647.0 || cur().num < -2147483648.0)
        {
            err(cur().loc, cur().text + " does not fit a 32-bit count");
            next();
            return false;
        }
        out = (int)cur().num;
        next();
        return true;
    }

    bool on_off(bool& out)
    {
        if (is_ident("on") || is_ident("true"))   { out = true;  next(); return true; }
        if (is_ident("off") || is_ident("false")) { out = false; next(); return true; }
        err(cur().loc, "expected on or off");
        return false;
    }

    bool field_type(ReqType& out)
    {
        if (cur().kind != Tok::Ident)
        {
            err(cur().loc,
                "expected a field type: string, int, real, bool, list<string> or file");
            return false;
        }
        const std::string s = cur().text;
        if (s == "string") { out = ReqType::String; next(); return true; }
        if (s == "int")    { out = ReqType::Int;    next(); return true; }
        if (s == "real")   { out = ReqType::Real;   next(); return true; }
        if (s == "bool")   { out = ReqType::Bool;   next(); return true; }
        if (s == "file")   { out = ReqType::File;   next(); return true; }
        if (s == "list")
        {
            const Loc loc = cur().loc;
            next();
            if (!eat_punct("<") || !eat_ident("string") || !eat_punct(">"))
            {
                err(loc, "the only list a field may be is list<string>");
                return false;
            }
            out = ReqType::StringList;
            return true;
        }
        err(cur().loc, "\"" + s +
                           "\" is not a field type: string, int, real, bool, list<string> or file");
        return false;
    }

    // What follows a ':' in a field declaration.
    bool field_default(ReqField& f)
    {
        if (is_ident("null"))
        {
            // Not a value: a field that is simply left out when it is unset.
            f.omit = true;
            next();
            return true;
        }

        f.has_default = true;

        if (f.type == ReqType::StringList)
        {
            if (!eat_punct("["))
            {
                err(cur().loc, "a list<string> default is a list: [\"a\", \"b\"]");
                return false;
            }
            if (eat_punct("]"))
                return true;
            for (;;)
            {
                std::string one;
                if (!string_value(one))
                    return false;
                f.def_list.push_back(one);
                if (eat_punct(","))
                    continue;
                if (eat_punct("]"))
                    return true;
                err(cur().loc, "expected , or ] in a list default");
                return false;
            }
        }

        switch (f.type)
        {
        case ReqType::String:
            return string_value(f.def);

        case ReqType::Bool:
            if (is_ident("true"))  { f.def = "true";  next(); return true; }
            if (is_ident("false")) { f.def = "false"; next(); return true; }
            err(cur().loc, "a bool default is true or false");
            return false;

        case ReqType::Int:
        case ReqType::Real:
        {
            bool negative = false;
            if (eat_punct("-"))
                negative = true;
            if (cur().kind != Tok::Number)
            {
                err(cur().loc, std::string("a ") + req_type_name(f.type) + " default is a number");
                return false;
            }
            if (f.type == ReqType::Int && !cur().is_int)
            {
                err(cur().loc, "an int default is a whole number");
                return false;
            }
            // An int is read from the token's digits, not its double: the
            // double rounds past 2^53 and made 9223372036854775807 look out of
            // range (review 2026-11-08; the range check, pass 2, 2026-10-18).
            int64_t whole = 0;
            if (f.type == ReqType::Int && !qry_whole_number(cur(), negative, whole))
            {
                err(cur().loc, "an int default is a whole number a 64-bit int can hold");
                return false;
            }
            char buf[40];
            if (f.type == ReqType::Int)
                snprintf(buf, sizeof(buf), "%lld", (long long)whole);
            else
                snprintf(buf, sizeof(buf), "%.17g", negative ? -cur().num : cur().num);
            f.def = buf;
            next();
            return true;
        }

        case ReqType::StringList:
            break;
        }
        return false;
    }

    void parse_field(ReqBlock& b, ReqPlace place)
    {
        ReqField f;
        f.loc   = cur().loc;
        f.place = place;

        if (!field_type(f.type))
        {
            skip_item();
            return;
        }
        if (!string_value(f.wire))
        {
            skip_item();
            return;
        }
        // `param post file "photo" type "image/png"` -- what the part says it
        // is. Only a file field has one; sema says so, so that a `type` on
        // anything else is a message about the field rather than about the
        // grammar.
        if (is_ident("type"))
        {
            const Loc at = cur().loc;
            next();
            if (!string_value(f.ctype))
            {
                skip_item();
                return;
            }
            if (f.type != ReqType::File)
                err(at, "only a `file` field says what `type` it is");
        }
        if (eat_punct(":") && !field_default(f))
        {
            skip_item();
            return;
        }
        if (eat_ident("as"))
        {
            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "`as` names the setter, and a setter's name is an identifier");
                skip_item();
                return;
            }
            f.as = cur().text;
            next();
        }
        b.fields.push_back(std::move(f));
    }

    // A C++ type as a .req writes it bare: app::Tag, or Created. The shared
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
            // Read from its digits, as a field's default is.
            int64_t whole = 0;
            if (m.kind == ReqMemberKind::Int && !qry_whole_number(cur(), negative, whole))
            {
                err(cur().loc, "an int default is a whole number a 64-bit int can hold");
                return false;
            }
            char buf[40];
            if (m.kind == ReqMemberKind::Int)
                snprintf(buf, sizeof(buf), "%lld", (long long)whole);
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
            // is what the preview writes -- is checked against it rather than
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

    // An optional `type "<content type>"` after a body kind.
    void body_type(ReqBlock& b, Loc loc)
    {
        if (!is_ident("type"))
            return;
        next();
        std::string ct;
        if (!string_value(ct))
        {
            skip_item();
            return;
        }
        b.body_type.put(ct, loc);
    }

    // body form | json | multipart | raw "<text>" | file "<path>", each with
    // an optional `type "<content type>"` (form/json/multipart: the declared
    // type replaces the one the kind writes, e.g. application/vnd.api+json --
    // dilc review 2026-10-19 RN-5).
    void parse_body(ReqBlock& b, Loc loc)
    {
        if (b.body.set)
            err(loc, "a block says once what its body is made of");

        if (eat_ident("form"))      { b.body.put((int)ReqBody::Form, loc);      body_type(b, loc); return; }
        if (eat_ident("json"))      { b.body.put((int)ReqBody::Json, loc);      body_type(b, loc); return; }
        if (eat_ident("multipart")) { b.body.put((int)ReqBody::Multipart, loc); body_type(b, loc); return; }

        const bool raw = is_ident("raw");
        if (!raw && !is_ident("file"))
        {
            err(cur().loc, "a body is `form`, `json`, `multipart`, `raw \"...\"` or "
                           "`file \"...\"`");
            skip_item();
            return;
        }
        next();

        std::string text;
        if (!string_value(text))
        {
            skip_item();
            return;
        }
        b.body.put(raw ? (int)ReqBody::Raw : (int)ReqBody::File, loc);
        b.body_text.put(text, loc);
        body_type(b, loc);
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
            // result file "<dir>" "<name>" -- both templates, and both
            // required: a file result that named no directory would write
            // beside whatever the process happens to have as its cwd.
            b.result = ReqResult::File;
            if (!string_value(b.res.file_dir) || !string_value(b.res.file_name))
            {
                err(loc, "a file result is `result file \"<dir>\" \"<name>\"`, and both are "
                         "templates: result file \"{cache}/photos\" \"{id}-{Number}.jpg\"");
                skip_item();
            }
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

    void parse_block(ReqBlock& b)
    {
        for (;;)
        {
            if (at_end())
            {
                err(b.loc, "unterminated block " + b.name);
                return;
            }
            if (eat_punct("}"))
                return;

            if (cur().kind != Tok::Ident)
            {
                err(cur().loc, "expected a declaration inside " + b.name);
                skip_item();
                continue;
            }

            const std::string kw  = cur().text;
            const Loc         loc = cur().loc;
            next();

            if (kw == "id")
            {
                if (!eat_punct(":"))
                    err(loc, "the id is written `id: name`");
                if (cur().kind != Tok::Ident && cur().kind != Tok::String)
                {
                    err(cur().loc, "an id is a name");
                    skip_item();
                    continue;
                }
                if (b.has_id)
                    err(loc, "a block has one id");
                b.id     = cur().kind == Tok::String ? unescape(cur().text) : cur().text;
                b.id_loc = loc;
                b.has_id = true;
                next();
                continue;
            }

            if (kw == "use")
            {
                ReqUse u;
                u.loc = loc;
                if (eat_ident("request"))      u.kind = ReqUseKind::Request;
                else if (eat_ident("headers")) u.kind = ReqUseKind::Headers;
                else if (eat_ident("params"))  u.kind = ReqUseKind::Params;
                else
                {
                    err(cur().loc, "use takes `request`, `headers` or `params`");
                    skip_item();
                    continue;
                }
                if (cur().kind != Tok::Ident)
                {
                    err(cur().loc, "use names a block");
                    skip_item();
                    continue;
                }
                u.name = cur().text;
                next();
                b.uses.push_back(u);
                continue;
            }

            if (kw == "base" || kw == "url")
            {
                std::string v;
                if (!string_value(v))
                {
                    skip_item();
                    continue;
                }
                ReqOpt<std::string>& into = kw == "base" ? b.base : b.url;
                if (into.set)
                    err(loc, "a block has one " + kw);
                into.put(v, loc);
                continue;
            }

            if (kw == "verb")
            {
                if (cur().kind != Tok::Ident)
                {
                    err(cur().loc, "a verb is get, post, put, patch, del or head");
                    skip_item();
                    continue;
                }
                const std::string v = cur().text;
                int               m = -1;
                if (v == "get")                       m = (int)dil::net::Method::Get;
                else if (v == "post")                 m = (int)dil::net::Method::Post;
                else if (v == "put")                  m = (int)dil::net::Method::Put;
                else if (v == "patch")                m = (int)dil::net::Method::Patch;
                else if (v == "del" || v == "delete") m = (int)dil::net::Method::Delete;
                else if (v == "head")                 m = (int)dil::net::Method::Head;
                if (m < 0)
                {
                    err(cur().loc, "\"" + v + "\" is not a verb: get, post, put, patch, del or head");
                    skip_item();
                    continue;
                }
                if (b.verb.set)
                    err(loc, "a block has one verb");
                b.verb.put(m, loc);
                next();
                continue;
            }

            if (kw == "header")
            {
                parse_field(b, ReqPlace::Header);
                continue;
            }

            if (kw == "param")
            {
                ReqPlace place = ReqPlace::Interp;
                // `param raw string "Base"`: sema checks it is an
                // interpolation-only string, so the grammar takes it anywhere.
                const Loc raw_loc = cur().loc;
                const bool raw = eat_ident("raw");
                if (eat_ident("get"))
                    place = ReqPlace::Query;
                else if (eat_ident("post"))
                    place = ReqPlace::Post;
                const size_t before = b.fields.size();
                parse_field(b, place);
                if (raw && b.fields.size() > before)
                {
                    b.fields.back().raw = true;
                    b.fields.back().loc = raw_loc;
                }
                continue;
            }

            if (kw == "timeout")
            {
                bool         any    = false;
                const size_t before = d_.items().size();   // a bad number said its own error
                for (;;)
                {
                    if (eat_ident("connect"))
                    {
                        int ms = 0;
                        if (!int_value(ms))
                            break;
                        if (b.settings.connect_ms.set)
                            err(loc, "a block has one `timeout connect`");
                        b.settings.connect_ms.put(ms, loc);
                        any = true;
                        continue;
                    }
                    if (eat_ident("read"))
                    {
                        int ms = 0;
                        if (!int_value(ms))
                            break;
                        if (b.settings.read_ms.set)
                            err(loc, "a block has one `timeout read`");
                        b.settings.read_ms.put(ms, loc);
                        any = true;
                        continue;
                    }
                    // `first-byte` is an ident, a minus and an ident; `firstbyte` is one.
                    if ((is_ident("first") && next_is_punct("-")) || is_ident("firstbyte"))
                    {
                        if (eat_ident("first"))
                        {
                            eat_punct("-");
                            if (!eat_ident("byte"))
                            {
                                err(cur().loc, "expected `first-byte`");
                                break;
                            }
                        }
                        else
                            next();
                        int ms = 0;
                        if (!int_value(ms))
                            break;
                        if (b.settings.first_byte_ms.set)
                            err(loc, "a block has one `timeout first-byte`");
                        b.settings.first_byte_ms.put(ms, loc);
                        any = true;
                        continue;
                    }
                    if (eat_ident("stall"))
                    {
                        int ms = 0;
                        if (!int_value(ms))
                            break;
                        if (b.settings.stall_ms.set)
                            err(loc, "a block has one `timeout stall`");
                        b.settings.stall_ms.put(ms, loc);
                        any = true;
                        continue;
                    }
                    break;
                }
                if (!any && d_.items().size() == before)
                    err(loc, "timeout takes `connect <ms>`, `read <ms>`, `first-byte <ms>`, `stall <ms>`, or several");
                continue;
            }

            if (kw == "retry")
            {
                int n = 0;
                if (int_value(n))
                {
                    if (b.settings.retry.set)
                        err(loc, "a block has one retry");
                    b.settings.retry.put(n, loc);
                }
                else
                    skip_item();
                continue;
            }

            if (kw == "redirects")
            {
                if (eat_ident("off"))
                {
                    if (b.settings.redirects.set)
                        err(loc, "a block has one redirects");
                    b.settings.redirects.put(0, loc);
                    continue;
                }
                int n = 0;
                if (int_value(n))
                {
                    if (b.settings.redirects.set)
                        err(loc, "a block has one redirects");
                    b.settings.redirects.put(n, loc);
                }
                else
                    skip_item();
                continue;
            }

            if (kw == "cookies")
            {
                bool on = true;
                if (on_off(on))
                {
                    if (b.settings.cookies.set)
                        err(loc, "a block has one cookies");
                    b.settings.cookies.put(on, loc);
                }
                else
                    skip_item();
                continue;
            }

            if (kw == "proxy" || kw == "agent")
            {
                std::string v;
                if (!string_value(v))
                {
                    skip_item();
                    continue;
                }
                ReqOpt<std::string>& into = kw == "proxy" ? b.settings.proxy : b.settings.agent;
                if (into.set)
                    err(loc, "a block has one " + kw);
                into.put(v, loc);
                continue;
            }

            if (kw == "tls")
            {
                if (eat_ident("pin"))
                {
                    std::string v;
                    if (!string_value(v))
                    {
                        skip_item();
                        continue;
                    }
                    if (!b.settings.pins_set)
                    {
                        b.settings.pins_set = true;
                        b.settings.pins_loc = loc;
                    }
                    b.settings.pins.push_back(v);
                    continue;
                }
                if (eat_ident("ca"))
                {
                    std::string v;
                    if (!string_value(v))
                    {
                        skip_item();
                        continue;
                    }
                    // The path; sema reads the file and keeps the PEM itself,
                    // so nothing on the device goes looking for a certificate.
                    b.settings.ca_from.put(v, loc);
                    continue;
                }
                if (eat_ident("cleartext"))
                {
                    bool on = true;
                    if (on_off(on))
                        b.settings.cleartext.put(on, loc);
                    else
                        skip_item();
                    continue;
                }
                err(cur().loc, "tls takes `pin \"...\"`, `ca \"...\"` or `cleartext on|off`");
                skip_item();
                continue;
            }

            if (kw == "auth")
            {
                if (eat_ident("bearer"))
                {
                    std::string v;
                    if (!string_value(v))
                    {
                        skip_item();
                        continue;
                    }
                    b.settings.auth.put((int)ReqAuth::Bearer, loc);
                    b.settings.auth_a.put(v, loc);
                    b.settings.auth_b.put(std::string(), loc);
                    continue;
                }
                if (eat_ident("basic"))
                {
                    std::string user, pass;
                    if (!string_value(user) || !string_value(pass))
                    {
                        err(loc, "auth basic takes a user and a password");
                        skip_item();
                        continue;
                    }
                    b.settings.auth.put((int)ReqAuth::Basic, loc);
                    b.settings.auth_a.put(user, loc);
                    b.settings.auth_b.put(pass, loc);
                    continue;
                }
                if (is_ident("digest") || is_ident("any"))
                {
                    const bool  digest = cur().text == "digest";
                    next();
                    std::string user, pass;
                    if (!string_value(user) || !string_value(pass))
                    {
                        err(loc, digest ? "auth digest takes a user and a password"
                                        : "auth any takes a user and a password");
                        skip_item();
                        continue;
                    }
                    b.settings.auth.put((int)(digest ? ReqAuth::Digest : ReqAuth::Any), loc);
                    b.settings.auth_a.put(user, loc);
                    b.settings.auth_b.put(pass, loc);
                    continue;
                }
                err(cur().loc, "auth is `basic \"user\" \"password\"`, `digest \"user\" \"password\"`, "
                               "`any \"user\" \"password\"` or `bearer \"token\"`");
                skip_item();
                continue;
            }

            if (kw == "result")
            {
                parse_result(b, loc);
                continue;
            }

            if (kw == "body")
            {
                parse_body(b, loc);
                continue;
            }

            if (kw == "discard")
            {
                if (!eat_ident("body"))
                {
                    err(cur().loc, "the only thing a block discards is its `body`");
                    skip_item();
                    continue;
                }
                b.discard.put(true, loc);
                continue;
            }

            err(loc, "\"" + kw + "\" is not something a request block declares");
            skip_item();
        }
    }

    const std::vector<Token>& t_;
    Diags&                    d_;
    size_t                    i_ = 0;
};

} // namespace

ReqFile req_parse(const std::vector<Token>& toks, Diags& d)
{
    return Parser(toks, d).run();
}

} // namespace dilc
