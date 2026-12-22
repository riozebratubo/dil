// A dil::net backend that is not a network, for dyn_dtest.cpp's fetch() tests
// (the pattern of tests/net-core/net_fake_backend.h, cut down). By path:
//
//   /header.json       the signed document, its signature in X-Dil-Signature
//   /beside.json       the signed document; the signature is /beside.json.sig
//   /beside.json.sig   that signature, raw (what openssl pkeyutl writes)
//   /unsigned.json     the document with no signature anywhere
//   /forged.json       a different document, with the first one's signature
//   /big.json          a document over a 1 KB limit
//   anything else      404

#include "dil/net/dil_net.h"
#include "dil/runtime/dil_builtins.h"

#include <string>

namespace dyn_fake {

// What sign-doc.py made for this text with RFC 8032 test 1's key.
const char* const kDoc = "{\"type\":\"Text\",\"text\":\"signed\"}";
const char* const kSig = "RYiAKxWzCWADwybmBnrbbG6arJfbbiXzTnghgy8XFCV9gOwls8ds+ink46Rn98hq7RTq81jGRur5UYEf2SZLDw==";

} // namespace dyn_fake

namespace dil {
namespace net {
namespace backend {

void perform(const Request& r, Response& out, Transfer& t)
{
    Url u;
    const std::string path = Url::parse(r.url, u) ? u.path : std::string();
    std::string       body;
    out.status = 200;
    if (path == "/header.json")
    {
        body = dyn_fake::kDoc;
        out.headers.add("X-Dil-Signature", dyn_fake::kSig);
    }
    else if (path == "/beside.json" || path == "/unsigned.json")
        body = dyn_fake::kDoc;
    else if (path == "/beside.json.sig")
        body = dil::base64_decode(dyn_fake::kSig);
    else if (path == "/forged.json")
    {
        body = "{\"type\":\"Text\",\"text\":\"forged\"}";
        out.headers.add("X-Dil-Signature", dyn_fake::kSig);
    }
    else if (path == "/big.json")
        body = "{\"type\":\"Text\",\"text\":\"" + std::string(4000, 'x') + "\"}";
    else
    {
        out.status      = 404;
        out.status_text = "Not Found";
    }
    if (t.answering)
        t.answering(t.ctx);
    if (!body.empty() && t.push)
        t.push(t.ctx, (const uint8_t*)body.data(), body.size());
}

bool log_enabled() { return false; }
void log(const char*) {}

bool reachability(Reachability&) { return false; }
void watch_reachability(void (*)()) {}
void unwatch_reachability() {}
void reachability_foreground(bool) {}

} // namespace backend
} // namespace net
} // namespace dil
