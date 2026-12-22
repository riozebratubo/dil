import io

p = 'dil/compiler/dil_req_emit.cpp'
s = io.open(p, encoding='utf-8').read()


def sub(old, new, count=1):
    global s
    assert old in s, old[:90]
    s = s.replace(old, new, count)


# --- includes ---------------------------------------------------------------
sub('''#include <algorithm>
#include <sstream>''',
    '''#include <algorithm>
#include <set>
#include <sstream>''')

# --- header(): the json include, and the structs dilc writes ----------------
sub('''        o << "#include \\"dil/net/dil_net_req.h\\"\\n";''',
    '''        o << "#include \\"dil/net/dil_net_req.h\\"\\n";
        if (any_json())
            o << "#include \\"dil/json/dil_json.h\\"   // a mapped result\\n";''')

sub('''        o << "\\nnamespace " << opt_.ns << " {\\n";

        for (const ReqBlock& b : f_.blocks)
            block_header(o, b);''',
    '''        o << "\\nnamespace " << opt_.ns << " {\\n";

        owned_structs(o);

        for (const ReqBlock& b : f_.blocks)
            block_header(o, b);''')

# --- block_header: the Result payload, and send_into ------------------------
sub('''    void block_header(std::ostringstream& o, const ReqBlock& b) const
    {''',
    '''    void block_header(std::ostringstream& o, const ReqBlock& b) const
    {''')

sub('''        case ReqResult::Bytes:
            o << "        std::vector<uint8_t> bytes;  // result bytearray\\n";
            break;
        }
        o << "    };\\n\\n";''',
    '''        case ReqResult::Bytes:
            o << "        std::vector<uint8_t> bytes;  // result bytearray\\n";
            break;

        case ReqResult::Json:
            o << "        // result json object, untyped: the document as it came, so\\n"
                 "        // nesting and types survive and a read cannot fail.\\n";
            o << "        ::dil::json::Value json;\\n";
            break;

        case ReqResult::JsonObject:
            o << "        // result json object, mapped into " << b.res.cxx << ".\\n";
            o << "        " << type_of(b.res.native, b.res.cxx) << " value{};\\n";
            break;

        case ReqResult::JsonArray:
            o << "        // result json array, one " << b.res.cxx << " an element.\\n";
            o << "        std::vector<" << type_of(b.res.native, b.res.cxx) << "> rows;\\n";
            break;

        case ReqResult::JsonModel:
            o << "        // The rows went into " << b.res.model
              << ", on the frame thread; this is\\n        // how many of them there were.\\n";
            o << "        int row_count = 0;\\n";
            break;
        }
        o << "    };\\n\\n";''')

sub('''            o << "    // Blocking, on the calling thread -- for code already off the frame "
                 "thread.\\n";
            o << "    Result send_blocking();\\n\\n";''',
    '''            if (b.result == ReqResult::JsonObject)
            {
                o << "    // The same, filling an object the app already holds: members the\\n"
                     "    // answer does not name are left exactly as they were. The mapping\\n"
                     "    // runs on the frame thread rather than on the worker, because the\\n"
                     "    // object is the app's -- the worker only parses -- so `obj` has to\\n"
                     "    // still be there when the handler runs. Result::value stays empty:\\n"
                     "    // what was read is in `obj`.\\n";
                o << "    ::dil::net::Handle send_into(" << type_of(b.res.native, b.res.cxx)
                  << "& obj,\\n"
                     "                                 std::function<void(const Result&)> "
                     "on_done);\\n\\n";
            }
            o << "    // Blocking, on the calling thread -- for code already off the frame "
                 "thread.\\n";
            if (b.result == ReqResult::JsonModel)
                o << "    // The rows reach the model on this thread too, which is the one "
                     "thing\\n    // it cannot do for you: call it from the frame thread, or "
                     "not at all.\\n";
            o << "    Result send_blocking();\\n\\n";''')

# --- source(): non-const, and the aliases the mapping needs -----------------
sub('''    std::string source() const
    {''',
    '''    std::string source()
    {''')

sub('''        o << "#include \\"" << opt_.header_name << "\\"\\n\\n";
        o << "#include <utility>\\n\\n";''',
    '''        o << "#include \\"" << opt_.header_name << "\\"\\n\\n";
        if (any_json())
        {
            o << "// The mapping a `result json ...` compiles to: the parse, the JSON "
                 "Pointer\\n"
                 "// lookup and the readers, plus DIL_REQ_SET, which is what decides between "
                 "a\\n"
                 "// setter and a field. A translation unit of its own, so a .req with no "
                 "json\\n"
                 "// result links no parser.\\n";
            o << "#include \\"dil/net/dil_net_req_json.h\\"\\n";
        }
        if (any_model())
            o << "#include \\"dil/net/dil_net_req_model.h\\"   // `into model`\\n";
        o << "\\n#include <memory>\\n";
        o << "#include <utility>\\n\\n";''')

sub('''        o << "using ::dil::net::req::ResultKind;\\n";''',
    '''        o << "using ::dil::net::req::ResultKind;\\n";
        if (any_json())
            o << "\\nnamespace jmap = ::dil::net::req::map;\\n";''')

sub('''        for (const ReqBlock& b : f_.blocks)
            block_tables(o, b);

        registry(o);''',
    '''        for (const ReqBlock& b : f_.blocks)
        {
            block_tables(o, b);
            block_mapping(o, b);
        }

        registry(o);''')

sub('''    void block_tables(std::ostringstream& o, const ReqBlock& b) const
    {''',
    '''    void block_tables(std::ostringstream& o, const ReqBlock& b)
    {''')

sub('''    void block_source(std::ostringstream& o, const ReqBlock& b) const
    {''',
    '''    void block_source(std::ostringstream& o, const ReqBlock& b)
    {''')

# --- block_source: the json sends -------------------------------------------
old = '''        if (!b.url.set)
            return;

        const char* payload = b.result == ReqResult::Text    ? "r.text"
                              : b.result == ReqResult::Bytes ? "r.bytes"
                                                             : nullptr;

        //-- send -------------------------------------------------------------

        o << "\\n::dil::net::Handle " << b.name
          << "::send(std::function<void(const Result&)> on_done)\\n{\\n";
        o << "    return ::dil::net::req::send(k" << b.name << "_desc, bag_,\\n";
        o << "        [on_done](::dil::net::req::Outcome&& o) {\\n";
        o << "            Result r;\\n";
        o << "            static_cast<::dil::net::req::Outcome&>(r) = std::move(o);\\n";
        if (payload)
            o << "            ::dil::net::req::detail::take_body(r, k" << b.name
              << "_desc.discard_body, " << payload << ");\\n";
        else if (b.discard.set && b.discard.v)
            o << "            r.body.clear();\\n";
        o << "            if (on_done)\\n                on_done(r);\\n";
        o << "        });\\n}\\n";

        //-- send_blocking ----------------------------------------------------

        o << "\\n" << b.name << "::Result " << b.name << "::send_blocking()\\n{\\n";
        o << "    Result r;\\n";
        o << "    static_cast<::dil::net::req::Outcome&>(r) =\\n"
             "        ::dil::net::req::send_blocking(k"
          << b.name << "_desc, bag_);\\n";
        if (payload)
            o << "    ::dil::net::req::detail::take_body(r, k" << b.name << "_desc.discard_body, "
              << payload << ");\\n";
        else if (b.discard.set && b.discard.v)
            o << "    r.body.clear();\\n";
        o << "    return r;\\n}\\n";
'''

new = '''        if (!b.url.set)
            return;

        if (maps_json(b.result))
        {
            json_source(o, b);
            build_source(o, b);
            return;
        }

        const char* payload = b.result == ReqResult::Text    ? "r.text"
                              : b.result == ReqResult::Bytes ? "r.bytes"
                                                             : nullptr;

        //-- send -------------------------------------------------------------

        o << "\\n::dil::net::Handle " << b.name
          << "::send(std::function<void(const Result&)> on_done)\\n{\\n";
        o << "    return ::dil::net::req::send(k" << b.name << "_desc, bag_,\\n";
        o << "        [on_done](::dil::net::req::Outcome&& o) {\\n";
        o << "            Result r;\\n";
        o << "            static_cast<::dil::net::req::Outcome&>(r) = std::move(o);\\n";
        if (payload)
            o << "            ::dil::net::req::detail::take_body(r, k" << b.name
              << "_desc.discard_body, " << payload << ");\\n";
        else if (b.discard.set && b.discard.v)
            o << "            r.body.clear();\\n";
        o << "            if (on_done)\\n                on_done(r);\\n";
        o << "        });\\n}\\n";

        //-- send_blocking ----------------------------------------------------

        o << "\\n" << b.name << "::Result " << b.name << "::send_blocking()\\n{\\n";
        o << "    Result r;\\n";
        o << "    static_cast<::dil::net::req::Outcome&>(r) =\\n"
             "        ::dil::net::req::send_blocking(k"
          << b.name << "_desc, bag_);\\n";
        if (payload)
            o << "    ::dil::net::req::detail::take_body(r, k" << b.name << "_desc.discard_body, "
              << payload << ");\\n";
        else if (b.discard.set && b.discard.v)
            o << "    r.body.clear();\\n";
        o << "    return r;\\n}\\n";
'''
sub(old, new)

# build() emitted separately so the json path can reuse it
old = '''        //-- build ------------------------------------------------------------

        o << "\\n::dil::net::Request " << b.name
          << "::build(::dil::net::req::Failure* why, std::string* message) const\\n{\\n";
        o << "    ::dil::net::Request r;\\n";
        o << "    ::dil::net::req::Failure mine = ::dil::net::req::Failure::None;\\n";
        o << "    std::string             text;\\n";
        o << "    ::dil::net::req::build(k" << b.name << "_desc, bag_, r, mine, text);\\n";
        o << "    if (why)\\n        *why = mine;\\n";
        o << "    if (message)\\n        *message = text;\\n";
        o << "    return r;\\n}\\n";
    }
'''
new = '''        build_source(o, b);
    }

    void build_source(std::ostringstream& o, const ReqBlock& b) const
    {
        o << "\\n::dil::net::Request " << b.name
          << "::build(::dil::net::req::Failure* why, std::string* message) const\\n{\\n";
        o << "    ::dil::net::Request r;\\n";
        o << "    ::dil::net::req::Failure mine = ::dil::net::req::Failure::None;\\n";
        o << "    std::string             text;\\n";
        o << "    ::dil::net::req::build(k" << b.name << "_desc, bag_, r, mine, text);\\n";
        o << "    if (why)\\n        *why = mine;\\n";
        o << "    if (message)\\n        *message = text;\\n";
        o << "    return r;\\n}\\n";
    }
'''
sub(old, new)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('emit part 2 patched')
