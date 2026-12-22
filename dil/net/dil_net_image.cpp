// Pictures from the web for DIL's Image: dil::net::enable_image_urls() makes
// this the runtime's ImageUrlFetcher (dil.h). It runs on an image decode
// worker, which is already off the frame thread, so a plain synchronous GET is
// what it wants; the answer's body is the picture as the server holds it.

#include "dil/net/dil_net.h"

#include "dil/runtime/dil.h"

namespace dil {
namespace net {
namespace {

// A picture that has not started to arrive in 20 s is not coming.
constexpr int kConnectMs = 15000;
constexpr int kReadMs    = 20000;

// The app's say on plain http:// (Request::tls.allow_cleartext). None: refused.
bool (*g_allow_cleartext)(const std::string& url) = nullptr;

bool fetch_image(const std::string& url, std::vector<uint8_t>& bytes, std::string& error)
{
    Request r;
    r.method             = Method::Get;
    r.url                = url;
    r.connect_timeout_ms = kConnectMs;
    r.read_timeout_ms    = kReadMs;
    if (url.compare(0, 7, "http://") == 0 && g_allow_cleartext && g_allow_cleartext(url))
        r.tls.allow_cleartext = true;
    const Response resp = send(r);
    if (resp.error != Error::None)
    {
        error = resp.message.empty() ? "the request failed" : resp.message;
        return false;
    }
    if (resp.status < 200 || resp.status >= 300)
    {
        error = "HTTP " + std::to_string(resp.status);
        return false;
    }
    bytes.assign(resp.body.begin(), resp.body.end());
    return true;
}

} // namespace

void enable_image_urls(bool (*allow_cleartext)(const std::string& url))
{
    g_allow_cleartext = allow_cleartext;
    dil::set_image_url_fetcher(&fetch_image);
}

} // namespace net
} // namespace dil
