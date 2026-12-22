import io

p = 'dil/compiler/dil_req_emit.cpp'
s = io.open(p, encoding='utf-8').read()


def sub(old, new, count=1):
    global s
    assert old in s, old[:90]
    s = s.replace(old, new, count)


sub('''#include <algorithm>
#include <set>''',
    '''#include <algorithm>
#include <map>
#include <set>''')

# vector< T > rather than vector<T>, so a global-qualified type does not read
# as a digraph.
sub('''        if (m.kind == ReqMemberKind::ObjectList)
            return "std::vector<" + type_of(m) + ">";''',
    '''        if (m.kind == ReqMemberKind::ObjectList)
            return "std::vector" + angled(type_of(m));''')

sub('''            o << "        std::vector<" << type_of(b.res.native, b.res.cxx) << "> rows;\\n";''',
    '''            o << "        std::vector" << angled(type_of(b.res.native, b.res.cxx))
              << " rows;\\n";''')

# --- the new methods, before banner() ---------------------------------------
old = '''    void banner(std::ostringstream& o) const
    {'''

new = r'''    //-- the answer, per block ------------------------------------------------

    bool any_json() const
    {
        for (const ReqBlock& b : f_.blocks)
            if (maps_json(b.result))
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
            o << "                jmap::missing(st_.ctx, " << where << ");\n";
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
          << "::send(std::function<void(const Result&)> on_done)\n{\n";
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
          << "(res_, *st_); });\n}\n";

        //-- send_into --------------------------------------------------------

        if (b.result == ReqResult::JsonObject)
        {
            const std::string where = cxx_string(result_where(b));

            o << "\n::dil::net::Handle " << b.name << "::send_into("
              << type_of(b.res.native, b.res.cxx) << "& obj,\n"
              << std::string(b.name.size() + 25, ' ')
              << "std::function<void(const Result&)> on_done)\n{\n";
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
              << "(res_, *st_); });\n}\n";
        }

        //-- send_blocking ----------------------------------------------------

        o << "\n" << b.name << "::Result " << b.name << "::send_blocking()\n{\n";
        o << "    Result r;\n";
        o << "    " << st << " st_;\n\n";
        o << "    static_cast<::dil::net::req::Outcome&>(r) =\n";
        o << "        ::dil::net::req::send_blocking(k" << b.name << "_desc, bag_,\n";
        o << "            [&st_](::dil::net::Response& res_) { read_" << b.name
          << "(res_, st_); });\n\n";
        o << "    jmap::apply(r, st_.ctx);\n";
        take_result(o, b, "    ", "st_.");
        o << "    return r;\n}\n";
    }

    void banner(std::ostringstream& o) const
    {'''
sub(old, new)

# --- the members --------------------------------------------------------------
old = '''    const ReqFile&        f_;
    const ReqEmitOptions& opt_;
};'''
new = '''    // A struct dilc writes: its name, the line that asked for it, and what it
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
};'''
sub(old, new)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('emit part 3 patched')
