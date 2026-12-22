// dil::net, inside: talking to a proxy ourselves -- the pieces under Android's
// proxy authentication and under the WebSocket client, which the platforms'
// own HTTP stacks cannot give us.
//
// Not part of the API. What is here:
//
//   ProxyAuth   one conversation's answers to 407: Basic, Digest, NTLMv2 and
//               Negotiate (NTLM inside), strongest offered first
//               (dil_net_proxyauth.cpp)
//   ntlm::      the NTLMSSP messages (dil_net_ntlm.cpp)
//   h1::        an HTTP/1.1 client over a byte stream -- a request through a
//               proxy, the CONNECT tunnel, and the reading of a response head
//               that the WebSocket handshake needs too (dil_net_h1.cpp)
//
// Every one of them is portable C++ over an abstract Stream, so the host
// suite runs them over Winsock against tests/net-http's Python servers, and the
// phone runs them over java.net.Socket (dil_net_socket_android.cpp).
#pragma once

#include "dil/net/dil_net.h"

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace dil {
namespace net {
namespace detail {

//-----------------------------------------------------------------------------
// NTLM
//-----------------------------------------------------------------------------

namespace ntlm {

// The NEGOTIATE_MESSAGE (type 1), as bytes.
std::string negotiate_message();

// The AUTHENTICATE_MESSAGE (type 3) answering a CHALLENGE_MESSAGE (type 2),
// with an NTLMv2 response. False when the challenge is not one. `client8` and
// `filetime` are for the tests, which need the spec's fixed values; left at
// their defaults they are random and now.
bool authenticate_message(const std::string& challenge, const std::string& user,
                          const std::string& domain, const std::string& password,
                          const std::string& workstation, std::string& out,
                          const std::string& client8 = std::string(), int64_t filetime = -1);

// The pieces, for the tests: MS-NLMP 4.2.4 gives a value for each.
std::string md4(const std::string& bytes);
std::string hmac_md5(const std::string& key, const std::string& data);
std::string utf16le(const std::string& utf8);
std::string ntowf_v2(const std::string& user, const std::string& domain, const std::string& password);
std::string nt_proof(const std::string& ntowf, const std::string& server8, const std::string& temp);
std::string lm_v2(const std::string& ntowf, const std::string& server8, const std::string& client8);

} // namespace ntlm

//-----------------------------------------------------------------------------
// Answering a proxy
//-----------------------------------------------------------------------------

// The Proxy-Authorization value answering the Digest challenge among these
// Proxy-Authenticate headers, or empty. Defined in dil_net_digest.cpp, which
// already reads Digest challenges for servers.
std::string digest_proxy_answer(const Headers& challenge, const std::string& user,
                                const std::string& password, const std::string& method,
                                const std::string& uri, int& nc);

class ProxyAuth
{
public:
    ProxyAuth(const std::string& user, const std::string& password);

    // The Proxy-Authorization for the next try, given the proxy's last 407;
    // empty when there is nothing (more) to say -- no scheme we speak, or an
    // answer already refused. `method` and `uri` are what the request line
    // says (Digest hashes them): "CONNECT" and "host:port" for a tunnel.
    std::string next(const Headers& proxy_407, const std::string& method, const std::string& uri);

    // The scheme in use needs the next answer on the same connection (NTLM
    // and Negotiate do: the challenge belongs to it).
    bool connection_bound() const { return scheme_ == Scheme::Ntlm || scheme_ == Scheme::Negotiate; }

    bool has_credentials() const { return !user_.empty(); }

    // The schemes a 407 offered, as spelled ("Basic", "NTLM", ...), and Basic's
    // or Digest's realm -- what ProxyChallenge reports.
    static std::vector<std::string> offered(const Headers& proxy_407, std::string* realm = nullptr);

private:
    enum class Scheme
    {
        None,
        Basic,
        Digest,
        Ntlm,
        Negotiate
    };

    std::string user_, domain_, password_;
    Scheme      scheme_ = Scheme::None;
    int         step_   = 0;     // answers given in the scheme in use
    int         nc_     = 0;     // Digest's
};

//-----------------------------------------------------------------------------
// HTTP/1.1 over a byte stream
//-----------------------------------------------------------------------------

namespace h1 {

// A connection. read() may block; close() may be called from another thread
// to break it out, which is how a cancel reaches a blocked read.
class Stream
{
public:
    virtual ~Stream() = default;

    // Up to `n` bytes: how many, 0 at the end of the stream, -1 on a failure
    // (`err` and `why` say what).
    virtual long read(uint8_t* buf, size_t n) = 0;
    virtual bool write(const uint8_t* data, size_t n) = 0;
    virtual void close() = 0;

    Error       err = Error::Io;
    std::string why;
};

// Makes connections: what a platform supplies.
class Connector
{
public:
    virtual ~Connector() = default;

    // A TCP connection, with a read timeout on it (0: none).
    virtual Stream* connect(const std::string& host, int port, int connect_timeout_ms,
                            int read_timeout_ms, Error& err, std::string& why) = 0;

    // TLS over `plain`, which the new stream takes over (and closes). The
    // request's Tls says what to trust; the server's pins go into `out` when
    // report_peer_pin asked, and a pin that does not match is a refusal
    // before a byte of anything is written. `read_timeout_ms` is the longest
    // gap allowed on the secured stream (0: none); a connector whose plain
    // stream already carries it may ignore it.
    virtual Stream* secure(Stream* plain, const std::string& host, int port, const Tls& tls,
                           int read_timeout_ms, Response& out, Error& err, std::string& why) = 0;
};

// A proxy's address.
struct Proxy
{
    std::string host;
    int         port = 0;
    bool empty() const { return host.empty(); }
};

// "host:port" / "http://host:port" -> the address. False for anything else.
bool parse_proxy(const std::string& text, Proxy& out);

// One hop, backend::perform()'s contract, through `proxy`: CONNECT for https,
// the absolute form for http, answering the proxy's 407s with the request's
// proxy_user and proxy_password. A 407 that cannot be answered is the hop's
// answer, as it came.
void perform(const Request& r, Response& out, backend::Transfer& t, Connector& c, const Proxy& proxy);

// Everything up to a request: a connection to host:port -- through `proxy`
// with CONNECT when there is one, answering its 407s -- then TLS when
// `secure`. What the WebSocket client opens its handshake on. Null on a
// failure, with `err`, `why`, and `out` holding the proxy's 407 when that was
// the failure (out.status 407).
Stream* open(const std::string& host, int port, bool secure, const Tls& tls, const Proxy& proxy,
             const std::string& proxy_user, const std::string& proxy_password, int connect_timeout_ms,
             int read_timeout_ms, Connector& c, Response& out, Error& err, std::string& why,
             backend::Transfer* t = nullptr);

// Reads what arrives on a stream: a response head, then a body however it is
// framed. Buffered, so what is read past the head is not lost.
class Reader
{
public:
    explicit Reader(Stream& s)
        : s_(s)
    {
    }

    // The status line and headers. A 1xx other than 101 is skipped.
    bool head(int& status, std::string& text, Headers& headers, Error& err, std::string& why);

    // Up to `n` bytes of what follows the head, raw: the buffered ones first.
    long raw(uint8_t* buf, size_t n);

    // The body of a response to `method` with this status and these headers,
    // through `push` a block at a time. -1 when the body has no end but the
    // connection's.
    bool body(const std::string& method, int status, const Headers& headers,
              bool (*push)(void* ctx, const uint8_t* data, size_t n), void* ctx, Error& err,
              std::string& why, int64_t* total = nullptr,
              void (*progress)(void* ctx, int64_t n, int64_t total) = nullptr,
              bool (*cancelled)(void* ctx) = nullptr);

    // Whether the connection may carry another exchange after this one.
    static bool keeps_alive(const Headers& headers);

private:
    Stream&     s_;
    std::string buf_;
    size_t      at_ = 0;

    bool fill(Error& err, std::string& why);
    bool line(std::string& out, Error& err, std::string& why);
};

// Writes all of it, or says why not.
bool send_all(Stream& s, const std::string& bytes);

} // namespace h1

} // namespace detail
} // namespace net
} // namespace dil
