// dil::json, streamed, from the network: a request's body fed to an
// ElementStream as it arrives.
//
// A translation unit of its own, like dil_json_net.cpp: the only one that
// names both dil::net and the streaming parser, so an app that uses either
// alone links neither the other nor this.

#include "dil/json/dil_json_stream.h"
#include "dil/net/dil_net.h"

namespace dil {
namespace json {

namespace {

std::shared_ptr<ElementStream> attach(net::Request& r, std::shared_ptr<ElementStream> s)
{
    // The chunk handler runs on the frame thread, in order, so `each` does too.
    // Once the stream has failed -- bad JSON, or `each` said stop -- the rest
    // of the body is let go by rather than fed to a parser that has given up.
    std::shared_ptr<ElementStream> held = s;
    r.on_chunk = [held](const uint8_t* data, size_t n) {
        if (!held->failed())
            held->feed((const char*)data, n);
    };
    return s;
}

} // namespace

std::shared_ptr<ElementStream> stream_elements(net::Request& r, const std::string& pointer,
                                               ElementStream::Each each, const Options& options)
{
    return attach(r, std::make_shared<ElementStream>(pointer, std::move(each), options));
}

std::shared_ptr<ElementStream> stream_ndjson(net::Request& r, ElementStream::Each each,
                                             const Options& options)
{
    return attach(r, std::make_shared<ElementStream>(ElementStream::ndjson(std::move(each), options)));
}

} // namespace json
} // namespace dil
