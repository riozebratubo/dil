// dilc: what a .req means.
//
// Everything that can be said about a request before a line of C++ is written:
// `use` resolved in order and checked for cycles, an own declaration beating a
// reused one, required fields, names mangled to identifiers and collisions
// caught, every {Name} in a template checked against the fields that survived
// resolution, and each setting checked for the shape dil::net expects.
//
// The output is the same AST with every block standing on its own, which is
// also what `dilc --dump-req` prints and what the emitter walks: after this
// pass no block needs to look at another.

#include "dil_req_ast.h"
#include "dil_cxx_names.h"
#include "dil_infer_id.h"

#include "dil/net/dil_net.h"

#include <stdio.h>

#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace dilc {

namespace {

// How deep a chain of `use` may go. A cap rather than no limit because a
// mistake here is a stack overflow in a build tool, and eight is far more than
// anything sensible needs.
const int kMaxUseDepth = 8;

const char* const kBuiltins[] = { "id", "now", "cache", "files", "external" };

bool is_builtin(const std::string& s)
{
    for (const char* b : kBuiltins)
        if (s == b)
            return true;
    return false;
}

bool ident_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// "Apply-X" -> "Apply_X". Anything a C++ identifier cannot hold becomes an
// underscore, and a leading digit gains one.
std::string mangle(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s)
        out += ident_char(c) ? c : '_';
    if (out.empty())
        out = "_";
    if (out[0] >= '0' && out[0] <= '9')
        out.insert(out.begin(), '_');
    return out;
}

bool is_identifier(const std::string& s)
{
    if (s.empty() || (s[0] >= '0' && s[0] <= '9'))
        return false;
    for (char c : s)
        if (!ident_char(c))
            return false;
    return true;
}

// A block, an owned result type and a member each land in the generated C++
// under their own name, so a C++ keyword there is ill-formed code dilc wrote
// itself. The one list every front end shares (dil_cxx_names.h).
bool is_cxx_keyword(const std::string& n)
{
    return dil::cxx::why_reserved(n) != nullptr;
}
// ...and what it is: "a C++ keyword", a C macro (NULL), a type the generated
// code uses (size_t).
std::string cxx_reserved(const std::string& n)
{
    const char* why = dil::cxx::why_reserved(n);
    return why ? why : "";
}

// The names the generated .req.h/.req.cpp declare themselves in namespace req
// (or in each class): a block called one of them is a class that hides, or is
// hidden by, dilc's own -- `class std` turns every `std::` in the file into
// req::std, `Result` is each class's nested struct (dilc review 2026-10-19
// RN-1). Empty when the name is free.
const char* reserved_block_name(const std::string& n)
{
    static const char* const kNames[] = {
        "std", "Result", "AuthKind", "BodyKind", "FieldDesc", "FieldType", "Place",
        "RequestDesc", "ResultKind", "jmap", "Register", "kAll", "g_register", "kDigestOn",
        "kPhasesOn",
    };
    for (const char* w : kNames)
        if (n == w)
            return w;
    // map_<Block>_<n> are the generated mapping functions.
    if (n.compare(0, 4, "map_") == 0)
        return "map_";
    return nullptr;
}

bool ieq(const std::string& a, const char* b)
{
    size_t i = 0;
    for (; i < a.size() && b[i]; ++i)
    {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y)
            return false;
    }
    return i == a.size() && !b[i];
}

// An RFC 7230 token, which is all a header name may be: letters, digits and
// !#$%&'*+-.^_`|~. Anything else -- a space, a ':', a CR -- changes what the
// header line says rather than what it carries.
bool is_header_name(const std::string& s)
{
    if (s.empty())
        return false;
    for (char c : s)
    {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
            continue;
        switch (c)
        {
        case '!': case '#': case '$': case '%': case '&': case '\'': case '*':
        case '+': case '-': case '.': case '^': case '_': case '`': case '|': case '~':
            continue;
        default:
            return false;
        }
    }
    return true;
}

const char* place_word(ReqPlace p)
{
    switch (p)
    {
    case ReqPlace::Header: return "header";
    case ReqPlace::Query:  return "`param get`";
    case ReqPlace::Post:   return "`param post`";
    case ReqPlace::Interp: return "`param`";
    }
    return "field";
}

bool has_crlf(const std::string& s)
{
    return s.find('\r') != std::string::npos || s.find('\n') != std::string::npos;
}

// A name as an error can show it: a literal CR or LF would wrap the message
// itself, so control characters print as their escapes.
std::string printable(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s)
    {
        if (c == '\r')
            out += "\\r";
        else if (c == '\n')
            out += "\\n";
        else if (c == '\t')
            out += "\\t";
        else if ((unsigned char)c < 0x20)
        {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\x%02x", (unsigned char)c);
            out += buf;
        }
        else
            out += c;
    }
    return out;
}

bool looks_absolute(const std::string& url)
{
    const size_t at = url.find("://");
    if (at == std::string::npos || at == 0)
        return false;
    for (size_t i = 0; i < at; ++i)
        if (!ident_char(url[i]) && url[i] != '+' && url[i] != '-' && url[i] != '.')
            return false;
    return true;
}

bool method_takes_body(int m)
{
    const dil::net::Method v = (dil::net::Method)m;
    return v == dil::net::Method::Post || v == dil::net::Method::Put ||
           v == dil::net::Method::Patch;
}

//-----------------------------------------------------------------------------
// The pass
//-----------------------------------------------------------------------------

class Sema
{
public:
    Sema(ReqFile& f, Diags& d, const ReqSemaOptions& opt)
        : f_(f)
        , d_(d)
        , opt_(opt)
    {
    }

    bool run()
    {
        index_blocks();
        for (const ReqBlock& b : f_.blocks)
            for (const ReqUse& u : b.uses)
                reused_.insert(u.name);
        for (ReqBlock& b : f_.blocks)
            resolve(b, 0);
        for (ReqBlock& b : f_.blocks)
            check(b);

        // The structs dilc writes go in `namespace <stem>` beside the classes,
        // so a block of that name would be a class and a namespace in one
        // scope (dilc review 2026-10-19 RN-2). Only when there is a struct:
        // without one the namespace is never opened.
        if (!owned_.empty() && !opt_.file_ns.empty())
            for (const ReqBlock& b : f_.blocks)
                if (b.name == opt_.file_ns)
                    d_.error(b.loc, "\"" + b.name + "\" is the namespace this file's own structs ("
                                    + owned_.begin()->first + (owned_.size() > 1 ? ", ..." : "") +
                                    ") go in, named after the file; call the block something "
                                    "else");
        return !d_.failed();
    }

private:
    //-- the block table ------------------------------------------------------

    void index_blocks()
    {
        std::map<std::string, Loc> names, ids;

        for (ReqBlock& b : f_.blocks)
        {
            if (!is_identifier(b.name))
                d_.error(b.loc, "\"" + b.name +
                                    "\" is a C++ class name, so it has to be an identifier");
            else if (is_cxx_keyword(b.name))
                d_.error(b.loc, "\"" + b.name + "\" is a C++ class name, and " + cxx_reserved(b.name) +
                                    " cannot be one; call the block something else");
            else if (const char* r = reserved_block_name(b.name))
                d_.error(b.loc, "\"" + b.name + "\" is a C++ class name, and " +
                                    (std::string(r) == "map_"
                                         ? std::string("map_... is how dilc names the mapping "
                                                       "functions it writes")
                                         : "\"" + std::string(r) +
                                               "\" is a name the generated code declares itself") +
                                    "; call the block something else");

            auto seen = names.find(b.name);
            if (seen != names.end())
                d_.error(b.loc, "a block called " + b.name + " is already declared on line " +
                                    std::to_string(seen->second.line));
            else
                names[b.name] = b.loc;

            by_name_[b.name] = &b;

            // Every block has an id, and it is the registry key: two blocks
            // under one id would mean make_request() could not say which. One
            // that says none gets its name's (getPosts
            // for GetPosts, urlCache for URLCache -- the rule a .qry uses too).
            bool inferred = false;
            if (!b.has_id)
            {
                b.id      = infer_id(b.name);
                b.id_loc  = b.loc;
                b.has_id  = true;
                inferred  = true;
            }
            auto other = ids.find(b.id);
            if (other != ids.end())
                d_.error(b.id_loc, "the id \"" + b.id + "\" is already used on line " +
                                       std::to_string(other->second.line) +
                                       (inferred ? "; " + b.name + " has no `id:`, so it got its "
                                                   "name's -- an explicit `id:` settles it"
                                                 : ""));
            else
                ids[b.id] = b.id_loc;
        }
    }

    //-- `use` ----------------------------------------------------------------

    // A field of `into` with the same wire name is replaced; anything else is
    // appended. Which is what "a later use beats an earlier" means, and what
    // "an own declaration beats a reused one" means when `into` is the block's
    // own list.
    //
    // Keyed on the wire name AND the place: a `param get "X"` does not
    // silently replace a reused `header "X"` (dilc review 2026-10-19 RN-13);
    // both stay, and the setter check below says they collide.
    static void overlay(std::vector<ReqField>& into, const ReqField& f)
    {
        for (ReqField& existing : into)
        {
            if (existing.wire == f.wire && existing.place == f.place)
            {
                existing = f;
                return;
            }
        }
        into.push_back(f);
    }

    static void overlay_settings(ReqSettings& into, const ReqSettings& from)
    {
        // The other way round from inherit(): here a later `use` wins, so
        // whatever `from` said is taken.
        if (from.connect_ms.set) into.connect_ms = from.connect_ms;
        if (from.read_ms.set)    into.read_ms    = from.read_ms;
        if (from.first_byte_ms.set) into.first_byte_ms = from.first_byte_ms;
        if (from.stall_ms.set)   into.stall_ms   = from.stall_ms;
        if (from.retry.set)      into.retry      = from.retry;
        if (from.redirects.set)  into.redirects  = from.redirects;
        if (from.cookies.set)    into.cookies    = from.cookies;
        if (from.proxy.set)      into.proxy      = from.proxy;
        if (from.agent.set)      into.agent      = from.agent;
        if (from.auth.set)       into.auth       = from.auth;
        if (from.auth_a.set)     into.auth_a     = from.auth_a;
        if (from.auth_b.set)     into.auth_b     = from.auth_b;
        if (from.ca_pem.set)     into.ca_pem     = from.ca_pem;
        if (from.ca_from.set)    into.ca_from    = from.ca_from;
        if (from.cleartext.set)  into.cleartext  = from.cleartext;
        if (from.pins_set)
        {
            into.pins     = from.pins;
            into.pins_set = true;
            into.pins_loc = from.pins_loc;
        }
    }

    void resolve(ReqBlock& b, int depth)
    {
        if (b.resolved)
            return;
        if (b.resolving)
        {
            d_.error(b.loc, b.name + " uses itself, round a chain of `use`");
            b.resolved = true;
            return;
        }
        // The stack, not the language rule: whichever block happens to be
        // reached first walks the whole chain, and a file could always be
        // pathological. The rule itself is b.chain, below, which does not
        // depend on the order the blocks were declared in.
        if (depth > kMaxUseDepth * 4)
        {
            d_.error(b.loc, "a chain of `use` goes too deep to follow at " + b.name);
            b.resolved = true;
            return;
        }

        b.resolving = true;

        std::vector<ReqField> inherited;
        ReqSettings           inh;
        ReqOpt<std::string>   base, url;
        ReqOpt<int>           verb;
        ReqOpt<bool>          discard;
        ReqOpt<int>           body;
        ReqOpt<std::string>   body_text, body_type;
        bool                  have_result = false;
        ReqResult             result      = ReqResult::None;
        Loc                   result_loc;
        ReqResultSpec         spec;

        for (const ReqUse& u : b.uses)
        {
            auto at = by_name_.find(u.name);
            if (at == by_name_.end())
            {
                d_.error(u.loc, "there is no block called " + u.name + " in this file");
                continue;
            }
            if (at->second == &b)
            {
                d_.error(u.loc, b.name + " cannot use itself");
                continue;
            }

            ReqBlock& src = *at->second;
            resolve(src, depth + 1);
            if (src.chain + 1 > b.chain)
                b.chain = src.chain + 1;

            for (const ReqField& f : src.fields)
            {
                const bool is_header = f.place == ReqPlace::Header;
                if (u.kind == ReqUseKind::Headers && !is_header)
                    continue;
                if (u.kind == ReqUseKind::Params && is_header)
                    continue;

                ReqField copy = f;
                copy.from     = f.from.empty() ? src.name : f.from;
                overlay(inherited, copy);
            }

            if (u.kind != ReqUseKind::Request)
                continue;   // headers / params take the fields and nothing else

            overlay_settings(inh, src.settings);
            if (src.base.set)    base    = src.base;
            if (src.url.set)     url     = src.url;
            if (src.verb.set)    verb    = src.verb;
            if (src.discard.set) discard = src.discard;
            if (src.body.set)
            {
                // A body comes whole: what it is made of and, for raw and
                // file, what it is made of it from. Taking one without the
                // other would leave a `body raw` with nothing to say.
                body      = src.body;
                body_text = src.body_text;
                body_type = src.body_type;
            }
            if (src.has_result)
            {
                // Exactly one result, so a reused one is replaced rather than
                // added to -- and it comes whole, mapping and all.
                have_result = true;
                result      = src.result;
                result_loc  = src.result_loc;
                spec        = src.res;
            }
        }

        // Two declarations INSIDE one block are a mistake, not an overlay: an
        // own field replaces a REUSED one, never its own neighbour. Said here,
        // before the merge below collapses the pair into one silent survivor.
        {
            std::map<std::string, Loc> own;
            for (const ReqField& f : b.fields)
            {
                if (f.wire.empty())
                    continue;   // "a field needs a name" is check()'s to say
                auto at = own.find(f.wire);
                if (at != own.end())
                    d_.error(f.loc, "two fields of " + b.name + " write \"" + f.wire +
                                        "\": this one and the one on line " +
                                        std::to_string(at->second.line));
                else
                    own[f.wire] = f.loc;
            }
        }

        // The block's own, over everything reused.
        for (const ReqField& f : b.fields)
            overlay(inherited, f);
        b.fields = std::move(inherited);

        b.settings.inherit(inh);
        b.base.inherit(base);
        b.url.inherit(url);
        b.verb.inherit(verb);
        b.discard.inherit(discard);
        if (!b.body.set && body.set)
        {
            b.body      = body;
            b.body_text = body_text;
            b.body_type = body_type;
        }
        if (!b.has_result && have_result)
        {
            b.has_result = true;
            b.result     = result;
            b.result_loc = result_loc;
            b.res        = spec;
        }

        b.resolving = false;
        b.resolved  = true;
    }

    //-- what a resolved block has to hold ------------------------------------

    // Every {Name} in `tmpl`, checked against this block's fields and the
    // builtins.
    void check_template(const ReqBlock& b, const std::string& tmpl, Loc loc, const char* what)
    {
        for (size_t i = 0; i < tmpl.size();)
        {
            if (tmpl[i] == '{' && i + 1 < tmpl.size() && tmpl[i + 1] == '{') { i += 2; continue; }
            if (tmpl[i] == '}' && i + 1 < tmpl.size() && tmpl[i + 1] == '}') { i += 2; continue; }
            if (tmpl[i] != '{') { ++i; continue; }

            const size_t close = tmpl.find('}', i);
            if (close == std::string::npos)
            {
                d_.error(loc, std::string("the ") + what + " has a { that is never closed");
                return;
            }
            const std::string name = tmpl.substr(i + 1, close - i - 1);
            i                      = close + 1;

            if (is_builtin(name))
                continue;
            named_.insert(name);

            const ReqField* f = nullptr;
            for (const ReqField& c : b.fields)
                if (c.wire == name)
                {
                    f = &c;
                    break;
                }
            if (!f)
            {
                d_.error(loc, "{" + name + "} in the " + what + " is neither a field of " + b.name +
                                  " nor one of the builtins {id} {now} {cache} {files} "
                                  "{external}");
                continue;
            }
            if (f->type == ReqType::StringList)
                d_.error(loc, "{" + name + "} in the " + what +
                                  " is a list<string>, which has no single value to put there");
        }
    }

    //-- the result ----------------------------------------------------------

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
    //
    // Only what shapes the struct: kind, name, the default (its initialiser)
    // and the nested type. Where a member is read from (`path`) and whether a
    // missing one fails (`: null`) belong to the mapping, which is written per
    // block, so a list endpoint and a detail endpoint may read one type from
    // two JSON shapes (dilc review 2026-10-19 RN-6).
    static std::string signature(const std::vector<ReqMember>& members)
    {
        std::string out;
        for (const ReqMember& m : members)
        {
            out += req_member_kind_name(m.kind);
            out += ' ';
            out += m.name;
            out += m.has_default ? " =" + m.def + " " : " ! ";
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
            else if (is_cxx_keyword(cxx))
                d_.error(loc, "\"" + cxx + "\" is a struct dilc writes, and " + cxx_reserved(cxx) +
                                  " cannot name one");
            else if (cxx == "std" || cxx == "dil")
                d_.error(loc, "\"" + cxx + "\" is a struct dilc writes, and that name would "
                                           "shadow the " + cxx + ":: namespace every generated "
                                           "file uses");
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
            else if (is_cxx_keyword(m.name))
                d_.error(m.loc, "\"" + m.name + "\" is the member it is written to, and " +
                                    cxx_reserved(m.name) + " cannot name one; call the member "
                                    "something else and say `path` for where it comes from");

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
    {
        named_.clear();
        check_block(b);

        // A `param` with no place reaches the wire only through a {Name}: one
        // that no template of a sent block names is settable and never sent,
        // which is usually a typo in the template it was meant for. Not said
        // for a block another one reuses: the reusing block's url may read it.
        if (b.url.set && !reused_.count(b.name))
            for (const ReqField& f : b.fields)
                if (f.place == ReqPlace::Interp && f.from.empty() && !f.wire.empty() &&
                    !named_.count(f.wire))
                    d_.warn(f.loc, "\"" + f.wire + "\" is declared `param` alone, so only {" +
                                       f.wire + "} sends it, and no template of " + b.name +
                                       " names it: it is set and never sent");
    }

    void check_block(ReqBlock& b)
    {
        // A chain of `use` is capped, and the cap is on the chain rather than
        // on the recursion, so the same file is refused however its blocks are
        // ordered.
        if (b.chain > kMaxUseDepth)
            d_.error(b.loc, "a chain of `use` goes " + std::to_string(b.chain) + " deep at " +
                                b.name + ", and " + std::to_string(kMaxUseDepth) + " is the most");

        //-- fields -----------------------------------------------------------

        std::map<std::string, const ReqField*> setters;
        std::map<std::string, const ReqField*> wires;

        for (ReqField& f : b.fields)
        {
            if (f.wire.empty())
            {
                d_.error(f.loc, "a field needs a name");
                continue;
            }
            if (is_builtin(f.wire))
                d_.error(f.loc, "\"" + f.wire + "\" is the name of a builtin, so {" + f.wire +
                                    "} could never mean this field; call it something else");

            // A header's name goes on its line exactly as written, so it has
            // to be a token: anything else -- a space, a ':', a CR -- would
            // change what the line says. Every other field's name is escaped
            // on its way to the wire, but a CR or LF in one is never meant.
            if (f.place == ReqPlace::Header && !is_header_name(f.wire))
                d_.error(f.loc, "\"" + printable(f.wire) + "\" is not a header name: a header "
                                    "name is made of letters, digits and !#$%&'*+-.^_`|~, with "
                                    "no spaces and no ':'");
            else if (has_crlf(f.wire))
                d_.error(f.loc, "\"" + printable(f.wire) + "\" has a CR or LF in it, and a "
                                    "field's name cannot");

            if (!f.as.empty() && !is_identifier(f.as))
                d_.error(f.loc, "`as " + f.as + "` names a setter, so it has to be an identifier");

            f.setter = f.as.empty() ? mangle(f.wire) : f.as;

            // One wire name in two places: only `use` can bring that about
            // (an own pair is refused in resolve()), and {Name} and the map
            // API find a field by its wire name, so it is refused whatever
            // `as` says.
            auto twin = wires.find(f.wire);
            if (twin != wires.end())
            {
                d_.error(f.loc, "\"" + f.wire + "\" is declared as a " + place_word(f.place) +
                                    (f.from.empty() ? std::string() : " (from " + f.from + ")") +
                                    " and as a " + place_word(twin->second->place) +
                                    (twin->second->from.empty()
                                         ? std::string()
                                         : " (from " + twin->second->from + ")") +
                                    " in " + b.name + "; a field of another place does not "
                                    "replace it, so rename one");
                continue;
            }
            wires[f.wire] = &f;

            auto clash = setters.find(f.setter);
            if (clash != setters.end())
                d_.error(f.loc, "\"" + f.wire + "\" and \"" + clash->second->wire +
                                    "\" both become set_" + f.setter +
                                    "(); name one of them with `as`");
            else
                setters[f.setter] = &f;

            if (f.type == ReqType::StringList && f.place == ReqPlace::Header && f.has_default)
            {
                // Legal, but worth saying: it repeats the header rather than
                // joining the values with a comma.
                d_.warn(f.loc, "\"" + f.wire +
                                   "\" is a list<string> header, so it is sent once per value");
            }

            if (f.type == ReqType::File && f.place != ReqPlace::Post)
                d_.error(f.loc, "\"" + f.wire +
                                    "\" is a file, and a file goes in the body: declare it "
                                    "`param post file`");

            // A `param` with no place is read only by {Name}, and a list has
            // no single value to put there -- so the field could never reach
            // the wire at all.
            if (f.type == ReqType::StringList && f.place == ReqPlace::Interp)
                d_.error(f.loc, "\"" + f.wire + "\" is declared `param` alone, so only {" +
                                    f.wire + "} could read it, and a list<string> has no single "
                                    "value to put there: an interpolation-only field cannot be "
                                    "a list; declare it `param get` or `param post`");

            // Raw is about how a value lands in a url: a query or form field
            // is always escaped as one, so there it would mean nothing.
            if (f.raw && (f.place != ReqPlace::Interp || f.type != ReqType::String))
                d_.error(f.loc, "\"" + f.wire +
                                    "\" is raw, and only an interpolation-only string can be: "
                                    "declare it `param raw string`");

            if (f.has_default)
            {
                // A default may reach a header line -- its own field's, or any
                // header that interpolates it -- where a CR or LF would end
                // the line early and start another (dilc review pass 2,
                // 2026-10-18).
                bool crlf = has_crlf(f.def);
                for (const std::string& one : f.def_list)
                    crlf = crlf || has_crlf(one);
                if (crlf)
                    d_.error(f.loc, "the default of \"" + printable(f.wire) + "\" holds a CR or "
                                        "LF, which would end a header line early and start "
                                        "another; write the value without them");

                if (f.type == ReqType::String || f.type == ReqType::File)
                    check_template(b, f.def, f.loc, "default");
                for (const std::string& one : f.def_list)
                    check_template(b, one, f.loc, "default");
            }
        }

        //-- where it goes ----------------------------------------------------

        if (b.base.set)
        {
            check_template(b, b.base.v, b.base.loc, "base");
            // Everything after a '#' is a fragment, and the transport drops it
            // before the request line is written -- so a query appended after
            // one would silently never be sent.
            if (b.base.v.find('#') != std::string::npos)
                d_.error(b.base.loc, "\"" + b.base.v + "\" has a '#': a fragment never reaches "
                                         "the server; drop everything from '#'");
            if (!looks_absolute(b.base.v) && b.base.v.find('{') == std::string::npos)
                d_.error(b.base.loc, "a base is an absolute URL: " + b.base.v);
        }

        if (b.url.set)
        {
            check_template(b, b.url.v, b.url.loc, "url");
            if (b.url.v.find('#') != std::string::npos)
                d_.error(b.url.loc, "\"" + b.url.v + "\" has a '#': a fragment never reaches "
                                        "the server; drop everything from '#'");
            const bool templated = !b.url.v.empty() && b.url.v[0] == '{';
            if (!b.base.set && !templated && !looks_absolute(b.url.v))
                d_.error(b.url.loc, "\"" + b.url.v +
                                        "\" is relative and " + b.name +
                                        " declares no base to resolve it against");
        }
        else if (b.has_result)
        {
            d_.warn(b.result_loc, b.name + " declares a result but no url, so there is nothing "
                                           "to send and nothing to map");
        }

        //-- the verb and the body --------------------------------------------

        const int method = b.verb.set ? b.verb.v : (int)dil::net::Method::Get;

        bool has_post = false;
        for (const ReqField& f : b.fields)
            if (f.place == ReqPlace::Post)
                has_post = true;

        const ReqBody body = b.body.set ? (ReqBody)b.body.v : ReqBody::Form;

        bool has_file = false;
        for (const ReqField& f : b.fields)
            if (f.type == ReqType::File)
                has_file = true;

        // A block with no url is never sent: it is a set of pieces another
        // block reuses, and the verb and body it would go out with are the
        // reusing block's, checked there (dilc review 2026-10-19 RN-14).
        const bool sent = b.url.set;

        if (sent && has_post && !method_takes_body(method))
            d_.error(b.verb.set ? b.verb.loc : b.loc,
                     b.name + " has a `param post` but its verb is " +
                         req_method_name(method) +
                         ", which carries no body");

        if (sent && b.body.set && !method_takes_body(method))
            d_.error(b.body.loc, b.name + " declares a body but its verb is " +
                                     req_method_name(method) + ", which carries none");

        // raw and file are the whole body, so a post param has nowhere to go.
        if (sent && has_post && (body == ReqBody::Raw || body == ReqBody::File))
            d_.error(b.body.loc, b.name + " has a `param post`, but `body " +
                                     req_body_name(body) +
                                     "` is the whole body, so there is nowhere to put it");

        if (sent && has_file && body != ReqBody::Multipart)
            d_.error(has_file && b.body.set ? b.body.loc : b.loc,
                     b.name + " has a `file` field, which is a part of a multipart body; "
                              "add `body multipart`");

        // A body writes its own Content-Type, and it would replace a declared
        // header on the device without a word: the type is said with `type`
        // after the body kind (dilc review 2026-10-19 RN-5, user decision).
        if (sent && (b.body.set || has_post) && method_takes_body(method))
            for (const ReqField& f : b.fields)
                if (f.place == ReqPlace::Header && ieq(f.wire, "Content-Type"))
                    d_.error(f.loc, "\"" + f.wire + "\" is written by `body " +
                                        req_body_name(body) + "` itself" +
                                        (f.from.empty() ? std::string()
                                                        : " (the header comes from " + f.from + ")") +
                                        ", which would replace this header; say the type as `body " +
                                        req_body_name(body) +
                                        (body == ReqBody::Raw || body == ReqBody::File ? " \"...\"" : "") +
                                        " type \"...\"` instead");

        // The multipart boundary is the runtime's: it is appended to a
        // declared type, so the type may not name one.
        if (b.body_type.set && body == ReqBody::Multipart &&
            b.body_type.v.find("boundary") != std::string::npos)
            d_.error(b.body_type.loc, "a multipart body's boundary is chosen when it is sent and "
                                      "added to the type; write the type without `boundary=`");

        // HEAD's answer has no body, so a result that reads one can only ever
        // fail (dilc review 2026-10-19 RN-21).
        if (sent && b.has_result && b.result != ReqResult::None &&
            method == (int)dil::net::Method::Head)
            d_.error(b.result_loc, b.name + " is a HEAD request, whose answer carries no body, "
                                            "so a `result` could never be read; drop it -- the "
                                            "status and headers come back without one");

        if (b.body_text.set)
        {
            check_template(b, b.body_text.v, b.body_text.loc, "body");
            if (b.body_text.v.empty())
                d_.error(b.body_text.loc,
                         std::string("a `body ") + req_body_name(body) +
                             "` needs something to send");
        }

        //-- the settings -----------------------------------------------------

        ReqSettings& s = b.settings;

        if (s.connect_ms.set && s.connect_ms.v < 0)
            d_.error(s.connect_ms.loc, "a connect timeout is a count of milliseconds, or 0 for no limit");
        if (s.read_ms.set && s.read_ms.v < 0)
            d_.error(s.read_ms.loc, "a read timeout is a count of milliseconds, or 0 for no limit");
        if (s.first_byte_ms.set && s.first_byte_ms.v < 0)
            d_.error(s.first_byte_ms.loc, "a first-byte timeout is a count of milliseconds, or 0 for the read timeout");
        if (s.stall_ms.set && s.stall_ms.v < 0)
            d_.error(s.stall_ms.loc, "a stall timeout is a count of milliseconds, or 0 for the read timeout");
        if (s.retry.set && (s.retry.v < 0 || s.retry.v > 16))
            d_.error(s.retry.loc, "retry takes 0 to 16 extra attempts");
        if (s.redirects.set && (s.redirects.v < 0 || s.redirects.v > 32))
            d_.error(s.redirects.loc, "redirects takes 0 (off) to 32");

        if (s.auth.set)
        {
            // These land on the Authorization line, where a CR or LF would end
            // it early and start a header of its own.
            if (has_crlf(s.auth_a.v) || has_crlf(s.auth_b.v))
                d_.error(s.auth_a.loc,
                         std::string(s.auth.v == (int)ReqAuth::Bearer ? "the bearer token"
                                                                      : "an auth value") +
                             " holds a CR or LF, which would end the Authorization line early "
                             "and start another");
            check_template(b, s.auth_a.v, s.auth_a.loc,
                           s.auth.v == (int)ReqAuth::Bearer ? "bearer token" : "auth user");
            if (s.auth.v != (int)ReqAuth::Bearer)
                check_template(b, s.auth_b.v, s.auth_b.loc, "auth password");
        }

        // Two more literals that are header values on the wire.
        if (s.agent.set && has_crlf(s.agent.v))
            d_.error(s.agent.loc, "an agent is the User-Agent header's value, and a CR or LF in "
                                  "it would end the line early and start another");
        if (b.body_type.set && has_crlf(b.body_type.v))
            d_.error(b.body_type.loc, "a body's `type` is the Content-Type header's value, and a "
                                      "CR or LF in it would end the line early and start another");
        // ...and a file part's `type` is its part's Content-Type line (RN-10).
        for (const ReqField& f : b.fields)
            if (!f.ctype.empty() && has_crlf(f.ctype))
                d_.error(f.loc, "the `type` of \"" + printable(f.wire) + "\" is its part's "
                                "Content-Type line, and a CR or LF in it would end the line early "
                                "and start another");

        // agent and proxy are sent as written: a {Name} there is not
        // interpolated, which a reader would expect it to be.
        if (s.agent.set && s.agent.v.find('{') != std::string::npos)
            d_.warn(s.agent.loc, "an agent is sent exactly as written, so \"" + s.agent.v +
                                     "\" is not a template and its { } stay as they are");
        if (s.proxy.set && s.proxy.v.find('{') != std::string::npos)
            d_.warn(s.proxy.loc, "a proxy is used exactly as written, so \"" + s.proxy.v +
                                     "\" is not a template and its { } stay as they are");

        for (const std::string& pin : s.pins)
            if (pin.compare(0, 7, "sha256/") != 0 && pin.compare(0, 12, "cert-sha256/") != 0)
                d_.error(s.pins_loc, "a pin is \"sha256/<base64>\" or \"cert-sha256/<base64>\": " + pin);

        //-- the result -------------------------------------------------------

        if (b.result == ReqResult::File)
        {
            check_template(b, b.res.file_dir, b.result_loc, "file result directory");
            check_template(b, b.res.file_name, b.result_loc, "file result name");
            if (b.res.file_name.empty())
                d_.error(b.result_loc, "a file result needs a name to write under");
            if (b.discard.set && b.discard.v)
                d_.warn(b.result_loc, "a file result never holds the body in memory, so "
                                      "`discard body` has nothing to discard");
        }
        else if (b.has_result)
            check_result(b);

        // The certificate is read here and carried as bytes, so nothing on the
        // device goes looking for a file that is not in the APK.
        if (s.ca_from.set && !s.ca_pem.set)
        {
            const std::string path = opt_.dir.empty() ? s.ca_from.v : opt_.dir + "/" + s.ca_from.v;
            std::ifstream     in(path, std::ios::binary);
            if (!in)
                d_.error(s.ca_from.loc, "cannot read the certificate " + path);
            else
            {
                std::ostringstream ss;
                ss << in.rdbuf();
                s.ca_pem.put(ss.str(), s.ca_from.loc);
            }
        }
    }

    ReqFile&                             f_;
    Diags&                               d_;
    const ReqSemaOptions&                opt_;
    std::map<std::string, ReqBlock*>     by_name_;

    // The structs dilc writes for this file, by name: what each one is made
    // of, so that two blocks declaring the same name declare the same thing.
    std::map<std::string, std::string>   owned_;

    // The {Name}s the block being checked reads, and the blocks some `use`
    // names: what the dead-`param` warning needs.
    std::set<std::string>                named_;
    std::set<std::string>                reused_;
};

//-----------------------------------------------------------------------------
// --dump-req
//-----------------------------------------------------------------------------

void dump_map(std::ostringstream& o, bool native, const std::string& cxx,
              const std::vector<ReqMember>& members, int depth);

std::string quoted(const std::string& s)
{
    std::string out = "\"";
    for (char c : s)
    {
        if (c == '"' || c == '\\') out += '\\';
        if (c == '\n')             { out += "\\n"; continue; }
        out += c;
    }
    return out + "\"";
}

// A mapped type, as the .req would have written it once `path` has been
// filled in and `use` applied.
void dump_map(std::ostringstream& o, bool native, const std::string& cxx,
              const std::vector<ReqMember>& members, int depth)
{
    const std::string pad(depth * 4, ' ');

    o << pad << "type " << (native ? "native " : "") << quoted(cxx) << "\n";

    for (const ReqMember& m : members)
    {
        o << pad << "member " << req_member_kind_name(m.kind);
        if (!m.cxx.empty())
            o << "<" << m.cxx << ">";
        o << " " << quoted(m.name) << " path " << quoted(m.path);
        if (m.omit)
            o << ": null";
        else if (m.has_default)
            o << ": " << (m.kind == ReqMemberKind::String ? quoted(m.def) : m.def);
        else if (m.kind != ReqMemberKind::Object && m.kind != ReqMemberKind::ObjectList)
            o << "   // required";
        if (m.kind == ReqMemberKind::Object || m.kind == ReqMemberKind::ObjectList)
        {
            o << " {\n";
            dump_map(o, m.native, m.cxx, m.members, depth + 1);
            o << pad << "}";
        }
        o << "\n";
    }
}

} // namespace

bool req_analyze(ReqFile& f, Diags& d, const ReqSemaOptions& opt)
{
    return Sema(f, d, opt).run();
}

std::string req_dump(const ReqFile& f)
{
    std::ostringstream o;
    o << "// Every block as it stands after `use` has been resolved: what dilc\n"
         "// actually compiles, and what the device's descriptor will say.\n";

    for (const ReqBlock& b : f.blocks)
    {
        o << "\n" << b.name << " {\n";
        o << "    id: " << b.id << "\n";

        if (b.base.set)
            o << "    base    " << quoted(b.base.v) << "\n";
        if (b.url.set)
            o << "    url     " << quoted(b.url.v) << "\n";
        else
            o << "    // no url: this block cannot be sent\n";

        const int m = b.verb.set ? b.verb.v : (int)dil::net::Method::Get;
        o << "    verb    " << req_method_name(m) << "\n";

        const ReqSettings& s = b.settings;
        if (s.connect_ms.set || s.read_ms.set || s.first_byte_ms.set || s.stall_ms.set)
        {
            o << "    timeout";
            if (s.connect_ms.set) o << " connect " << s.connect_ms.v;
            if (s.read_ms.set)    o << " read " << s.read_ms.v;
            if (s.first_byte_ms.set) o << " first-byte " << s.first_byte_ms.v;
            if (s.stall_ms.set)   o << " stall " << s.stall_ms.v;
            o << "\n";
        }
        if (s.retry.set)     o << "    retry     " << s.retry.v << "\n";
        if (s.redirects.set) o << "    redirects " << s.redirects.v << "\n";
        if (s.cookies.set)   o << "    cookies   " << (s.cookies.v ? "on" : "off") << "\n";
        if (s.proxy.set)     o << "    proxy     " << quoted(s.proxy.v) << "\n";
        if (s.agent.set)     o << "    agent     " << quoted(s.agent.v) << "\n";
        if (s.cleartext.set) o << "    tls cleartext " << (s.cleartext.v ? "on" : "off") << "\n";
        for (const std::string& p : s.pins)
            o << "    tls pin   " << quoted(p) << "\n";
        if (s.ca_from.set)
            o << "    tls ca    " << quoted(s.ca_from.v) << "   // "
              << (s.ca_pem.set ? std::to_string(s.ca_pem.v.size()) + " bytes, embedded"
                               : std::string("not read"))
              << "\n";
        if (s.auth.set)
        {
            if (s.auth.v == (int)ReqAuth::Bearer)
                o << "    auth bearer " << quoted(s.auth_a.v) << "\n";
            else
                o << "    auth " << (s.auth.v == (int)ReqAuth::Digest ? "digest " : s.auth.v == (int)ReqAuth::Any ? "any    " : "basic  ")
                  << quoted(s.auth_a.v) << " " << quoted(s.auth_b.v) << "\n";
        }
        if (b.discard.set && b.discard.v)
            o << "    discard body\n";
        if (b.body.set)
        {
            const ReqBody kind = (ReqBody)b.body.v;
            o << "    body      " << req_body_name(kind);
            if (b.body_text.set)
                o << " " << quoted(b.body_text.v);
            if (b.body_type.set)
                o << " type " << quoted(b.body_type.v);
            o << "\n";
        }

        for (const ReqField& fd : b.fields)
        {
            o << "    " << (fd.place == ReqPlace::Header ? "header" : "param ");
            if (fd.place == ReqPlace::Query) o << " get ";
            else if (fd.place == ReqPlace::Post) o << " post";
            else if (fd.place == ReqPlace::Interp) o << (fd.raw ? " raw " : "     ");
            o << " " << req_type_name(fd.type) << " " << quoted(fd.wire);
            if (!fd.ctype.empty())
                o << " type " << quoted(fd.ctype);
            if (fd.omit)
                o << ": null";
            else if (fd.has_default)
            {
                o << ": ";
                if (fd.type == ReqType::StringList)
                {
                    o << "[";
                    for (size_t i = 0; i < fd.def_list.size(); ++i)
                        o << (i ? ", " : "") << quoted(fd.def_list[i]);
                    o << "]";
                }
                else if (fd.type == ReqType::String)
                    o << quoted(fd.def);
                else
                    o << fd.def;
            }
            if (!fd.as.empty())
                o << " as " << fd.as;

            o << "   // set_" << fd.setter << "()";
            if (!fd.from.empty())
                o << ", from " << fd.from;
            if (!fd.has_default && !fd.omit)
                o << ", required";
            o << "\n";
        }

        switch (b.result)
        {
        case ReqResult::None:  break;
        case ReqResult::Text:  o << "    result string\n";      break;
        case ReqResult::Bytes: o << "    result bytearray\n";   break;
        case ReqResult::Json:  o << "    result json object\n"; break;

        case ReqResult::File:
            o << "    result file " << quoted(b.res.file_dir) << " "
              << quoted(b.res.file_name) << "\n";
            break;

        case ReqResult::JsonObject:
            o << "    result json object {\n";
            dump_map(o, b.res.native, b.res.cxx, b.res.members, 2);
            o << "    }\n";
            break;

        case ReqResult::JsonArray:
        case ReqResult::JsonModel:
            o << "    result json array";
            if (b.res.has_path)
                o << " path " << quoted(b.res.path);
            if (b.result == ReqResult::JsonModel)
                o << " into model " << quoted(b.res.model);
            if (!b.res.key.empty())
                o << " key " << quoted(b.res.key);
            o << " {\n";
            dump_map(o, b.res.native, b.res.cxx, b.res.members, 2);
            o << "    }\n";
            break;
        }

        o << "}\n";
    }
    return o.str();
}

//-----------------------------------------------------------------------------
// The catalog a .dil is compiled against
//-----------------------------------------------------------------------------

const ReqCatalogEntry* ReqCatalog::find(const std::string& id) const
{
    for (const ReqCatalogEntry& e : entries)
        if (e.block && e.block->id == id)
            return &e;
    return nullptr;
}

std::vector<std::string> ReqCatalog::ids() const
{
    std::vector<std::string> out;
    for (const ReqCatalogEntry& e : entries)
        if (e.block)
            out.push_back(e.block->id);
    return out;
}

const ReqField* req_field_by_setter(const ReqBlock& b, const std::string& name)
{
    for (const ReqField& f : b.fields)
        if (f.setter == name)
            return &f;
    return nullptr;
}

std::vector<std::string> req_field_names(const ReqBlock& b)
{
    std::vector<std::string> out;
    for (const ReqField& f : b.fields)
        out.push_back(f.setter);
    return out;
}

std::vector<ReqResultRead> req_result_reads(const ReqBlock& b)
{
    std::vector<ReqResultRead> out;
    auto plain = [&](const char* n, ReqType t, const char* cxx) {
        ReqResultRead r;
        r.name = n;
        r.type = t;
        r.cxx  = cxx;
        out.push_back(r);
    };

    switch (b.result)
    {
    case ReqResult::Text:
        plain("text", ReqType::String, "text");
        break;

    case ReqResult::Bytes:
        // The bytes themselves are not a type DIL has; how many there are is.
        plain("length", ReqType::Int, "bytes.size()");     // the read casts it
        break;

    case ReqResult::File:
        plain("path", ReqType::String, "path");
        plain("filename", ReqType::String, "filename");
        break;

    case ReqResult::JsonArray:
        plain("count", ReqType::Int, "rows.size()");
        break;

    case ReqResult::JsonModel:
        plain("count", ReqType::Int, "row_count");
        break;

    case ReqResult::JsonObject:
        // The mapped members whose declared type DIL has. An object, a list and
        // anything else stay C++'s to read.
        for (const ReqMember& m : b.res.members)
        {
            ReqResultRead r;
            r.name   = m.name;
            r.member = true;
            r.cxx    = m.name;
            switch (m.kind)
            {
            case ReqMemberKind::String: r.type = ReqType::String; break;
            case ReqMemberKind::Int:    r.type = ReqType::Int;    break;
            case ReqMemberKind::Real:   r.type = ReqType::Real;   break;
            case ReqMemberKind::Bool:   r.type = ReqType::Bool;   break;
            default:                    continue;
            }
            out.push_back(r);
        }
        break;

    case ReqResult::None:
    case ReqResult::Json:
        break;
    }
    return out;
}

} // namespace dilc
