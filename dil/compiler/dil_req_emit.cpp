// dilc: a resolved .req, as C++.
//
// Two files per .req: a header with one class per block -- typed setters, a
// Result shaped by the `result` clause, send(), send_blocking() and build() --
// and a .cpp holding the descriptors, which are static const data and nothing
// else. No parser and no .req text reaches the device.
//
// The descriptors are written positionally rather than with designated
// initializers, which are C++20; each line carries the member's name in a
// comment so the two stay readable together. dil/net/dil_net_req.h is the
// contract -- change a member there and this must follow.

#include "dil_req_ast.h"
#include "dil_cxx_literal.h"

#include "dil/net/dil_net.h"

#include <stdio.h>

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

namespace dilc {

namespace {

// See dil_cxx_literal.h: escaped, and cut into pieces MSVC accepts.
std::string cxx_string(const std::string& s)
{
    return cxx_string_literal(s);
}

const char* type_enum(ReqType t)
{
    switch (t)
    {
    case ReqType::String:     return "FieldType::String";
    case ReqType::Int:        return "FieldType::Int";
    case ReqType::Real:       return "FieldType::Real";
    case ReqType::Bool:       return "FieldType::Bool";
    case ReqType::StringList: return "FieldType::StringList";
    case ReqType::File:       return "FieldType::File";
    }
    return "FieldType::String";
}

const char* place_enum(ReqPlace p)
{
    switch (p)
    {
    case ReqPlace::Header: return "Place::Header";
    case ReqPlace::Query:  return "Place::Query";
    case ReqPlace::Post:   return "Place::Post";
    case ReqPlace::Interp: return "Place::Interp";
    }
    return "Place::Interp";
}

// What a setter takes, in the declared type.
const char* param_type(ReqType t)
{
    switch (t)
    {
    case ReqType::String:     return "std::string";
    case ReqType::Int:        return "int64_t";
    case ReqType::Real:       return "double";
    case ReqType::Bool:       return "bool";
    case ReqType::StringList: return "std::vector<std::string>";
    case ReqType::File:       return "std::string";   // a path on this device
    }
    return "std::string";
}

const char* body_enum(int b)
{
    switch ((ReqBody)b)
    {
    case ReqBody::Form:      return "BodyKind::Form";
    case ReqBody::Json:      return "BodyKind::Json";
    case ReqBody::Multipart: return "BodyKind::Multipart";
    case ReqBody::Raw:       return "BodyKind::Raw";
    case ReqBody::File:      return "BodyKind::File";
    }
    return "BodyKind::Form";
}

const char* method_enum(int m)
{
    switch ((dil::net::Method)m)
    {
    case dil::net::Method::Get:    return "::dil::net::Method::Get";
    case dil::net::Method::Head:   return "::dil::net::Method::Head";
    case dil::net::Method::Post:   return "::dil::net::Method::Post";
    case dil::net::Method::Put:    return "::dil::net::Method::Put";
    case dil::net::Method::Patch:  return "::dil::net::Method::Patch";
    case dil::net::Method::Delete: return "::dil::net::Method::Delete";
    }
    return "::dil::net::Method::Get";
}

bool required(const ReqField& f) { return !f.has_default && !f.omit; }

// The dashes that fill a section comment out to the same width as every other
// one in the file.
std::string rule(size_t used)
{
    const size_t kWidth = 78;
    return std::string(used < kWidth ? kWidth - used : 3, '-');
}

// The fields as the descriptor holds them: sorted by name, so the runtime's
// index_of() is a binary search and the generated setters can carry their
// index outright.
std::vector<const ReqField*> sorted_fields(const ReqBlock& b)
{
    std::vector<const ReqField*> out;
    out.reserve(b.fields.size());
    for (const ReqField& f : b.fields)
        out.push_back(&f);
    std::sort(out.begin(), out.end(),
              [](const ReqField* a, const ReqField* c) { return a->wire < c->wire; });
    return out;
}

const char* result_enum(ReqResult r)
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
    case ReqResult::File:       return "ResultKind::File";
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
// An int default's C++ spelling: INT64_MIN's digits are no literal C++ can
// write (9223372036854775808 does not fit a long long), so it is spelled as a sum.
std::string int_literal(const std::string& def)
{
    return def == "-9223372036854775808" ? std::string("-9223372036854775807 - 1") : def;
}

std::string default_expr(const ReqMember& m)
{
    switch (m.kind)
    {
    case ReqMemberKind::String: return "std::string(" + cxx_string(m.def) + ")";
    case ReqMemberKind::Int:    return "(int64_t)(" + int_literal(m.def) + ")";
    case ReqMemberKind::Real:   return "(double)" + m.def;
    case ReqMemberKind::Bool:   return m.def;
    default:                    break;
    }
    return "{}";
}

//-----------------------------------------------------------------------------

class Emitter
{
public:
    Emitter(const ReqFile& f, const ReqEmitOptions& opt)
        : f_(f)
        , opt_(opt)
    {
    }

    ReqOutput run()
    {
        ReqOutput out;
        out.header = header();
        out.source = source();
        return out;
    }

private:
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
            return "std::vector" + angled(type_of(m));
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
                       const std::string& cxx, int line)
    {
        // Depth first: a struct that holds another is reached after it, and so
        // is emitted after it.
        for (const ReqMember& m : members)
            if (m.kind == ReqMemberKind::Object || m.kind == ReqMemberKind::ObjectList)
                collect_owned(m.members, m.native, m.cxx, m.loc.line);

        if (native || cxx.empty() || owned_.count(cxx))
            return;
        owned_.insert(cxx);
        owned_order_.push_back({ cxx, line, &members });
    }

    void owned_structs(std::ostringstream& o)
    {
        for (const ReqBlock& b : f_.blocks)
            if (maps_json(b.result))
                collect_owned(b.res.members, b.res.native, b.res.cxx, b.result_loc.line);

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
                    o << " = " << (m.kind == ReqMemberKind::String ? cxx_string(m.def)
                                   : m.kind == ReqMemberKind::Int  ? "(" + int_literal(m.def) + ")"
                                                                   : m.def);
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
    {
        std::ostringstream o;
        banner(o);
        o << "#pragma once\n\n";
        o << "#include <stdint.h>\n\n";
        o << "#include <functional>\n";
        o << "#include <string>\n";
        o << "#include <vector>\n\n";
        o << "#include \"dil/net/dil_net_req.h\"\n";
        if (any_json())
            o << "#include \"dil/json/dil_json.h\"   // a mapped result\n";

        // What the .req's `native { }` blocks said: the app's own headers, so
        // that a result mapping into a class the app already has can see it.
        // Pasted into the header rather than the .cpp because the generated
        // classes may name those types.
        if (!f_.natives.empty())
        {
            o << "\n";
            for (const NativeBlock& nb : f_.natives)
            {
                o << "#line " << nb.line << " " << cxx_string(opt_.source_name) << "\n";
                o << nb.text;
                if (nb.text.empty() || nb.text.back() != '\n')
                    o << "\n";
            }
            const std::string so_far   = o.str();
            const long        newlines = (long)std::count(so_far.begin(), so_far.end(), '\n');
            o << "#line " << newlines + 2 << " " << cxx_string(opt_.header_name) << "\n";
        }

        o << "\nnamespace " << opt_.ns << " {\n";

        owned_structs(o);

        for (const ReqBlock& b : f_.blocks)
            block_header(o, b);

        o << "\n} // namespace " << opt_.ns << "\n";
        return o.str();
    }

    void block_header(std::ostringstream& o, const ReqBlock& b) const
    {
        const std::vector<const ReqField*> fields = sorted_fields(b);

        o << "\n//-----------------------------------------------------------------------------\n";
        o << "// " << b.name << " -- " << opt_.source_name << ":" << b.loc.line
          << ", registered as \"" << b.id << "\"\n";
        o << "//-----------------------------------------------------------------------------\n\n";

        o << "class " << b.name << "\n{\npublic:\n";

        // The Result: the facts every request carries, plus whatever the
        // `result` clause named.
        o << "    struct Result : ::dil::net::req::Outcome\n    {\n";
        switch (b.result)
        {
        case ReqResult::None:
            o << "        // No result clause: the facts, and the raw body.\n";
            break;
        case ReqResult::Text:
            o << "        std::string text;            // result string\n";
            break;
        case ReqResult::Bytes:
            o << "        std::vector<uint8_t> bytes;  // result bytearray\n";
            break;

        case ReqResult::Json:
            o << "        // result json object, untyped: the document as it came, so\n"
                 "        // nesting and types survive and a read cannot fail.\n";
            o << "        ::dil::json::Value json;\n";
            break;

        case ReqResult::JsonObject:
            o << "        // result json object, mapped into " << b.res.cxx << ".\n";
            o << "        " << type_of(b.res.native, b.res.cxx) << " value{};\n";
            break;

        case ReqResult::JsonArray:
            o << "        // result json array, one " << b.res.cxx << " an element.\n";
            o << "        std::vector" << angled(type_of(b.res.native, b.res.cxx))
              << " rows;\n";
            break;

        case ReqResult::JsonModel:
            o << "        // The rows went into " << b.res.model
              << ", on the frame thread; this is\n        // how many of them there were.\n";
            o << "        int row_count = 0;\n";
            break;

        case ReqResult::File:
            o << "        // result file " << cxx_string(b.res.file_dir) << " "
              << cxx_string(b.res.file_name) << ": written as the bytes arrived, so\n"
                 "        // the body was never held in memory. Empty when nothing was "
                 "written.\n";
            o << "        std::string path;        // what was written, whole\n";
            o << "        std::string filename;    // the last part of it\n";
            break;
        }
        o << "    };\n\n";

        o << "    " << b.name << "();\n\n";

        if (fields.empty())
            o << "    // This request declares no fields.\n\n";

        for (const ReqField* fp : fields)
        {
            const ReqField& f = *fp;
            o << "    // " << req_place_name(f.place) << " " << req_type_name(f.type) << " "
              << cxx_string(f.wire);
            if (required(f))
                o << ", required";
            else if (f.omit)
                o << ", left out when unset";
            if (!f.from.empty())
                o << ", from " << f.from;
            o << "\n";
            o << "    " << b.name << "& set_" << f.setter << "(" << param_type(f.type)
              << " v);\n";
        }

        o << "\n";
        if (b.url.set)
        {
            o << "    // Async, on the pool; the handler runs on the frame thread like every\n"
                 "    // other dil::net completion, exactly once -- including when the request\n"
                 "    // never went out, which comes back on the next frame.\n"
                 "    //\n"
                 "    // `on_progress` is dil::net's own: the frame thread, at most once a\n"
                 "    // frame, with the latest numbers. dil/net/dil_net_req_screen.h turns\n"
                 "    // one into a DIL screen's properties in a line.\n";
            o << "    ::dil::net::Handle send(std::function<void(const Result&)> on_done,\n"
                 "                            ::dil::net::ProgressHandler on_progress =\n"
                 "                                ::dil::net::ProgressHandler());\n\n";
            if (b.result == ReqResult::JsonObject)
            {
                o << "    // The same, filling an object the app already holds: members the\n"
                     "    // answer does not name are left exactly as they were. The mapping\n"
                     "    // runs on the frame thread rather than on the worker, because the\n"
                     "    // object is the app's -- the worker only parses -- so `obj` has to\n"
                     "    // still be there when the handler runs. Result::value stays empty:\n"
                     "    // what was read is in `obj`.\n";
                o << "    ::dil::net::Handle send_into(" << type_of(b.res.native, b.res.cxx)
                  << "& obj,\n"
                     "                                 std::function<void(const Result&)> "
                     "on_done,\n"
                     "                                 ::dil::net::ProgressHandler on_progress =\n"
                     "                                     ::dil::net::ProgressHandler());\n\n";
            }
            o << "    // Blocking, on the calling thread -- for code already off the frame "
                 "thread.\n";
            if (b.result == ReqResult::JsonModel)
                o << "    // The rows reach the model on this thread too, which is the one "
                     "thing\n    // it cannot do for you: call it from the frame thread, or "
                     "not at all.\n";
            o << "    Result send_blocking(::dil::net::ProgressHandler on_progress =\n"
                 "                             ::dil::net::ProgressHandler());\n\n";
            o << "    // What it would send, for a caller that wants something dil::net knows\n"
                 "    // about and .req does not. `why` and `message` say when it could not be\n"
                 "    // built at all.\n";
            o << "    ::dil::net::Request build(::dil::net::req::Failure* why = nullptr,\n"
                 "                              std::string* message = nullptr) const;\n\n";
        }
        else
        {
            o << "    // " << b.name
              << " declares no url, so there is nothing to send it to and no\n"
                 "    // send() here. Reuse it with `use request "
              << b.name << "` from a block that has one.\n\n";
        }

        o << "    // The descriptor: what the .req said, as static const data.\n";
        o << "    static const ::dil::net::req::RequestDesc& descriptor();\n\n";
        o << "    // The values set so far, for a caller that wants to look.\n";
        o << "    const ::dil::net::req::Bag& values() const { return bag_; }\n\n";
        o << "private:\n";
        o << "    ::dil::net::req::Bag bag_;\n";
        o << "};\n";
    }

    //-- the source -----------------------------------------------------------

    std::string source()
    {
        std::ostringstream o;
        banner(o);
        o << "#include \"" << opt_.header_name << "\"\n\n";
        if (any_json())
        {
            o << "// The mapping a `result json ...` compiles to: the parse, the JSON "
                 "Pointer\n"
                 "// lookup and the readers, plus DIL_REQ_SET, which is what decides between "
                 "a\n"
                 "// setter and a field. A translation unit of its own, so a .req with no "
                 "json\n"
                 "// result links no parser.\n";
            o << "#include \"dil/net/dil_net_req_json.h\"\n";
        }
        if (any_model())
            o << "#include \"dil/net/dil_net_req_model.h\"   // `into model`\n";
        o << "\n#include <memory>\n";
        o << "#include <utility>\n\n";
        o << "namespace " << opt_.ns << " {\n";
        o << "namespace {\n\n";
        o << "using ::dil::net::req::AuthKind;\n";
        o << "using ::dil::net::req::BodyKind;\n";
        o << "using ::dil::net::req::FieldDesc;\n";
        o << "using ::dil::net::req::FieldType;\n";
        o << "using ::dil::net::req::Place;\n";
        o << "using ::dil::net::req::RequestDesc;\n";
        o << "using ::dil::net::req::ResultKind;\n";
        if (any_json())
            o << "\nnamespace jmap = ::dil::net::req::map;\n";
        if (any_digest())
            o << "\n// Digest is answered by dil_net_digest.cpp, linked because this names it.\n"
                 "const bool kDigestOn = (::dil::net::enable_digest(), true);\n";
        if (any_phases())
            o << "\n// first-byte and stall timeouts are dil_net_watchdog.cpp, likewise.\n"
                 "const bool kPhasesOn = (::dil::net::enable_phase_timeouts(), true);\n";

        for (const ReqBlock& b : f_.blocks)
        {
            block_tables(o, b);
            block_mapping(o, b);
        }

        registry(o);

        o << "\n} // namespace\n";

        for (const ReqBlock& b : f_.blocks)
            block_source(o, b);

        o << "\n} // namespace " << opt_.ns << "\n";
        return o.str();
    }

    void block_tables(std::ostringstream& o, const ReqBlock& b)
    {
        const std::vector<const ReqField*> fields = sorted_fields(b);

        o << "\n//-- " << b.name << " " << rule(b.name.size() + 6) << "\n\n";

        // A list<string>'s default is a list, so it needs a table of its own.
        for (const ReqField* f : fields)
        {
            if (f->type != ReqType::StringList || f->def_list.empty())
                continue;
            o << "const char* const k" << b.name << "_" << f->setter << "_default[] = {";
            for (size_t i = 0; i < f->def_list.size(); ++i)
                o << (i ? ", " : " ") << cxx_string(f->def_list[i]);
            o << " };\n";
        }

        if (!b.settings.pins.empty())
        {
            o << "const char* const k" << b.name << "_pins[] = {";
            for (size_t i = 0; i < b.settings.pins.size(); ++i)
                o << (i ? ", " : " ") << cxx_string(b.settings.pins[i]);
            o << " };\n";
        }

        if (b.settings.ca_pem.set && !b.settings.ca_pem.v.empty())
        {
            o << "// " << opt_.source_name << ":" << b.settings.ca_from.loc.line << " -- "
              << b.settings.ca_from.v << ", read at build time so the device looks for no file\n";
            o << "const char k" << b.name << "_ca[] =\n";
            emit_long_string(o, b.settings.ca_pem.v);
            o << ";\n";
        }

        //-- the fields, sorted by name ---------------------------------------

        o << "\n// Sorted by name: the runtime's index_of() is a binary search over this.\n";
        if (fields.empty())
        {
            // The descriptor says nullptr itself: a named null here was a
            // const nobody read, and clang said so.
            o << "// " << b.name << " declares no fields.\n";
        }
        else
        {
            o << "const FieldDesc k" << b.name << "_fields[] = {\n";
            o << "    // name, default, list default, count, type, place, required, omit, "
                 "content type\n";
            for (const ReqField* f : fields)
            {
                o << "    { " << cxx_string(f->wire) << ", ";

                if (f->type == ReqType::StringList)
                    o << "nullptr, ";
                else if (f->has_default)
                    o << cxx_string(f->def) << ", ";
                else
                    o << "nullptr, ";

                if (f->type == ReqType::StringList && !f->def_list.empty())
                    o << "k" << b.name << "_" << f->setter << "_default, "
                      << f->def_list.size() << ", ";
                else
                    o << "nullptr, 0, ";

                o << type_enum(f->type) << ", " << place_enum(f->place) << ", "
                  << (required(*f) ? "true" : "false") << ", " << (f->omit ? "true" : "false")
                  << ", " << cxx_string(f->ctype) << ", " << (f->raw ? "true" : "false") << " },";
                o << "   // " << opt_.source_name << ":" << f->loc.line << ", set_" << f->setter
                  << "()\n";
            }
            o << "};\n";
        }

        //-- the descriptor ---------------------------------------------------

        const ReqSettings& s = b.settings;
        const int          m = b.verb.set ? b.verb.v : (int)dil::net::Method::Get;

        const int  redirects = s.redirects.set ? s.redirects.v : 10;
        const bool follow    = redirects > 0;

        o << "\nconst RequestDesc k" << b.name << "_desc = {\n";
        o << "    " << cxx_string(b.id) << ",   // id\n";
        o << "    " << cxx_string(b.name) << ",   // name\n";
        o << "    " << cxx_string(opt_.source_name) << ",   // file\n";
        o << "    " << b.loc.line << ",   // line\n";
        o << "    " << method_enum(m) << ",   // method\n";
        o << "    " << cxx_string(b.base.set ? b.base.v : std::string()) << ",   // base\n";
        o << "    " << cxx_string(b.url.set ? b.url.v : std::string()) << ",   // url\n";
        o << "    " << (fields.empty() ? "nullptr" : "k" + b.name + "_fields") << ",   // fields\n";
        o << "    " << fields.size() << ",   // field_count\n";
        o << "    " << (s.connect_ms.set ? s.connect_ms.v : 15000) << ",   // connect_timeout_ms\n";
        o << "    " << (s.read_ms.set ? s.read_ms.v : 30000) << ",   // read_timeout_ms\n";
        o << "    " << (s.first_byte_ms.set ? s.first_byte_ms.v : 0) << ",   // first_byte_timeout_ms\n";
        o << "    " << (s.stall_ms.set ? s.stall_ms.v : 0) << ",   // stall_timeout_ms\n";
        o << "    " << (s.retry.set ? s.retry.v : 0) << ",   // retry_attempts\n";
        o << "    " << (follow ? redirects : 0) << ",   // max_redirects\n";
        o << "    " << (follow ? "true" : "false") << ",   // follow_redirects\n";
        o << "    " << (s.cookies.set ? (s.cookies.v ? "true" : "false") : "true")
          << ",   // use_cookies\n";
        o << "    " << (b.discard.set && b.discard.v ? "true" : "false") << ",   // discard_body\n";
        o << "    " << cxx_string(s.proxy.set ? s.proxy.v : std::string()) << ",   // proxy\n";
        o << "    " << cxx_string(s.agent.set ? s.agent.v : std::string()) << ",   // agent\n";

        const int auth = s.auth.set ? s.auth.v : (int)ReqAuth::None;
        o << "    "
          << (auth == (int)ReqAuth::Bearer   ? "AuthKind::Bearer"
              : auth == (int)ReqAuth::Basic  ? "AuthKind::Basic"
              : auth == (int)ReqAuth::Digest ? "AuthKind::Digest"
              : auth == (int)ReqAuth::Any    ? "AuthKind::Any"
                                             : "AuthKind::None")
          << ",   // auth\n";
        o << "    " << cxx_string(s.auth_a.set ? s.auth_a.v : std::string()) << ",   // auth_a\n";
        o << "    " << cxx_string(s.auth_b.set ? s.auth_b.v : std::string()) << ",   // auth_b\n";

        if (s.pins.empty())
            o << "    nullptr, 0,   // tls_pins, tls_pin_count\n";
        else
            o << "    k" << b.name << "_pins, " << s.pins.size()
              << ",   // tls_pins, tls_pin_count\n";

        if (s.ca_pem.set && !s.ca_pem.v.empty())
            o << "    k" << b.name << "_ca,   // tls_ca_pem\n";
        else
            o << "    \"\",   // tls_ca_pem\n";

        o << "    " << (s.cleartext.set && s.cleartext.v ? "true" : "false")
          << ",   // tls_cleartext\n";
        o << "    " << body_enum(b.body.set ? b.body.v : (int)ReqBody::Form) << ",   // body\n";
        o << "    " << cxx_string(b.body_text.set ? b.body_text.v : std::string())
          << ",   // body_text\n";
        o << "    " << cxx_string(b.body_type.set ? b.body_type.v : std::string())
          << ",   // body_type\n";
        o << "    " << result_enum(b.result) << ",   // result\n";
        o << "    " << cxx_string(b.result == ReqResult::File ? b.res.file_dir : std::string())
          << ",   // file_dir\n";
        o << "    " << cxx_string(b.result == ReqResult::File ? b.res.file_name : std::string())
          << "   // file_name\n";
        o << "};\n";
    }

    // A PEM is longer than a line, and MSVC has a limit on a string literal's
    // length as well as on a line's, so it is broken into pieces the way the
    // file already breaks.
    static void emit_long_string(std::ostringstream& o, const std::string& text)
    {
        size_t at = 0;
        while (at < text.size())
        {
            size_t end = text.find('\n', at);
            if (end == std::string::npos)
                end = text.size();
            else
                ++end;
            o << "    " << cxx_string(text.substr(at, end - at)) << "\n";
            at = end;
        }
        if (text.empty())
            o << "    \"\"\n";
    }

    void registry(std::ostringstream& o) const
    {
        if (f_.blocks.empty())
            return;

        o << "\n//-- the registry ------------------------------------------------------------\n"
             "//\n"
             "// Every block carries an id, so every request can also be made by that id with\n"
             "// two maps of strings. What is emitted here is a pointer per block; the code\n"
             "// that walks it is dil_net_req_map.cpp, which an app that only uses the classes\n"
             "// above never reaches.\n\n";

        o << "const RequestDesc* const kAll[] = {\n";
        for (const ReqBlock& b : f_.blocks)
            o << "    &k" << b.name << "_desc,\n";
        o << "};\n\n";

        o << "struct Register\n"
             "{\n"
             "    Register() { ::dil::net::req::register_requests(kAll, sizeof(kAll) / "
             "sizeof(kAll[0])); }\n"
             "};\n"
             "const Register g_register;\n";
    }

    void block_source(std::ostringstream& o, const ReqBlock& b)
    {
        const std::vector<const ReqField*> fields = sorted_fields(b);

        o << "\n//-- " << b.name << " " << rule(b.name.size() + 6) << "\n\n";

        o << b.name << "::" << b.name << "()\n    : bag_(&k" << b.name << "_desc)\n{\n}\n\n";

        o << "const ::dil::net::req::RequestDesc& " << b.name << "::descriptor()\n{\n    return k"
          << b.name << "_desc;\n}\n";

        for (size_t i = 0; i < fields.size(); ++i)
        {
            const ReqField& f = *fields[i];
            o << "\n" << b.name << "& " << b.name << "::set_" << f.setter << "("
              << param_type(f.type) << " v)\n{\n";
            if (f.type == ReqType::StringList)
                o << "    bag_.put_list(" << i << ", std::move(v));\n";
            else if (f.type == ReqType::String || f.type == ReqType::File)
                o << "    bag_.put(" << i << ", std::move(v));\n";
            else
                o << "    bag_.put(" << i << ", ::dil::net::req::detail::text_of(v));\n";
            o << "    return *this;\n}\n";
        }

        if (!b.url.set)
            return;

        if (maps_json(b.result))
        {
            json_source(o, b);
            build_source(o, b);
            return;
        }
        if (b.result == ReqResult::File)
        {
            file_source(o, b);
            build_source(o, b);
            return;
        }

        const char* payload = b.result == ReqResult::Text    ? "r.text"
                              : b.result == ReqResult::Bytes ? "r.bytes"
                                                             : nullptr;

        //-- send -------------------------------------------------------------

        o << "\n::dil::net::Handle " << b.name
          << "::send(std::function<void(const Result&)> on_done,\n"
          << std::string(b.name.size() + 25, ' ')
          << "::dil::net::ProgressHandler on_progress)\n{\n";
        o << "    return ::dil::net::req::send(k" << b.name << "_desc, bag_,\n";
        o << "        [on_done](::dil::net::req::Outcome&& o) {\n";
        o << "            Result r;\n";
        o << "            static_cast<::dil::net::req::Outcome&>(r) = std::move(o);\n";
        if (payload)
            o << "            ::dil::net::req::detail::take_body(r, k" << b.name
              << "_desc.discard_body, " << payload << ");\n";
        else if (b.discard.set && b.discard.v)
            o << "            r.body.clear();\n";
        o << "            if (on_done)\n                on_done(r);\n";
        o << "        },\n";
        o << "        ::dil::net::Transform(), std::move(on_progress));\n}\n";

        //-- send_blocking ----------------------------------------------------

        o << "\n" << b.name << "::Result " << b.name
          << "::send_blocking(::dil::net::ProgressHandler on_progress)\n{\n";
        o << "    Result r;\n";
        o << "    static_cast<::dil::net::req::Outcome&>(r) =\n"
             "        ::dil::net::req::send_blocking(k"
          << b.name << "_desc, bag_, ::dil::net::Transform(), std::move(on_progress));\n";
        if (payload)
            o << "    ::dil::net::req::detail::take_body(r, k" << b.name << "_desc.discard_body, "
              << payload << ");\n";
        else if (b.discard.set && b.discard.v)
            o << "    r.body.clear();\n";
        o << "    return r;\n}\n";

        build_source(o, b);
    }

    // send() and send_blocking() for a `result file`. The bytes never reach
    // this layer at all: dil::net writes them as they arrive, and what comes
    // back through the worker hook is where they went.
    void file_source(std::ostringstream& o, const ReqBlock& b) const
    {
        o << "\n::dil::net::Handle " << b.name
          << "::send(std::function<void(const Result&)> on_done,\n"
          << std::string(b.name.size() + 25, ' ')
          << "::dil::net::ProgressHandler on_progress)\n{\n";
        o << "    // Where the file went, from the worker that wrote it: the handler is\n"
             "    // handed a path rather than a Response, and this is what carries it.\n";
        o << "    auto st_ = std::make_shared< ::dil::net::req::detail::Fetched >();\n\n";
        o << "    return ::dil::net::req::send(k" << b.name << "_desc, bag_,\n";
        o << "        [on_done, st_](::dil::net::req::Outcome&& o_) {\n";
        o << "            Result r;\n";
        o << "            static_cast<::dil::net::req::Outcome&>(r) = std::move(o_);\n";
        o << "            ::dil::net::req::detail::apply_file(r, *st_);\n";
        o << "            r.path     = std::move(st_->path);\n";
        o << "            r.filename = std::move(st_->filename);\n";
        o << "            if (on_done)\n                on_done(r);\n";
        o << "        },\n";
        o << "        [st_](::dil::net::Response& res_) {\n";
        o << "            ::dil::net::req::detail::take_file(res_, *st_);\n";
        o << "        },\n";
        o << "        std::move(on_progress));\n}\n";

        o << "\n" << b.name << "::Result " << b.name
          << "::send_blocking(::dil::net::ProgressHandler on_progress)\n{\n";
        o << "    Result r;\n";
        o << "    ::dil::net::req::detail::Fetched st_;\n\n";
        o << "    static_cast<::dil::net::req::Outcome&>(r) =\n";
        o << "        ::dil::net::req::send_blocking(k" << b.name << "_desc, bag_,\n";
        o << "            [&st_](::dil::net::Response& res_) {\n";
        o << "                ::dil::net::req::detail::take_file(res_, st_);\n";
        o << "            },\n";
        o << "            std::move(on_progress));\n\n";
        o << "    ::dil::net::req::detail::apply_file(r, st_);\n";
        o << "    r.path     = std::move(st_.path);\n";
        o << "    r.filename = std::move(st_.filename);\n";
        o << "    return r;\n}\n";
    }

    void build_source(std::ostringstream& o, const ReqBlock& b) const
    {
        o << "\n::dil::net::Request " << b.name
          << "::build(::dil::net::req::Failure* why, std::string* message) const\n{\n";
        o << "    ::dil::net::Request r;\n";
        o << "    ::dil::net::req::Failure mine = ::dil::net::req::Failure::None;\n";
        o << "    std::string             text;\n";
        o << "    ::dil::net::req::build(k" << b.name << "_desc, bag_, r, mine, text);\n";
        o << "    if (why)\n        *why = mine;\n";
        o << "    if (message)\n        *message = text;\n";
        o << "    return r;\n}\n";
    }

    //-- the answer, per block ------------------------------------------------

    bool any_json() const
    {
        for (const ReqBlock& b : f_.blocks)
            if (maps_json(b.result))
                return true;
        return false;
    }

    // Digest and two-phase timeouts are optional translation units in dil::net;
    // a .req that names neither links neither. The generated code asks for them
    // once, at start-up, and build() only sets plain fields.
    bool any_digest() const
    {
        for (const ReqBlock& b : f_.blocks)
            if (b.settings.auth.set && (b.settings.auth.v == (int)ReqAuth::Digest ||
                                        b.settings.auth.v == (int)ReqAuth::Any))
                return true;
        return false;
    }

    bool any_phases() const
    {
        for (const ReqBlock& b : f_.blocks)
            if ((b.settings.first_byte_ms.set && b.settings.first_byte_ms.v > 0) ||
                (b.settings.stall_ms.set && b.settings.stall_ms.v > 0))
                return true;
        return false;
    }

    bool any_model() const
    {
        for (const ReqBlock& b : f_.blocks)
            if (b.result == ReqResult::JsonModel && b.url.set)
                return true;
        return false;
    }

    // "< T >" -- the space keeps `<::app::Person>` from reading as a digraph,
    // and reads better besides.
    static std::string angled(const std::string& t) { return "< " + t + " >"; }

    // What the worker fills in and the frame thread takes: one type per result
    // form.
    std::string payload_of(const ReqBlock& b) const
    {
        switch (b.result)
        {
        case ReqResult::Json:       return "::dil::json::Value";
        case ReqResult::JsonObject: return type_of(b.res.native, b.res.cxx);
        case ReqResult::JsonArray:
        case ReqResult::JsonModel:  return "std::vector" + angled(type_of(b.res.native, b.res.cxx));
        default:                    break;
        }
        return "::dil::json::Value";
    }

    // "the result of GetPerson", "the rows of ListPeople at /people".
    std::string result_where(const ReqBlock& b) const
    {
        std::string w = is_array(b.result) ? "the rows of " + b.name : "the result of " + b.name;
        if (b.res.has_path && !b.res.path.empty())
            w += " at " + b.res.path;
        return w;
    }

    // The mapping functions for a block's result, and the one thing the worker
    // does with the answer.
    void block_mapping(std::ostringstream& o, const ReqBlock& b)
    {
        if (!maps_json(b.result) || !b.url.set)
            return;

        o << "\n//-- " << b.name << "'s answer " << rule(b.name.size() + 16) << "\n";

        std::string fn;
        if (b.result != ReqResult::Json)
            fn = map_fn(o, b, b.res.native, b.res.cxx, b.res.members, b.result_loc.line);
        map_fn_[b.name] = fn;

        const std::string pay   = payload_of(b);
        const std::string where = cxx_string(result_where(b));
        const bool        drop  = b.discard.set && b.discard.v;

        o << "\n// Everything done with " << b.name
          << "'s answer on the worker that fetched it:\n"
             "// off the frame thread, before the handler is queued.\n";
        o << "void read_" << b.name << "(::dil::net::Response& res_, jmap::Mapped" << angled(pay)
          << "& st_)\n{\n";
        o << "    if (res_.ok())\n    {\n";

        switch (b.result)
        {
        case ReqResult::Json:
            o << "        jmap::parse(res_.body, st_.value, st_.ctx);\n";
            break;

        case ReqResult::JsonObject:
            o << "        ::dil::json::Value doc_;\n";
            o << "        if (jmap::parse(res_.body, doc_, st_.ctx) &&\n";
            o << "            jmap::expect_object(doc_, " << where << ", st_.ctx))\n";
            o << "            " << fn << "(doc_, st_.value, st_.ctx);\n";
            break;

        case ReqResult::JsonArray:
        case ReqResult::JsonModel:
            o << "        ::dil::json::Value doc_;\n";
            o << "        if (jmap::parse(res_.body, doc_, st_.ctx))\n        {\n";
            o << "            bool f_ = false;\n";
            o << "            const ::dil::json::Value& a_ = jmap::at(doc_, "
              << cxx_string(b.res.path) << ", f_);\n";
            o << "            if (!f_)\n";
            o << "                jmap::absent(st_.ctx, " << where << ");\n";
            o << "            else if (jmap::expect_array(a_, " << where << ", st_.ctx))\n";
            o << "            {\n";
            o << "                st_.value.reserve(a_.size());\n";
            o << "                for (const ::dil::json::Value& e_ : a_)\n                {\n";
            o << "                    " << type_of(b.res.native, b.res.cxx) << " one_{};\n";
            o << "                    if (!" << fn << "(e_, one_, st_.ctx))\n";
            o << "                    {\n";
            o << "                        // A row that will not map fails the answer: half a\n"
                 "                        // list is worse than none, and the ctx says which "
                 "row's\n                        // member it was.\n";
            o << "                        st_.value.clear();\n";
            o << "                        break;\n";
            o << "                    }\n";
            o << "                    st_.value.push_back(std::move(one_));\n";
            o << "                }\n            }\n";
            o << "        }\n";
            break;

        default:
            break;
        }

        o << "    }\n";
        if (drop)
            o << "\n    // `discard body`: the bytes have been read, and this is the one way "
                 "a\n    // large answer is not held twice while the handler runs.\n"
                 "    res_.body.clear();\n    res_.body.shrink_to_fit();\n";
        o << "}\n";

        // send_into() maps on the frame thread, so its worker step only parses.
        if (b.result == ReqResult::JsonObject)
        {
            o << "\n// What send_into() does on the worker: parse, and no more. The walk into\n"
                 "// the app's own object happens on the frame thread.\n";
            o << "void parse_" << b.name
              << "(::dil::net::Response& res_, jmap::Mapped< ::dil::json::Value >& st_)\n{\n";
            o << "    if (res_.ok())\n";
            o << "        jmap::parse(res_.body, st_.value, st_.ctx);\n";
            if (drop)
                o << "    res_.body.clear();\n    res_.body.shrink_to_fit();\n";
            o << "}\n";
        }
    }

    // What the handler does with what the worker left: the payload, and for
    // `into model` the one step that had to wait for the frame thread.
    void take_result(std::ostringstream& o, const ReqBlock& b, const char* pad, const char* get)
    {
        switch (b.result)
        {
        case ReqResult::Json:
            o << pad << "r.json = std::move(" << get << "value);\n";
            break;

        case ReqResult::JsonObject:
            o << pad << "r.value = std::move(" << get << "value);\n";
            break;

        case ReqResult::JsonArray:
            o << pad << "r.rows = std::move(" << get << "value);\n";
            break;

        case ReqResult::JsonModel:
        {
            o << pad << "// " << opt_.source_name << ":" << b.res.model_loc.line
              << " -- into model " << cxx_string(b.res.model) << ". Here and not on the\n"
              << pad << "// worker: it is rows a view is built from, and listeners hear about\n"
              << pad << "// it. A request that failed leaves the model exactly as it was.\n";
            o << pad << "if (r.success)\n" << pad << "{\n";
            o << pad << "    r.row_count = (int)" << get << "value.size();\n";
            if (b.res.key.empty())
                o << pad << "    ::dil::net::req::fill_model(" << b.res.model << ", std::move("
                  << get << "value));\n";
            else
            {
                o << pad << "    ::dil::net::req::merge_model(" << b.res.model << ", std::move("
                  << get << "value),\n";
                o << pad << "        [](const " << type_of(b.res.native, b.res.cxx)
                  << "& row_) { return DIL_REQ_GET(row_, " << b.res.key << "); });\n";
            }
            o << pad << "}\n";
            break;
        }

        default:
            break;
        }
    }

    // send(), send_into() and send_blocking() for a mapped result.
    void json_source(std::ostringstream& o, const ReqBlock& b)
    {
        const std::string pay = payload_of(b);
        const std::string st  = "jmap::Mapped" + angled(pay);

        //-- send -------------------------------------------------------------

        o << "\n::dil::net::Handle " << b.name
          << "::send(std::function<void(const Result&)> on_done,\n"
          << std::string(b.name.size() + 25, ' ')
          << "::dil::net::ProgressHandler on_progress)\n{\n";
        o << "    // The mapping's own state, shared with the worker step below: the "
             "worker\n    // fills it, the handler takes it, and the request's own "
             "reference is the\n    // last one to go.\n";
        o << "    auto st_ = std::make_shared" << angled(st) << "();\n\n";
        o << "    return ::dil::net::req::send(k" << b.name << "_desc, bag_,\n";
        o << "        [on_done, st_](::dil::net::req::Outcome&& o_) {\n";
        o << "            Result r;\n";
        o << "            static_cast<::dil::net::req::Outcome&>(r) = std::move(o_);\n";
        o << "            jmap::apply(r, st_->ctx);\n";
        take_result(o, b, "            ", "st_->");
        o << "            if (on_done)\n                on_done(r);\n";
        o << "        },\n";
        o << "        [st_](::dil::net::Response& res_) { read_" << b.name
          << "(res_, *st_); },\n";
        o << "        std::move(on_progress));\n}\n";

        //-- send_into --------------------------------------------------------

        if (b.result == ReqResult::JsonObject)
        {
            const std::string where = cxx_string(result_where(b));

            o << "\n::dil::net::Handle " << b.name << "::send_into("
              << type_of(b.res.native, b.res.cxx) << "& obj,\n"
              // Lined up under the first argument: "::dil::net::Handle " is 19
              // and "::send_into(" is 12.
              << std::string(b.name.size() + 31, ' ')
              << "std::function<void(const Result&)> on_done,\n"
              << std::string(b.name.size() + 31, ' ')
              << "::dil::net::ProgressHandler on_progress)\n{\n";
            o << "    auto  st_ = std::make_shared< jmap::Mapped< ::dil::json::Value > >();\n";
            o << "    auto* to_ = &obj;\n\n";
            o << "    return ::dil::net::req::send(k" << b.name << "_desc, bag_,\n";
            o << "        [on_done, st_, to_](::dil::net::req::Outcome&& o_) {\n";
            o << "            Result r;\n";
            o << "            static_cast<::dil::net::req::Outcome&>(r) = std::move(o_);\n";
            o << "            jmap::apply(r, st_->ctx);\n";
            o << "            if (r.success)\n            {\n";
            o << "                // The app's object, on the app's thread.\n";
            o << "                jmap::Ctx c_;\n";
            o << "                if (jmap::expect_object(st_->value, " << where << ", c_))\n";
            o << "                    " << map_fn_[b.name] << "(st_->value, *to_, c_);\n";
            o << "                jmap::apply(r, c_);\n";
            o << "            }\n";
            o << "            if (on_done)\n                on_done(r);\n";
            o << "        },\n";
            o << "        [st_](::dil::net::Response& res_) { parse_" << b.name
              << "(res_, *st_); },\n";
            o << "        std::move(on_progress));\n}\n";
        }

        //-- send_blocking ----------------------------------------------------

        o << "\n" << b.name << "::Result " << b.name
          << "::send_blocking(::dil::net::ProgressHandler on_progress)\n{\n";
        o << "    Result r;\n";
        o << "    " << st << " st_;\n\n";
        o << "    static_cast<::dil::net::req::Outcome&>(r) =\n";
        o << "        ::dil::net::req::send_blocking(k" << b.name << "_desc, bag_,\n";
        o << "            [&st_](::dil::net::Response& res_) { read_" << b.name
          << "(res_, st_); },\n";
        o << "            std::move(on_progress));\n\n";
        o << "    jmap::apply(r, st_.ctx);\n";
        take_result(o, b, "    ", "st_.");
        o << "    return r;\n}\n";
    }

    void banner(std::ostringstream& o) const
    {
        o << "// Generated by dilc from " << opt_.source_name << " -- do not edit.\n"
          << "//\n"
          << "// One class per request block, with the descriptor it was compiled to. The\n"
          << "// .req itself does not reach the device: what does is the table below.\n\n";
    }

    // A struct dilc writes: its name, the line that asked for it, and what it
    // holds. Kept in the order they were reached, innermost first, so a struct
    // that holds another is emitted after it.
    struct Owned
    {
        std::string                   name;
        int                           line;
        const std::vector<ReqMember>* members;
    };

    const ReqFile&        f_;
    const ReqEmitOptions& opt_;

    std::set<std::string>              owned_;
    std::vector<Owned>                 owned_order_;
    std::map<std::string, std::string> map_fn_;   // a block's top-level mapping function
    int                                fns_ = 0;
};

} // namespace

ReqOutput req_emit(const ReqFile& f, const ReqEmitOptions& opt)
{
    return Emitter(f, opt).run();
}

//-----------------------------------------------------------------------------
// The same file, as something a person can run
//-----------------------------------------------------------------------------
//
// Two more files beside the generated code, compiled into nothing: a .http an
// editor executes a block of at a time, and a shell script of curl lines. What
// they are for is the moment a request does not do what the .req says it
// should -- being able to fire exactly what the app fires, by hand, from the
// same declaration, without writing it out again.
//
// A declared value is printed as the block wrote it; a field the caller has to
// set is left as the {Name} the .req itself spells it with, which reads as a
// placeholder in both formats. A credential is <redacted> unless dilc was
// given --dump-secrets, because these files sit in the build directory and
// travel more easily than a .req does.

namespace {

// "https://x/y" and not "people/{Number}": whether a url stands on its own.
bool absolute_url(const std::string& url)
{
    const size_t at = url.find("://");
    if (at == std::string::npos || at == 0)
        return false;
    for (size_t i = 0; i < at; ++i)
    {
        const char c = url[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.';
        if (!ok)
            return false;
    }
    return true;
}

// A JSON string literal, which is not quite a C++ one: a control character is
// \u0000 rather than \x00.
std::string json_quoted(const std::string& s)
{
    std::string out = "\"";
    for (char c : s)
    {
        switch (c)
        {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if ((unsigned char)c < 0x20)
            {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", (unsigned char)c);
                out += buf;
            }
            else
                out += c;
            break;
        }
    }
    return out + "\"";
}

// Lower case, for looking at a name rather than reading it.
std::string lowered(const std::string& s)
{
    std::string out = s;
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    return out;
}

// What is not printed without --dump-secrets. Deliberately a little eager: a
// header called "X-Api-Key" and one called "Session-Token" are both worth
// keeping out of a file that lands in a build directory.
bool looks_secret(const std::string& name)
{
    static const char* const kWords[] = { "token",    "secret", "password", "passwd",
                                          "apikey",   "key",    "auth",     "credential",
                                          "session",  "cookie", "signature" };
    const std::string        n        = lowered(name);
    for (const char* w : kWords)
        if (n.find(w) != std::string::npos)
            return true;
    return false;
}

// A value as a .http or a curl line shows it.
std::string shown(const std::string& name, const std::string& value, bool secrets)
{
    if (secrets || value.empty() || !looks_secret(name))
        return value;
    return "<redacted>";
}

// A url as either shows it: the user and password written into it, and a query
// value whose name looks secret, redacted. A {Name} the caller fills stays.
std::string shown_url(const std::string& url, bool secrets)
{
    if (secrets)
        return url;
    std::string  out    = url;
    const size_t scheme = out.find("://");
    if (scheme != std::string::npos)
    {
        const size_t at  = scheme + 3;
        const size_t end = (std::min)(out.find_first_of("/?#", at), out.size());
        const size_t who = end > at ? out.rfind('@', end - 1) : std::string::npos;
        if (who != std::string::npos && who > at && out.find('{', at) >= who)
            out.replace(at, who - at, "<redacted>");
    }
    const size_t q = out.find('?');
    if (q == std::string::npos)
        return out;
    const size_t end  = (std::min)(out.find('#', q), out.size());
    std::string  kept = out.substr(0, q + 1);
    for (size_t i = q + 1; i <= end;)
    {
        const size_t stop = (std::min)(out.find('&', i), end);
        const size_t eq   = out.find('=', i);
        if (eq < stop && (eq + 1 == stop || out[eq + 1] != '{'))
            kept += out.substr(i, eq + 1 - i) +
                    shown(out.substr(i, eq - i), out.substr(eq + 1, stop - eq - 1), false);
        else
            kept += out.substr(i, stop - i);
        if (stop < end)
            kept += '&';
        i = stop + 1;
    }
    return kept + out.substr(end);
}

// 'a b' for a shell, with the one escape a single-quoted string needs.
std::string shell_quoted(const std::string& s)
{
    std::string out = "'";
    for (char c : s)
    {
        if (c == '\'')
            out += "'\\''";
        else
            out += c;
    }
    return out + "'";
}

// base + url, the way the device joins them: a faithful copy of
// dil::net::Url::resolve (dil/net/dil_net.cpp) -- dilc links none of dil_net,
// so the rules are restated here and the two must agree; a change there is a
// change here (dilc review pass 2, 2026-10-18). An absolute url stands on its
// own; "//host/x" keeps only the scheme; "/x" replaces the base's whole path;
// anything else replaces the LAST segment of the base's path; "." and ".."
// flatten.
std::string joined_url(const ReqBlock& b)
{
    const std::string url = b.url.set ? b.url.v : std::string();
    if (!b.base.set || url.empty() || absolute_url(url))
        return url;

    // The base's origin and path. A base that is not an absolute URL -- a
    // {Hole} the caller fills, past an error -- has no path to resolve
    // against, so it joins with one slash, which is all that can be said.
    const size_t scheme_at = b.base.v.find("://");
    if (scheme_at == std::string::npos)
    {
        std::string base = b.base.v;
        while (!base.empty() && base.back() == '/')
            base.pop_back();
        return url[0] == '/' ? base + url : base + "/" + url;
    }

    const size_t      stop   = b.base.v.find_first_of("/?#", scheme_at + 3);
    const std::string origin = stop == std::string::npos ? b.base.v : b.base.v.substr(0, stop);

    // The base's fragment never survives a join; its query survives only a
    // reference that is a fragment alone (RFC 3986 5.2.2, as Url::resolve).
    std::string base_path = "/", base_query;
    if (stop != std::string::npos)
    {
        std::string tail = b.base.v.substr(stop);
        const size_t h   = tail.find('#');
        if (h != std::string::npos)
            tail.resize(h);
        const size_t q = tail.find('?');
        if (q != std::string::npos)
        {
            base_query = tail.substr(q);
            tail.resize(q);
        }
        if (!tail.empty() && tail[0] == '/')
            base_path = tail;
    }
    // "mailto:x": a scheme of its own, shown as written (the device refuses it).
    {
        size_t i = 0;
        while (i < url.size() && ((url[i] >= 'a' && url[i] <= 'z') || (url[i] >= 'A' && url[i] <= 'Z') ||
                                  (i > 0 && ((url[i] >= '0' && url[i] <= '9') || url[i] == '+' ||
                                             url[i] == '-' || url[i] == '.'))))
            ++i;
        if (i > 0 && i < url.size() && url[i] == ':')
            return url;
    }

    std::string rest = url;
    std::string frag, query;
    const size_t hash = rest.find('#');
    if (hash != std::string::npos)
    {
        frag = rest.substr(hash);
        rest.resize(hash);
    }
    const size_t question = rest.find('?');
    if (question != std::string::npos)
    {
        query = rest.substr(question);
        rest.resize(question);
    }

    // "//host/path" -- the scheme is inherited, nothing else is.
    if (rest.size() >= 2 && rest[0] == '/' && rest[1] == '/')
        return b.base.v.substr(0, scheme_at + 1) + url;

    if (rest.empty())   // same path, new query or fragment ("#x" keeps the base's query)
        return origin + base_path + (url[0] == '#' ? base_query : query) + frag;

    std::string path;
    if (rest[0] == '/')
        path = rest;
    else
    {
        // Relative to the directory the base's path is in.
        std::string  dir = base_path;
        const size_t cut = dir.rfind('/');
        dir.resize(cut == std::string::npos ? 0 : cut + 1);
        if (dir.empty())
            dir = "/";
        path = dir + rest;
    }

    // Flatten "." and ".." exactly as Url::resolve does, so the file shows the
    // path the server will see -- in a rooted path too, which the device did
    // not flatten until dilc review 2026-10-28b made the two agree.
    std::vector<std::string> parts;
    size_t i = 1;   // the path always starts with '/'
    while (i <= path.size())
    {
        const size_t      slash = path.find('/', i);
        const size_t      end   = slash == std::string::npos ? path.size() : slash;
        const std::string seg   = path.substr(i, end - i);
        if (seg == "..")
        {
            if (!parts.empty())
                parts.pop_back();
        }
        else if (seg != ".")
            parts.push_back(seg);
        if (slash == std::string::npos)
        {
            if (seg == "." || seg == "..")
                parts.push_back(std::string());   // "/a/b/.." is "/a/", as Url::resolve has it
            break;
        }
        i = slash + 1;
    }
    path = "/";
    for (size_t k = 0; k < parts.size(); ++k)
    {
        path += parts[k];
        if (k + 1 < parts.size())
            path += '/';
    }
    return origin + path + query + frag;
}

// What a field is worth in a printed request: its default, or the {Name} that
// says the caller supplies it. `have` is false for a field that is simply left
// out when it was never set.
std::string field_value(const ReqField& f, bool secrets, bool& have)
{
    have = true;
    if (f.has_default)
        return shown(f.wire, f.def, secrets);
    if (f.omit)
    {
        have = false;   // `: null` -- not there unless the caller sets it
        return std::string();
    }
    return "{" + f.wire + "}";   // required, and the .req's own spelling for it
}

// A declared value as the device puts it in a query or a form: percent-encoded
// (RFC 3986 unreserved kept), except the {Name} placeholders the printout uses
// for what the caller supplies and the <redacted> stand-in, which stay
// readable (dilc review 2026-10-19 RN-12).
std::string pct_shown(const std::string& v)
{
    static const char* const kHex = "0123456789ABCDEF";
    std::string              out;
    for (size_t i = 0; i < v.size(); ++i)
    {
        const char c = v[i];
        if (c == '{')
        {
            const size_t close = v.find('}', i);
            if (close != std::string::npos)
            {
                out.append(v, i, close - i + 1);
                i = close;
                continue;
            }
        }
        if (v.compare(i, 10, "<redacted>") == 0)
        {
            out += "<redacted>";
            i += 9;
            continue;
        }
        const unsigned char u = (unsigned char)c;
        if ((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') ||
            u == '-' || u == '.' || u == '_' || u == '~')
            out += c;
        else
        {
            out += '%';
            out += kHex[u >> 4];
            out += kHex[u & 15];
        }
    }
    return out;
}

// The query string a block's `param get` fields come to, without the '?'.
std::string query_of(const ReqBlock& b, bool secrets)
{
    std::string q;
    auto        add = [&](const std::string& n, const std::string& v) {
        if (!q.empty())
            q += "&";
        q += pct_shown(n) + "=" + pct_shown(v);
    };

    for (const ReqField& f : b.fields)
    {
        if (f.place != ReqPlace::Query)
            continue;
        if (f.type == ReqType::StringList)
        {
            if (f.def_list.empty())
                add(f.wire, "{" + f.wire + "}");
            for (const std::string& one : f.def_list)
                add(f.wire, shown(f.wire, one, secrets));
            continue;
        }
        bool              have = false;
        const std::string v    = field_value(f, secrets, have);
        if (have)
            add(f.wire, v);
    }
    return q;
}

struct Printed
{
    std::string              name;    // a field's wire name
    std::string              value;
    const ReqField*          f = nullptr;
};

// The post params, flattened the way the runtime flattens them.
std::vector<Printed> post_of(const ReqBlock& b, bool secrets)
{
    std::vector<Printed> out;
    for (const ReqField& f : b.fields)
    {
        if (f.place != ReqPlace::Post)
            continue;
        if (f.type == ReqType::StringList)
        {
            if (f.def_list.empty())
                out.push_back({ f.wire, "{" + f.wire + "}", &f });
            for (const std::string& one : f.def_list)
                out.push_back({ f.wire, shown(f.wire, one, secrets), &f });
            continue;
        }
        bool              have = false;
        const std::string v    = field_value(f, secrets, have);
        if (have)
            out.push_back({ f.wire, v, &f });
    }
    return out;
}

// The headers a block sends, auth first, exactly as build() orders them.
std::vector<Printed> headers_of(const ReqBlock& b, bool secrets, bool with_auth = true)
{
    std::vector<Printed> out;

    const ReqSettings& s = b.settings;
    if (with_auth && s.auth.set && s.auth.v == (int)ReqAuth::Bearer)
        out.push_back({ "Authorization",
                        "Bearer " + (secrets ? s.auth_a.v : std::string("<redacted>")), nullptr });
    else if (with_auth && s.auth.set && s.auth.v == (int)ReqAuth::Basic)
        // "Basic <user> <password>", which is the form a REST client turns
        // into the header itself. Digest and Any have no header to print --
        // it answers the server's challenge -- so http_block() writes a
        // comment for them instead.
    {
        out.push_back({ "Authorization",
                        secrets ? "Basic " + s.auth_a.v + " " + s.auth_b.v
                                : std::string("Basic <redacted> <redacted>"),
                        nullptr });
    }

    for (const ReqField& f : b.fields)
    {
        if (f.place != ReqPlace::Header)
            continue;
        if (f.type == ReqType::StringList)
        {
            for (const std::string& one : f.def_list)
                out.push_back({ f.wire, shown(f.wire, one, secrets), &f });
            if (f.def_list.empty())
                out.push_back({ f.wire, "{" + f.wire + "}", &f });
            continue;
        }
        bool              have = false;
        const std::string v    = field_value(f, secrets, have);
        if (have)
            out.push_back({ f.wire, v, &f });
    }

    if (s.agent.set && !s.agent.v.empty())
        out.push_back({ "User-Agent", s.agent.v, nullptr });
    return out;
}

const char* kBoundary = "DilReqBoundary";

ReqBody body_of(const ReqBlock& b) { return b.body.set ? (ReqBody)b.body.v : ReqBody::Form; }

bool takes_body(const ReqBlock& b)
{
    const dil::net::Method m =
        (dil::net::Method)(b.verb.set ? b.verb.v : (int)dil::net::Method::Get);
    return m == dil::net::Method::Post || m == dil::net::Method::Put ||
           m == dil::net::Method::Patch;
}

// The JSON a `body json` sends, from the declared values.
std::string json_body(const std::vector<Printed>& post)
{
    std::string out = "{";
    std::string list_name;
    for (const Printed& p : post)
    {
        const bool is_list = p.f && p.f->type == ReqType::StringList;
        if (is_list)
        {
            if (list_name != p.name)
            {
                if (!list_name.empty())
                    out += "]";
                if (out.size() > 1)
                    out += ", ";
                list_name = p.name;
                out += json_quoted(p.name) + ": [";
            }
            else
                out += ", ";
            out += json_quoted(p.value);
            continue;
        }
        if (!list_name.empty())
        {
            out += "]";
            list_name.clear();
        }
        if (out.size() > 1)
            out += ", ";
        out += json_quoted(p.name) + ": ";
        const bool bare = p.f && (p.f->type == ReqType::Int || p.f->type == ReqType::Real ||
                                  p.f->type == ReqType::Bool) &&
                          p.f->has_default;
        out += bare ? p.value : json_quoted(p.value);
    }
    if (!list_name.empty())
        out += "]";
    return out + "}";
}

//-- the .http file -----------------------------------------------------------

void http_block(std::ostringstream& o, const ReqBlock& b, bool secrets)
{
    o << "\n### " << b.name << "   -- id " << b.id << "\n";

    if (!b.url.set)
    {
        o << "# " << b.name << " declares no url: it is a block other blocks reuse,\n"
          << "# and there is nothing to send.\n";
        return;
    }

    const int         m     = b.verb.set ? b.verb.v : (int)dil::net::Method::Get;
    const std::string query = query_of(b, secrets);

    const ReqSettings& s = b.settings;
    if (s.auth.set && (s.auth.v == (int)ReqAuth::Digest || s.auth.v == (int)ReqAuth::Any))
        o << "# " << (s.auth.v == (int)ReqAuth::Digest ? "digest" : "digest or basic")
          << " auth answers the server's challenge, so there is no header to write here: curl "
          << (s.auth.v == (int)ReqAuth::Digest ? "--digest" : "--anyauth") << " -u '"
          << (secrets ? s.auth_a.v + ":" + s.auth_b.v : std::string("<redacted>:<redacted>"))
          << "' (see the .req.curl.sh)\n";

    o << req_method_name(m) << " " << shown_url(joined_url(b), secrets);
    if (!query.empty())
        o << "?" << query;
    o << "\n";

    for (const Printed& h : headers_of(b, secrets))
        o << h.name << ": " << h.value << "\n";

    const std::string declared = b.body_type.set ? b.body_type.v : std::string();

    if (!takes_body(b))
    {
        if (b.result == ReqResult::File)
            o << "# the answer goes to " << b.res.file_dir << "/" << b.res.file_name << "\n";
        return;
    }

    const std::vector<Printed> post = post_of(b, secrets);

    switch (body_of(b))
    {
    case ReqBody::Form:
    {
        o << "Content-Type: "
          << (declared.empty() ? std::string("application/x-www-form-urlencoded") : declared)
          << "\n\n";
        for (size_t i = 0; i < post.size(); ++i)
            o << (i ? "&" : "") << pct_shown(post[i].name) << "=" << pct_shown(post[i].value);
        o << "\n";
        break;
    }

    case ReqBody::Json:
        o << "Content-Type: " << (declared.empty() ? std::string("application/json") : declared)
          << "\n\n" << json_body(post) << "\n";
        break;

    case ReqBody::Multipart:
        o << "Content-Type: "
          << (declared.empty() ? std::string("multipart/form-data") : declared)
          << "; boundary=" << kBoundary << "\n\n";
        for (const Printed& p : post)
        {
            o << "--" << kBoundary << "\n";
            if (p.f && p.f->type == ReqType::File)
            {
                o << "Content-Disposition: form-data; name=\"" << p.name << "\"; filename=\""
                  << p.name << "\"\n";
                if (p.f && !p.f->ctype.empty())
                    o << "Content-Type: " << p.f->ctype << "\n";
                o << "\n< " << p.value << "\n";
            }
            else
                o << "Content-Disposition: form-data; name=\"" << p.name << "\"\n\n"
                  << p.value << "\n";
        }
        o << "--" << kBoundary << "--\n";
        break;

    case ReqBody::Raw:
        o << "Content-Type: " << (b.body_type.set ? b.body_type.v : std::string("text/plain; charset=utf-8"))
          << "\n\n"
          << (b.body_text.set ? b.body_text.v : std::string()) << "\n";
        break;

    case ReqBody::File:
        if (b.body_type.set)
            o << "Content-Type: " << b.body_type.v << "\n";
        o << "\n< " << (b.body_text.set ? b.body_text.v : std::string()) << "\n";
        break;
    }

    if (b.result == ReqResult::File)
        o << "\n# the answer goes to " << b.res.file_dir << "/" << b.res.file_name << "\n";
}

//-- the curl file ------------------------------------------------------------

void curl_block(std::ostringstream& o, const ReqBlock& b, bool secrets)
{
    o << "\n# " << b.name << " -- id " << b.id << "\n";

    if (!b.url.set)
    {
        o << "# (no url: a block other blocks reuse)\n";
        return;
    }

    const int         m     = b.verb.set ? b.verb.v : (int)dil::net::Method::Get;
    const std::string query = query_of(b, secrets);

    std::string url = shown_url(joined_url(b), secrets);
    if (!query.empty())
        url += "?" + query;

    std::vector<std::string> args;
    args.push_back("-X " + std::string(req_method_name(m)));
    args.push_back(shell_quoted(url));

    // curl does basic auth itself with -u, so the header is left out of the
    // list when that is what the block declared.
    const ReqSettings& s        = b.settings;
    const bool         use_dash_u = s.auth.set && s.auth.v != (int)ReqAuth::Bearer &&
                                    s.auth.v != (int)ReqAuth::None;

    for (const Printed& h : headers_of(b, secrets, !use_dash_u))
        args.push_back("-H " + shell_quoted(h.name + ": " + h.value));

    if (s.connect_ms.set && s.connect_ms.v > 0)
        args.push_back("--connect-timeout " + std::to_string((s.connect_ms.v + 999) / 1000));
    if (s.retry.set && s.retry.v > 0)
        args.push_back("--retry " + std::to_string(s.retry.v));
    if (s.redirects.set && s.redirects.v == 0)
        args.push_back("--max-redirs 0");
    else
        args.push_back("-L");
    if (s.proxy.set && !s.proxy.v.empty())
        args.push_back("-x " + shell_quoted(shown_url(s.proxy.v, secrets)));
    if (s.ca_from.set)
        args.push_back("--cacert " + shell_quoted(s.ca_from.v));
    // curl pins public keys only, written sha256//<base64> and joined with
    // ';'; a certificate pin has no curl form, so it is a comment (dilc review
    // 2026-10-19 RN-9).
    {
        std::string keys;
        for (const std::string& p : s.pins)
        {
            if (p.compare(0, 7, "sha256/") == 0)
                keys += (keys.empty() ? "" : ";") + std::string("sha256//") + p.substr(7);
            else
                o << "# tls pin " << p << ": a certificate pin, which curl cannot express\n";
        }
        if (!keys.empty())
            args.push_back("--pinnedpubkey " + shell_quoted(keys));
    }
    if (s.auth.set && s.auth.v == (int)ReqAuth::Digest)
        args.push_back("--digest");
    else if (s.auth.set && s.auth.v == (int)ReqAuth::Any)
        args.push_back("--anyauth");
    if (use_dash_u)
        args.push_back("-u " +
                       shell_quoted(secrets ? s.auth_a.v + ":" + s.auth_b.v
                                            : std::string("<redacted>:<redacted>")));

    if (takes_body(b))
    {
        const std::vector<Printed> post = post_of(b, secrets);
        switch (body_of(b))
        {
        case ReqBody::Form:
            if (b.body_type.set)
                args.push_back("-H " + shell_quoted("Content-Type: " + b.body_type.v));
            for (const Printed& p : post)
                args.push_back("--data-urlencode " + shell_quoted(p.name + "=" + p.value));
            break;

        case ReqBody::Json:
            args.push_back("-H " + shell_quoted("Content-Type: " + (b.body_type.set
                                                                         ? b.body_type.v
                                                                         : std::string("application/json"))));
            args.push_back("--data " + shell_quoted(json_body(post)));
            break;

        case ReqBody::Multipart:
            // curl adds its own boundary to a multipart type set with -H.
            if (b.body_type.set)
                args.push_back("-H " + shell_quoted("Content-Type: " + b.body_type.v));
            for (const Printed& p : post)
                args.push_back("-F " +
                               shell_quoted(p.f && p.f->type == ReqType::File
                                                ? p.name + "=@" + p.value +
                                                      (p.f->ctype.empty()
                                                           ? std::string()
                                                           : ";type=" + p.f->ctype)
                                                : p.name + "=" + p.value));
            break;

        case ReqBody::Raw:
            args.push_back("-H " + shell_quoted("Content-Type: " +
                                                (b.body_type.set ? b.body_type.v
                                                                 : "text/plain; charset=utf-8")));
            args.push_back("--data " + shell_quoted(b.body_text.set ? b.body_text.v
                                                                    : std::string()));
            break;

        case ReqBody::File:
            if (b.body_type.set)
                args.push_back("-H " + shell_quoted("Content-Type: " + b.body_type.v));
            args.push_back("--data-binary " +
                           shell_quoted("@" + (b.body_text.set ? b.body_text.v : std::string())));
            break;
        }
    }

    if (b.result == ReqResult::File)
        args.push_back("-o " + shell_quoted(b.res.file_dir + "/" + b.res.file_name));

    o << "curl -sS";
    for (size_t i = 0; i < args.size(); ++i)
        o << " \\\n     " << args[i];
    o << "\n";
}

} // namespace

ReqHttpOutput req_emit_http(const ReqFile& f, const ReqHttpOptions& opt)
{
    ReqHttpOutput      out;
    std::ostringstream http, curl;

    const char* const secrets_note =
        opt.secrets ? "# Values are printed as the .req declares them, --dump-secrets and all.\n"
                    : "# A credential prints as <redacted>; dilc --dump-secrets prints it.\n";

    http << "# Generated by dilc from " << opt.source_name << " -- do not edit.\n"
         << "#\n"
         << "# One request per block, in the format the VS Code REST client and the\n"
         << "# JetBrains HTTP client run: put the cursor in a block and send it. A {Name}\n"
         << "# is a field the caller sets and the .req declares no default for.\n"
         << secrets_note;

    curl << "#!/bin/sh\n"
         << "# Generated by dilc from " << opt.source_name << " -- do not edit.\n"
         << "#\n"
         << "# The same requests as one curl line each: what the app sends, by hand.\n"
         << secrets_note;

    for (const ReqBlock& b : f.blocks)
    {
        http_block(http, b, opt.secrets);
        curl_block(curl, b, opt.secrets);
    }

    out.http = http.str();
    out.curl = curl.str();
    return out;
}

} // namespace dilc
