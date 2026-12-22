// dil::net on Linux: libcurl, opened with dlopen.
//
// The same surface as the Windows and Android backends, and as close to the same behaviour as three HTTP
// stacks can be made: one hop, no redirect following (the core does that), the body pulled in blocks and
// pushed back in blocks, progress as it moves, and a hop that another thread can break off.
//
// What is honoured here, and how:
//
//   redirects   not followed (CURLOPT_FOLLOWLOCATION off); the 3xx and its Location go back to the core
//   cookies     not curl's (its cookie engine is never switched on); dil::net's jar is the same everywhere
//   gzip        decompressed transparently (CURLOPT_ACCEPT_ENCODING ""), as HttpURLConnection and WinHTTP do
//   HTTP/2      only when the system libcurl has it (curl_version_info), over TLS, else HTTP/1.1
//   proxy       the request's, else the environment's (curl reads *_proxy and no_proxy itself), else the
//               desktop's through set_proxy_provider(); credentials for it send the hop through DIL's own
//               HTTP/1.1 client (dil_net_h1.cpp: Basic, Digest, NTLMv2, Negotiate) over our own socket
//   streaming   Transfer::pull / push a block at a time; a body of unknown length goes chunked
//   timeouts    connect: CURLOPT_CONNECTTIMEOUT_MS; read: the longest gap, as CURLOPT_LOW_SPEED_TIME. The
//               two-phase first-byte / stall clock is the core's watchdog, above this
//   CA          the first bundle found among the usual paths (Debian, Fedora, openSUSE, Alpine), else curl's
//               compiled-in default; a request's own PEM replaces the store for that request (it is written
//               to a file, since CURLOPT_CAINFO_BLOB is newer than the 7.74 baseline)
//   pinning     "sha256/<base64>" is CURLOPT_PINNEDPUBLICKEY, checked inside the handshake: a wrong pin ends
//               the connection before a byte of the request -- headers included -- is written (Q6). The
//               first contact is learnt from CURLINFO_CERTINFO (Tls::report_peer_pin). A pin never rides on
//               a connection made earlier: pinned and custom-CA requests always make a new one. A
//               "cert-sha256/" pin (the whole certificate, which curl cannot pin) goes through the HTTP/1.1
//               client over our own TLS stream, which checks it after the handshake and before any write
//   cancel      each hop is driven by a curl multi handle of its own on the worker's thread (so every callback
//               the Transfer has runs on that thread, as its contract says); a cancel from the frame thread
//               sets a flag and wakes the multi (curl_multi_wakeup, 7.68+; older libcurls notice within 100 ms).
//               Connections are shared between workers through a CURLSH, so they are reused as java.net's
//               and WinHTTP's are.
//
// Nothing throws and nothing here links libcurl: with no libcurl on the machine every request comes back
// Error::Unsupported, with what to install.

#include "dil/net/dil_net.h"
#include "dil/net/dil_net_curl.h"
#include "dil/net/dil_net_curl_dl.h"
#include "dil/runtime/dil_log.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#if defined(__linux__)
#include <sys/eventfd.h>
#endif
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace dil {
namespace net {
namespace backend {

namespace {


//-----------------------------------------------------------------------------
// libcurl, once
//-----------------------------------------------------------------------------

std::mutex          g_init_lock;
const dl::Curl*     g_curl      = nullptr;
bool                g_tried     = false;
std::string         g_missing;
bool                g_http2     = false;
CURLSH*             g_share     = nullptr;
std::mutex          g_share_lock[CURL_LOCK_DATA_LAST];
std::atomic<curl::ProxyProvider> g_provider{ nullptr };

void share_lock(CURL*, curl_lock_data data, curl_lock_access, void*) { g_share_lock[data].lock(); }
void share_unlock(CURL*, curl_lock_data data, void*) { g_share_lock[data].unlock(); }

const dl::Curl* lib()
{
    std::lock_guard<std::mutex> lock(g_init_lock);
    if (g_tried)
        return g_curl;
    g_tried = true;
    const dl::Curl& c = dl::Curl::get();
    if (!c.ok)
    {
#if defined(__APPLE__)
        g_missing = "the system libcurl (libcurl.4.dylib) could not be loaded; DIL loads it when "
#else
        g_missing = "libcurl is not installed (the libcurl4 package, or libcurl-gnutls); DIL loads it when "
#endif
                    "it first fetches";
        return nullptr;
    }
#if defined(__APPLE__)
    // The Mac's libcurl carries two TLS backends. Its default is LibreSSL with Apple's own patch that falls back to
    // the keychain's trust when a certificate does not verify -- so "trust only this CA" (CURLOPT_CAINFO) would
    // still trust every public root. SecureTransport, asked for by name, verifies against the system's roots and,
    // given a CA, against that CA alone, and takes CURLOPT_PINNEDPUBLICKEY. Before
    // curl_global_init, as libcurl requires; a libcurl without curl_global_sslset keeps its default.
    if (c.curl_global_sslset)
        c.curl_global_sslset(CURLSSLBACKEND_SECURETRANSPORT, nullptr, nullptr);
#endif
    c.curl_global_init(CURL_GLOBAL_DEFAULT);
    // libcurl leaves SIGPIPE alone with CURLOPT_NOSIGNAL (which threads need), and OpenSSL writes with plain
    // send(): a server that hangs up mid-handshake would end the process. The Linux host ignores SIGPIPE
    // already; a test or tool that did not gets the same here, unless it installed a handler of its own.
    {
        struct sigaction old_action;
        if (sigaction(SIGPIPE, nullptr, &old_action) == 0 && old_action.sa_handler == SIG_DFL)
            signal(SIGPIPE, SIG_IGN);
    }
    if (curl_version_info_data* v = c.curl_version_info(CURLVERSION_NOW))
        g_http2 = (v->features & CURL_VERSION_HTTP2) != 0;
    g_share = c.curl_share_init();
    if (g_share)
    {
        c.curl_share_setopt(g_share, CURLSHOPT_LOCKFUNC, &share_lock);
        c.curl_share_setopt(g_share, CURLSHOPT_UNLOCKFUNC, &share_unlock);
        c.curl_share_setopt(g_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
        c.curl_share_setopt(g_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
        c.curl_share_setopt(g_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_CONNECT);
    }
    g_curl = &c;
    return g_curl;
}

//-----------------------------------------------------------------------------
// Small things
//-----------------------------------------------------------------------------

void fail(Response& out, Error e, const std::string& message)
{
    out.error   = e;
    out.message = message;
    out.status  = 0;
    out.body.clear();
}

Error classify(CURLcode code)
{
    switch ((int)code)
    {
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_RESOLVE_PROXY:
        return Error::Resolve;
    case CURLE_COULDNT_CONNECT:
        return Error::Connect;
    case CURLE_OPERATION_TIMEDOUT:
        return Error::Timeout;
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_ENGINE_NOTFOUND:
    case CURLE_SSL_ENGINE_SETFAILED:
    case CURLE_SSL_CERTPROBLEM:
    case CURLE_SSL_CIPHER:
    case CURLE_SSL_CACERT_BADFILE:
    case CURLE_SSL_SHUTDOWN_FAILED:
    case CURLE_SSL_CRL_BADFILE:
    case CURLE_SSL_ISSUER_ERROR:
    case CURLE_SSL_PINNEDPUBKEYNOTMATCH:
    case CURLE_SSL_INVALIDCERTSTATUS:
        return Error::Tls;
    case CURLE_ABORTED_BY_CALLBACK:
        return Error::Cancelled;
    case CURLE_UNSUPPORTED_PROTOCOL:
    case CURLE_URL_MALFORMAT:
        return Error::BadUrl;
    case CURLE_OUT_OF_MEMORY:
        return Error::Internal;
    default:
        return Error::Io;
    }
}

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
        ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n'))
        --b;
    return s.substr(a, b - a);
}

int64_t content_length(const Headers& h)
{
    const std::string* len = h.find("Content-Length");
    if (!len)
        return -1;
    int64_t v      = 0;
    bool    digits = false;
    for (char c : *len)
    {
        if (c == ' ')
            continue;
        if (c < '0' || c > '9')
            return -1;
        if (v > (INT64_MAX - 9) / 10)
            return -1;   // not a length anything will transfer
        digits = true;
        v      = v * 10 + (c - '0');
    }
    return digits ? v : -1;
}

//-----------------------------------------------------------------------------
// A certificate, taken apart: SHA-256, base64, and enough DER to find the public key
//-----------------------------------------------------------------------------

struct Sha256
{
    uint32_t h[8];
    uint64_t total = 0;
    uint8_t  buf[64];
    size_t   fill = 0;

    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

    Sha256()
    {
        static const uint32_t init[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                          0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
        memcpy(h, init, sizeof h);
    }

    void block(const uint8_t* p)
    {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
        };
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 |
                   (uint32_t)p[i * 4 + 3];
        for (int i = 16; i < 64; ++i)
        {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i]              = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i)
        {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t t1 = hh + S1 + ch + k[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + mj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    void add(const uint8_t* p, size_t n)
    {
        total += n;
        while (n)
        {
            const size_t take = n < 64 - fill ? n : 64 - fill;
            memcpy(buf + fill, p, take);
            fill += take;
            p += take;
            n -= take;
            if (fill == 64)
            {
                block(buf);
                fill = 0;
            }
        }
    }

    std::string finish()
    {
        const uint64_t bits = total * 8;
        const uint8_t  one  = 0x80;
        add(&one, 1);
        const uint8_t zero = 0;
        while (fill != 56)
            add(&zero, 1);
        uint8_t len[8];
        for (int i = 0; i < 8; ++i)
            len[i] = (uint8_t)(bits >> (56 - 8 * i));
        add(len, 8);
        std::string out(32, '\0');
        for (int i = 0; i < 8; ++i)
        {
            out[(size_t)i * 4]     = (char)(h[i] >> 24);
            out[(size_t)i * 4 + 1] = (char)(h[i] >> 16);
            out[(size_t)i * 4 + 2] = (char)(h[i] >> 8);
            out[(size_t)i * 4 + 3] = (char)h[i];
        }
        return out;
    }
};

std::string sha256(const uint8_t* p, size_t n)
{
    Sha256 s;
    s.add(p, n);
    return s.finish();
}

// The DER inside a PEM's first certificate block.
bool pem_to_der(const std::string& pem, std::string& der)
{
    const size_t begin = pem.find("-----BEGIN");
    if (begin == std::string::npos)
        return false;
    size_t start = pem.find('\n', begin);
    const size_t end = pem.find("-----END", begin);
    if (start == std::string::npos || end == std::string::npos || end < start)
        return false;
    unsigned acc  = 0;   // unsigned: it only ever needs its low bits, and an int overflowed (UB)
    int      bits = 0;
    der.clear();
    for (size_t i = start; i < end; ++i)
    {
        const char c = pem[i];
        int        v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else continue;
        acc  = (acc << 6) | v;
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            der.push_back((char)((acc >> bits) & 0xFF));
        }
    }
    return !der.empty();
}

bool tlv(const std::string& d, size_t at, size_t end, uint8_t& tag, size_t& header, size_t& len)
{
    if (at + 2 > end)
        return false;
    tag = (uint8_t)d[at];
    size_t l = (uint8_t)d[at + 1];
    header   = 2;
    if (l & 0x80)
    {
        const size_t nb = l & 0x7f;
        if (nb == 0 || nb > 4 || at + 2 + nb > end)
            return false;
        l = 0;
        for (size_t i = 0; i < nb; ++i)
            l = (l << 8) | (uint8_t)d[at + 2 + i];
        header = 2 + nb;
    }
    // Spelled so a huge claimed length cannot wrap the sum on a 32-bit
    // size_t: at + header <= end held above, so the subtraction is safe.
    if (l > end - (at + header))
        return false;
    len = l;
    return true;
}

// "sha256/<base64 of the SubjectPublicKeyInfo>" and "cert-sha256/<base64 of the certificate>": the same two
// spellings the other backends make, from the same bytes.
bool pins_of_pem(const std::string& pem, std::string& spki_pin, std::string& cert_pin)
{
    std::string der;
    if (!pem_to_der(pem, der))
        return false;
    cert_pin = "cert-sha256/" + base64_encode(sha256((const uint8_t*)der.data(), der.size()));

    uint8_t tag;
    size_t  h, l;
    if (!tlv(der, 0, der.size(), tag, h, l) || tag != 0x30)
        return false;
    size_t at = h;                                       // inside Certificate
    if (!tlv(der, at, der.size(), tag, h, l) || tag != 0x30)
        return false;                                    // tbsCertificate
    size_t tbs_end = at + h + l;
    at += h;
    int skip = 5;                                        // serial, signature, issuer, validity, subject
    if (tlv(der, at, tbs_end, tag, h, l) && tag == 0xA0) // the optional version
        at += h + l;
    while (skip--)
    {
        if (!tlv(der, at, tbs_end, tag, h, l))
            return false;
        at += h + l;
    }
    if (!tlv(der, at, tbs_end, tag, h, l) || tag != 0x30)
        return false;                                    // subjectPublicKeyInfo
    spki_pin = "sha256/" + base64_encode(sha256((const uint8_t*)der.data() + at, h + l));
    return true;
}

// The leaf, as the server sent it, out of CURLINFO_CERTINFO (needs CURLOPT_CERTINFO).
bool leaf_pins(const dl::Curl& c, CURL* h, std::string& spki, std::string& whole)
{
    curl_certinfo* ci = nullptr;
    if (c.curl_easy_getinfo(h, CURLINFO_CERTINFO, &ci) != CURLE_OK || !ci || ci->num_of_certs < 1)
        return false;
    for (curl_slist* sl = ci->certinfo[0]; sl; sl = sl->next)
        if (sl->data && strncmp(sl->data, "Cert:", 5) == 0)
            return pins_of_pem(sl->data + 5, spki, whole);
    return false;
}

//-----------------------------------------------------------------------------
// TLS options: the CA, the pins, verification
//-----------------------------------------------------------------------------

// The system's CA bundle: the one the environment names, else the first of the usual places.
// Namespace scope, not function statics: the build has -fno-threadsafe-statics,
// and two requests starting at once both reach these first, each on a worker.
struct CaOnce
{
    std::mutex  lock;
    bool        done = false;
    std::string value;
};
CaOnce g_ca_bundle, g_empty_ca_dir;

const std::string& system_ca_bundle()
{
    std::string&                path = g_ca_bundle.value;
    std::lock_guard<std::mutex> g(g_ca_bundle.lock);
    if (g_ca_bundle.done)
        return path;
    g_ca_bundle.done = true;
    const char* env[] = { "SSL_CERT_FILE", "CURL_CA_BUNDLE" };
    for (const char* e : env)
    {
        const char* v = getenv(e);
        struct stat st;
        if (v && *v && stat(v, &st) == 0 && S_ISREG(st.st_mode))
        {
            path = v;
            return path;
        }
    }
    const char* known[] = { "/etc/ssl/certs/ca-certificates.crt",   // Debian, Ubuntu, Alpine
                            "/etc/pki/tls/certs/ca-bundle.crt",     // Fedora, RHEL
                            "/etc/ssl/ca-bundle.pem",               // openSUSE
                            "/etc/ssl/cert.pem",                    // Alpine, macOS-alike
                            "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem" };
    for (const char* k : known)
    {
        struct stat st;
        if (stat(k, &st) == 0 && S_ISREG(st.st_mode))
        {
            path = k;
            break;
        }
    }
    return path;   // empty: curl's own default
}

// An empty directory, so a request's own CA replaces the system's store rather than adding to it.
// It has to really be ours and really be empty: a fixed path under /tmp could have been made
// first by another account, whose contents would then take part in the trust evaluation. So the
// user's runtime dir when there is one, else /tmp -- but only after checking the directory is a
// plain one of ours with no group or world access, else a fresh private one.
const std::string& empty_ca_dir()
{
    std::string&                dir = g_empty_ca_dir.value;
    std::lock_guard<std::mutex> g(g_empty_ca_dir.lock);
    if (g_empty_ca_dir.done)
        return dir;
    g_empty_ca_dir.done = true;

    char        path[280] = {};
    const char* runtime   = getenv("XDG_RUNTIME_DIR");
    if (runtime && *runtime)
        snprintf(path, sizeof path, "%s/dil-no-ca", runtime);
    else
        snprintf(path, sizeof path, "/tmp/dil-no-ca-%d", (int)getuid());

    if (mkdir(path, 0700) == 0 || errno == EEXIST)
    {
        struct stat st;
        if (lstat(path, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == getuid() &&
            (st.st_mode & 0077) == 0)
        {
            dir = path;
            return dir;
        }
    }

    // The fixed path is not ours to trust: a fresh private one, kept for the process.
    char made[] = "/tmp/dil-no-ca-XXXXXX";
    if (mkdtemp(made))
        dir = made;
    return dir;   // empty when even that failed; the caller then sets no CAPATH
}

// What an easy handle's TLS setup leaves to be undone: the temporary PEM file.
struct TlsSetup
{
    std::string ca_file;   // written for this request, removed with it
    ~TlsSetup()
    {
        if (!ca_file.empty())
            unlink(ca_file.c_str());
    }
};

#define SETOPT(h, opt, val) c.curl_easy_setopt(h, opt, val)

void apply_tls(const dl::Curl& c, CURL* h, const Tls& tls, bool want_certinfo, bool curl_pins, TlsSetup& setup,
               bool connect_only = false)
{
    if (!tls.verify)
    {
        SETOPT(h, CURLOPT_SSL_VERIFYPEER, 0L);
        SETOPT(h, CURLOPT_SSL_VERIFYHOST, 0L);
    }
    else if (!tls.ca_pem.empty())
    {
        char tmpl[] = "/tmp/dil-ca-XXXXXX";
        const int fd = mkstemp(tmpl);
        bool written = false;
        if (fd >= 0)
        {
            size_t at = 0;
            while (at < tls.ca_pem.size())
            {
                const ssize_t n = write(fd, tls.ca_pem.data() + at, tls.ca_pem.size() - at);
                if (n < 0 && errno == EINTR)
                    continue;
                if (n <= 0)
                    break;
                at += (size_t)n;
            }
            written = at == tls.ca_pem.size();
            close(fd);
            setup.ca_file = tmpl;
        }
        // Fail closed: with no file of its own (a full /tmp, a read-only one) the request
        // used to set no CAINFO at all, and curl's default store -- every public root --
        // stood in for "trust only this CA". A path that cannot load ends the handshake.
        SETOPT(h, CURLOPT_CAINFO, written ? setup.ca_file.c_str() : "/nonexistent/dil-ca-not-written");
        const std::string& no_ca = empty_ca_dir();
        SETOPT(h, CURLOPT_CAPATH, no_ca.empty() ? "/nonexistent/dil-no-ca" : no_ca.c_str());
    }
    else
    {
        const std::string& bundle = system_ca_bundle();
        if (!bundle.empty())
            SETOPT(h, CURLOPT_CAINFO, bundle.c_str());
    }
    if (want_certinfo)
        SETOPT(h, CURLOPT_CERTINFO, 1L);
    if (curl_pins && !tls.pins.empty())
    {
        std::string spec;
        for (const std::string& p : tls.pins)
            if (p.rfind("sha256/", 0) == 0)
            {
                if (!spec.empty())
                    spec += ';';
                spec += "sha256//" + p.substr(7);   // curl spells the algorithm with two slashes
            }
        if (!spec.empty())
            SETOPT(h, CURLOPT_PINNEDPUBLICKEY, spec.c_str());
    }
    // Nothing earlier may stand in for what this request asked of the handshake.
    // A reused connection has no certificate to report either (CURLINFO_CERTINFO comes from a handshake).
    if (!tls.pins.empty() || !tls.ca_pem.empty() || !tls.verify || tls.report_peer_pin)
    {
        SETOPT(h, CURLOPT_FRESH_CONNECT, 1L);
        if (!connect_only)   // a connect-only handle must keep its connection for curl_easy_send/recv
            SETOPT(h, CURLOPT_FORBID_REUSE, 1L);
        SETOPT(h, CURLOPT_SSL_SESSIONID_CACHE, 0L);
    }
}

bool matches_pins(const Tls& tls, const std::string& spki, const std::string& whole)
{
    for (const std::string& want : tls.pins)
        if (want == spki || want == whole)
            return true;
    return false;
}

//-----------------------------------------------------------------------------
// Proxies
//-----------------------------------------------------------------------------

bool host_in_no_proxy(const std::string& host, const std::string& list)
{
    const std::string h = lower(host);
    size_t at = 0;
    while (at <= list.size())
    {
        size_t comma = list.find(',', at);
        if (comma == std::string::npos)
            comma = list.size();
        std::string e = lower(trim(list.substr(at, comma - at)));
        at            = comma + 1;
        if (e.empty())
            continue;
        if (e == "*")
            return true;
        const size_t colon = e.rfind(':');
        if (colon != std::string::npos && e.find(']') == std::string::npos && e.find(':') == colon)
            e.resize(colon);
        if (!e.empty() && e[0] == '*')
            e.erase(0, 1);
        if (!e.empty() && e[0] == '.')
            e.erase(0, 1);
        if (e.empty())
            continue;
        if (h == e)
            return true;
        if (h.size() > e.size() && h.compare(h.size() - e.size(), e.size(), e) == 0 &&
            h[h.size() - e.size() - 1] == '.')
            return true;
    }
    return false;
}

const char* env_either(const char* lower_name, const char* upper_name)
{
    const char* v = getenv(lower_name);
    if (v && *v)
        return v;
    v = getenv(upper_name);
    return v && *v ? v : nullptr;
}

// The proxy for `url` as it was written -- the environment's (https_proxy / http_proxy / all_proxy, no_proxy
// honoured), else the provider's -- user:password@ and scheme (socks5h://...) and all: curl is given this, not
// the host:port parse_proxy() keeps, which lost a proxy's credentials (every request a 407), sent a SOCKS one
// HTTP, and bracketed an IPv6 one twice.
bool proxy_spec_for(const std::string& url, std::string& spec)
{
    Url u;
    if (!Url::parse(url, u))
        return false;
    const char* no = env_either("no_proxy", "NO_PROXY");
    const bool  bypass = no && host_in_no_proxy(u.host, no);
    spec.clear();
    if (!bypass)
    {
        const char* v = nullptr;
        if (u.scheme == "https" || u.scheme == "wss")
            v = env_either("https_proxy", "HTTPS_PROXY");
        else
            v = getenv("http_proxy");   // HTTP_PROXY is not trusted in a CGI-like setting: curl ignores it too
        if (!v || !*v)
            v = env_either("all_proxy", "ALL_PROXY");
        if (v)
            spec = v;
        if (spec.empty())
            if (curl::ProxyProvider p = g_provider.load())
            {
                std::string answer;
                if (p(url, answer))
                    spec = answer;
            }
    }
    return !spec.empty();
}

} // namespace

namespace curl {

void set_proxy_provider(ProxyProvider p) { g_provider.store(p); }

bool available(std::string& why)
{
    if (lib())
        return true;
    why = g_missing;
    return false;
}

bool proxy_for(const std::string& url, detail::h1::Proxy& out)
{
    std::string spec;
    return proxy_spec_for(url, spec) && detail::h1::parse_proxy(spec, out);
}

} // namespace curl

namespace {

//-----------------------------------------------------------------------------
// Our own sockets, and TLS over one: the h1::Connector
//-----------------------------------------------------------------------------

using detail::h1::Stream;

int wait_fd(int fd, bool for_write, int timeout_ms, int wake_fd)
{
    struct pollfd p[2];
    p[0] = { fd, (short)(for_write ? POLLOUT : POLLIN), 0 };
    p[1] = { wake_fd, POLLIN, 0 };
    for (;;)
    {
        const int r = poll(p, wake_fd >= 0 ? 2 : 1, timeout_ms > 0 ? timeout_ms : -1);
        if (r < 0 && errno == EINTR)
            continue;
        if (r < 0)
            return -1;
        if (r == 0)
            return 0;               // timed out
        if (wake_fd >= 0 && (p[1].revents & POLLIN))
            return 2;               // closed from another thread
        return 1;
    }
}

class PlainStream : public Stream
{
public:
    explicit PlainStream(int fd) : fd_(fd) {}
    ~PlainStream() override
    {
        if (fd_ >= 0)
            ::close(fd_);
    }

    long read(uint8_t* buf, size_t n) override
    {
        for (;;)
        {
            const ssize_t r = ::recv(fd_, buf, n, 0);
            if (r > 0)
                return (long)r;
            if (r == 0)
            {
                if (closed_)
                {
                    err = Error::Io;
                    why = "closed";
                    return -1;
                }
                return 0;
            }
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
            {
                err = Error::Timeout;
                why = "timed out waiting for the server";
            }
            else
            {
                err = Error::Io;
                why = closed_ ? "closed" : std::string("recv failed: ") + strerror(errno);
            }
            return -1;
        }
    }

    bool write(const uint8_t* data, size_t n) override
    {
        size_t at = 0;
        while (at < n)
        {
            const ssize_t k = ::send(fd_, data + at, n - at, MSG_NOSIGNAL);
            if (k < 0 && errno == EINTR)
                continue;
            if (k <= 0)
            {
                err = Error::Io;
                why = closed_ ? "closed" : std::string("send failed: ") + strerror(errno);
                return false;
            }
            at += (size_t)k;
        }
        return true;
    }

    // From another thread too: shutdown() wakes a recv() blocked in this one; the descriptor is closed by
    // the destructor, so its number cannot be reused under a reader.
    void close() override
    {
        closed_ = true;
        if (fd_ >= 0)
            ::shutdown(fd_, SHUT_RDWR);
    }

    // For TLS: the socket goes to libcurl, which closes it.
    int release()
    {
        const int fd = fd_;
        fd_          = -1;
        return fd;
    }

private:
    int               fd_;
    std::atomic<bool> closed_{ false };
};

curl_socket_t open_given_socket(void* clientp, curlsocktype, struct curl_sockaddr*)
{
    return *(curl_socket_t*)clientp;
}

int already_connected(void*, curl_socket_t, curlsocktype) { return CURL_SOCKOPT_ALREADY_CONNECTED; }

class TlsStream : public Stream
{
public:
    TlsStream(const dl::Curl& c, CURL* easy, curl_socket_t sock, int read_ms)
        : c_(c)
        , easy_(easy)
        , sock_(sock)
        , read_ms_(read_ms)
    {
#if defined(__linux__)
        wake_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
#else
        // The Mac has no eventfd: a pipe, read end polled, write end written.
        int p[2];
        if (::pipe(p) == 0)
        {
            for (int fd : p)
            {
                ::fcntl(fd, F_SETFD, FD_CLOEXEC);
                ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
            }
            wake_   = p[0];
            wake_w_ = p[1];
        }
#endif
    }
    ~TlsStream() override
    {
        {
            std::lock_guard<std::mutex> g(m_);
            if (easy_)
                c_.curl_easy_cleanup(easy_);
            easy_ = nullptr;
        }
        if (wake_ >= 0)
            ::close(wake_);
        if (wake_w_ >= 0)
            ::close(wake_w_);
    }

    long read(uint8_t* buf, size_t n) override
    {
        for (;;)
        {
            if (closed_)
            {
                err = Error::Io;
                why = "closed";
                return -1;
            }
            size_t   got = 0;
            CURLcode rc;
            {
                std::lock_guard<std::mutex> g(m_);
                rc = c_.curl_easy_recv(easy_, buf, n, &got);
            }
            if (rc == CURLE_OK)
                return (long)got;
            if (rc == CURLE_AGAIN)
            {
                const int w = wait_fd(sock_, false, read_ms_, wake_);
                if (w == 0)
                {
                    err = Error::Timeout;
                    why = "timed out waiting for the server";
                    return -1;
                }
                continue;
            }
            err = Error::Io;
            why = closed_ ? "closed" : std::string("TLS read failed: ") + c_.curl_easy_strerror(rc);
            return -1;
        }
    }

    bool write(const uint8_t* data, size_t n) override
    {
        size_t at = 0;
        while (at < n)
        {
            if (closed_)
            {
                err = Error::Io;
                why = "closed";
                return false;
            }
            size_t   sent = 0;
            CURLcode rc;
            {
                std::lock_guard<std::mutex> g(m_);
                rc = c_.curl_easy_send(easy_, data + at, n - at, &sent);
            }
            if (rc == CURLE_OK)
            {
                at += sent;
                continue;
            }
            if (rc == CURLE_AGAIN)
            {
                wait_fd(sock_, true, 0, wake_);
                continue;
            }
            err = Error::Io;
            why = std::string("TLS write failed: ") + c_.curl_easy_strerror(rc);
            return false;
        }
        return true;
    }

    void close() override
    {
        closed_ = true;
        if (wake_ >= 0)
        {
            const uint64_t one = 1;
            ssize_t        r   = ::write(wake_w_ >= 0 ? wake_w_ : wake_, &one, sizeof one);
            (void)r;
        }
        if (sock_ != CURL_SOCKET_BAD)
            ::shutdown(sock_, SHUT_RDWR);
    }

private:
    const dl::Curl&   c_;
    CURL*             easy_;
    curl_socket_t     sock_;
    int               read_ms_;
    int               wake_ = -1;
    int               wake_w_ = -1;   // the pipe's write end where there is no eventfd (the Mac)
    std::mutex        m_;
    std::atomic<bool> closed_{ false };
};

class CurlConnector : public detail::h1::Connector
{
public:
    Stream* connect(const std::string& host, int port, int connect_ms, int read_ms, Error& err,
                    std::string& why) override
    {
        addrinfo hints = {};
        hints.ai_family   = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* res     = nullptr;
        const std::string service = std::to_string(port);
        // Url keeps an IPv6 literal's brackets ("[::1]"), which getaddrinfo()
        // does not take.
        const std::string name = host.size() > 2 && host.front() == '[' && host.back() == ']'
                                     ? host.substr(1, host.size() - 2)
                                     : host;
        const int gai = getaddrinfo(name.c_str(), service.c_str(), &hints, &res);
        if (gai != 0 || !res)
        {
            err = Error::Resolve;
            why = "cannot resolve " + host + ": " + gai_strerror(gai);
            return nullptr;
        }
        int         fd   = -1;
        Error       last = Error::Connect;
        std::string last_why;
        for (addrinfo* a = res; a && fd < 0; a = a->ai_next)
        {
#if defined(SOCK_CLOEXEC)
            const int s = socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC | SOCK_NONBLOCK, a->ai_protocol);
            if (s < 0)
                continue;
#else
            // The Mac: no SOCK_CLOEXEC / SOCK_NONBLOCK, and SIGPIPE is per socket (SO_NOSIGPIPE).
            const int s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
            if (s < 0)
                continue;
            ::fcntl(s, F_SETFD, FD_CLOEXEC);
            ::fcntl(s, F_SETFL, ::fcntl(s, F_GETFL) | O_NONBLOCK);
            {
                const int one = 1;
                ::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
            }
#endif
            int rc = ::connect(s, a->ai_addr, a->ai_addrlen);
            if (rc < 0 && errno == EINPROGRESS)
            {
                const int w = wait_fd(s, true, connect_ms, -1);
                if (w == 0)
                {
                    last     = Error::Timeout;
                    last_why = "timed out connecting to " + host + ":" + service;
                    ::close(s);
                    continue;
                }
                int       soerr = 0;
                socklen_t len   = sizeof soerr;
                getsockopt(s, SOL_SOCKET, SO_ERROR, &soerr, &len);
                if (soerr != 0)
                {
                    last_why = "cannot connect to " + host + ":" + service + ": " + strerror(soerr);
                    ::close(s);
                    continue;
                }
                rc = 0;
            }
            if (rc < 0)
            {
                last_why = "cannot connect to " + host + ":" + service + ": " + strerror(errno);
                ::close(s);
                continue;
            }
            fd = s;
        }
        freeaddrinfo(res);
        if (fd < 0)
        {
            err = last;
            why = last_why.empty() ? "cannot connect to " + host + ":" + service : last_why;
            return nullptr;
        }
        // Blocking from here, with the read timeout on it.
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
        const int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        if (read_ms > 0)
        {
            timeval tv;
            tv.tv_sec  = read_ms / 1000;
            tv.tv_usec = (read_ms % 1000) * 1000;
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        }
        return new PlainStream(fd);
    }

    Stream* secure(Stream* plain, const std::string& host, int port, const Tls& tls, int read_timeout_ms,
                   Response& out, Error& err, std::string& why) override
    {
        const dl::Curl* cp = lib();
        if (!cp)
        {
            err = Error::Unsupported;
            why = g_missing;
            delete plain;
            return nullptr;
        }
        const dl::Curl& c = *cp;
        // `plain` is always ours (connect() above, or a CONNECT tunnel made on one).
        PlainStream*  ps   = static_cast<PlainStream*>(plain);
        curl_socket_t sock = (curl_socket_t)ps->release();
        delete ps;
        if (sock < 0)
        {
            err = Error::Io;
            why = "the connection was already closed";
            return nullptr;
        }

        CURL* easy = c.curl_easy_init();
        if (!easy)
        {
            ::close(sock);
            err = Error::Internal;
            why = "libcurl would not make a handle";
            return nullptr;
        }
        // Url keeps an IPv6 literal's brackets: bracketed once here, not twice ("https://[[::1]]:443/").
        const std::string bare      = host.size() > 2 && host.front() == '[' && host.back() == ']'
                                          ? host.substr(1, host.size() - 2)
                                          : host;
        const bool        literal6  = bare.find(':') != std::string::npos;
        const std::string host_port = (literal6 ? "[" + bare + "]" : bare) + ":" + std::to_string(port);
        const std::string url       = "https://" + host_port + "/";
        // The name is given the address of the tunnel's far end, so nothing is looked up that may not resolve
        // here: the socket is already connected, whatever it is connected to. An address is never looked up.
        curl_slist* resolve = literal6 ? nullptr : c.curl_slist_append(nullptr, (host_port + ":127.0.0.1").c_str());

        TlsSetup setup;
        char     errbuf[CURL_ERROR_SIZE] = {};
        curl_socket_t* given = new curl_socket_t(sock);
        SETOPT(easy, CURLOPT_URL, url.c_str());
        SETOPT(easy, CURLOPT_CONNECT_ONLY, 1L);
        SETOPT(easy, CURLOPT_NOSIGNAL, 1L);
        SETOPT(easy, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
        SETOPT(easy, CURLOPT_ERRORBUFFER, errbuf);
        SETOPT(easy, CURLOPT_RESOLVE, resolve);
        SETOPT(easy, CURLOPT_OPENSOCKETFUNCTION, &open_given_socket);
        SETOPT(easy, CURLOPT_OPENSOCKETDATA, given);
        SETOPT(easy, CURLOPT_SOCKOPTFUNCTION, &already_connected);
        SETOPT(easy, CURLOPT_CONNECTTIMEOUT_MS, 15000L);
        // Every pin is ours to check after the handshake, whichever kind it is, so no CURLOPT_PINNEDPUBLICKEY.
        apply_tls(c, easy, tls, !tls.pins.empty() || tls.report_peer_pin, false, setup, true);

        const CURLcode rc = c.curl_easy_perform(easy);
        c.curl_slist_free_all(resolve);
        delete given;
        if (rc != CURLE_OK)
        {
            err = classify(rc);
            why = std::string("TLS to ") + host_port + ": " + (errbuf[0] ? errbuf : c.curl_easy_strerror(rc));
            c.curl_easy_cleanup(easy);
            return nullptr;
        }

        if (!tls.pins.empty() || tls.report_peer_pin)
        {
            std::string spki, whole;
            if (!leaf_pins(c, easy, spki, whole))
            {
                if (!tls.pins.empty())
                {
                    err = Error::Tls;
                    why = "the server's certificate could not be read";
                    c.curl_easy_cleanup(easy);
                    return nullptr;
                }
            }
            else
            {
                out.peer_pin  = spki.empty() ? whole : spki;
                out.peer_cert = whole;
                if (!tls.pins.empty() && !matches_pins(tls, spki, whole))
                {
                    err = Error::Tls;
                    why = "the server's certificate does not match any pin (it is " + out.peer_pin + ")";
                    c.curl_easy_cleanup(easy);
                    return nullptr;
                }
            }
        }

        curl_socket_t active = CURL_SOCKET_BAD;
        c.curl_easy_getinfo(easy, CURLINFO_ACTIVESOCKET, &active);
        // The request's read timeout, not a number of this file's own: 0 means
        // wait forever, exactly as it does on the plain stream.
        TlsStream* s = new TlsStream(c, easy, active == CURL_SOCKET_BAD ? sock : active, read_timeout_ms);
        return s;
    }
};

CurlConnector g_connector;

//-----------------------------------------------------------------------------
// One hop through curl
//-----------------------------------------------------------------------------

struct Xfer
{
    const Request* r   = nullptr;
    Response*      out = nullptr;
    Transfer*      t   = nullptr;

    // The answer
    int         status = 0;
    std::string status_text;
    Headers     headers;
    std::string last_name;
    bool        head_done = false;
    int64_t     total_in  = -1;
    int64_t     got       = 0;
    bool        stopped   = false;   // the core said stop (push said no, or cancelled): quiet

    // The body going out
    int64_t sent       = 0;
    bool    own_body   = false;      // Transfer::pull is null: Request::body, whole
    size_t  body_at    = 0;
};

void begin_answer(Xfer* x)
{
    if (x->head_done)
        return;
    x->head_done = true;
    x->total_in  = content_length(x->headers);
    if (x->t->answering)
        x->t->answering(x->t->ctx);
    if (x->t->received)
        x->t->received(x->t->ctx, 0, x->total_in);
}

size_t on_header(char* b, size_t sz, size_t n, void* u)
{
    Xfer*             x    = (Xfer*)u;
    const size_t      size = sz * n;
    const std::string line = trim(std::string(b, size));
    if (line.compare(0, 5, "HTTP/") == 0)
    {
        // A status line: a new head (1xx and the like are replaced by the next).
        x->headers.clear();
        x->last_name.clear();
        x->head_done = false;
        const size_t sp = line.find(' ');
        x->status       = sp == std::string::npos ? 0 : atoi(line.c_str() + sp + 1);
        const size_t sp2 = sp == std::string::npos ? sp : line.find(' ', sp + 1);
        x->status_text   = sp2 == std::string::npos ? std::string() : trim(line.substr(sp2 + 1));
        return size;
    }
    if (line.empty())
    {
        if (x->status >= 200)
            begin_answer(x);
        return size;
    }
    if (line[0] == ' ' || line[0] == '\t')
        return size;   // an obsolete folded line is already trimmed into one by curl for HTTP/1; ignore the rest
    const size_t colon = line.find(':');
    if (colon == std::string::npos)
        return size;
    x->headers.add(trim(line.substr(0, colon)), trim(line.substr(colon + 1)));
    return size;
}

size_t on_write(char* p, size_t sz, size_t n, void* u)
{
    Xfer* x = (Xfer*)u;
    begin_answer(x);
    const size_t size = sz * n;
    if (x->t->cancelled && x->t->cancelled(x->t->ctx))
    {
        x->stopped = true;
        return 0;
    }
    x->got += (int64_t)size;
    if (x->t->push && !x->t->push(x->t->ctx, (const uint8_t*)p, size))
    {
        x->stopped = true;
        return 0;
    }
    if (x->t->received)
        x->t->received(x->t->ctx, x->got, x->total_in);
    return size;
}

size_t on_read(char* b, size_t sz, size_t n, void* u)
{
    Xfer*        x   = (Xfer*)u;
    const size_t cap = sz * n;
    if (x->t->cancelled && x->t->cancelled(x->t->ctx))
    {
        x->stopped = true;
        return CURL_READFUNC_ABORT;
    }
    size_t got = 0;
    if (x->t->pull)
    {
        got = x->t->pull(x->t->ctx, (uint8_t*)b, cap);
        if (got == 0 && x->t->cancelled && x->t->cancelled(x->t->ctx))
        {
            // A body that could not be read: broken off, not ended.
            x->stopped = true;
            return CURL_READFUNC_ABORT;
        }
    }
    else if (x->body_at < x->r->body.size())
    {
        got = std::min(cap, x->r->body.size() - x->body_at);
        memcpy(b, x->r->body.data() + x->body_at, got);
        x->body_at += got;
    }
    if (got)
    {
        x->sent += (int64_t)got;
        if (x->t->sent)
            x->t->sent(x->t->ctx, x->sent, x->t->length);
    }
    return got;
}

int on_progress(void* u, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    Xfer* x = (Xfer*)u;
    if (x->t->cancelled && x->t->cancelled(x->t->ctx))
    {
        x->stopped = true;
        return 1;
    }
    return 0;
}

// A cancel from the frame thread: a flag and a wake-up. The multi handle is alive for as long as the
// registration is up (Abortable).
struct Cancel
{
    std::atomic<bool> flag{ false };
    CURLM*            multi = nullptr;
    const dl::Curl*   c     = nullptr;
};

void abort_hop(void* target)
{
    Cancel* x = (Cancel*)target;
    x->flag.store(true);
    if (x->c->curl_multi_wakeup)
        x->c->curl_multi_wakeup(x->multi);
}

struct Abortable
{
    Transfer* t = nullptr;
    bool      released = false;
    Abortable(Transfer& tr, Cancel* c) : t(&tr)
    {
        if (t->abortable)
            t->abortable(t->ctx, c, &abort_hop);
    }
    ~Abortable() { release(); }
    void release()
    {
        if (released)
            return;
        released = true;
        if (t->abortable)
            t->abortable(t->ctx, nullptr, nullptr);
    }
};

// The route through our own HTTP/1.1 client over our own sockets.
void perform_h1(const Request& r, Response& out, Transfer& t, const detail::h1::Proxy& proxy)
{
    detail::h1::perform(r, out, t, g_connector, proxy);
}

} // namespace

//-----------------------------------------------------------------------------
// The backend
//-----------------------------------------------------------------------------

void perform(const Request& r, Response& out, Transfer& t)
{
    Url url;
    if (!Url::parse(r.url, url) || (url.scheme != "http" && url.scheme != "https"))
    {
        fail(out, Error::BadUrl, "not an http or https URL: " + r.url);
        return;
    }
    const dl::Curl* cp = lib();
    if (!cp)
    {
        fail(out, Error::Unsupported, g_missing);
        return;
    }
    const dl::Curl& c = *cp;

    // The proxy this hop goes through, when there is one we can address.
    detail::h1::Proxy proxy;
    bool              have_proxy = false;
    std::string       proxy_spec;   // the environment's or the provider's, as written
    if (!r.proxy.empty())
        have_proxy = detail::h1::parse_proxy(r.proxy, proxy);
    else
        have_proxy = proxy_spec_for(r.url, proxy_spec) && detail::h1::parse_proxy(proxy_spec, proxy);

    bool whole_cert_pin = false;
    for (const std::string& p : r.tls.pins)
        if (p.rfind("cert-sha256/", 0) == 0)
            whole_cert_pin = true;

    // Answering a proxy's 407 with the credentials the request carries, or pinning the whole certificate:
    // DIL's own HTTP/1.1 client does both, over our own socket.
    if (whole_cert_pin || (!r.proxy_user.empty() && have_proxy))
    {
        if (!r.proxy.empty() && !have_proxy)
        {
            fail(out, Error::BadUrl, "not a proxy address: " + r.proxy);
            return;
        }
        perform_h1(r, out, t, have_proxy ? proxy : detail::h1::Proxy());
        return;
    }

    Xfer xf;
    xf.r   = &r;
    xf.out = &out;
    xf.t   = &t;
    xf.own_body = !t.pull;

    CURL* h = c.curl_easy_init();
    if (!h)
    {
        fail(out, Error::Internal, "libcurl would not make a handle");
        return;
    }

    char        errbuf[CURL_ERROR_SIZE] = {};
    curl_slist* header_list             = nullptr;
    TlsSetup    tls_setup;

    const bool has_body = t.length != 0 || r.method == Method::Post || r.method == Method::Put ||
                          r.method == Method::Patch;
    const int64_t body_length = xf.own_body ? (int64_t)r.body.size() : t.length;
    const bool    chunked     = has_body && body_length < 0;

    SETOPT(h, CURLOPT_URL, r.url.c_str());
    SETOPT(h, CURLOPT_NOSIGNAL, 1L);
    SETOPT(h, CURLOPT_FOLLOWLOCATION, 0L);
    // A CONNECT tunnel's own "200 Connection established" must not reach
    // on_header: its blank line would start the answer -- answering() and the
    // stall clock -- at tunnel setup, before the request has even gone out.
    SETOPT(h, CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
    SETOPT(h, CURLOPT_ACCEPT_ENCODING, "");
    SETOPT(h, CURLOPT_ERRORBUFFER, errbuf);
    SETOPT(h, CURLOPT_USERAGENT, "DIL/1.0");
    SETOPT(h, CURLOPT_HEADERFUNCTION, &on_header);
    SETOPT(h, CURLOPT_HEADERDATA, &xf);
    SETOPT(h, CURLOPT_WRITEFUNCTION, &on_write);
    SETOPT(h, CURLOPT_WRITEDATA, &xf);
    SETOPT(h, CURLOPT_NOPROGRESS, 0L);
    SETOPT(h, CURLOPT_XFERINFOFUNCTION, &on_progress);
    SETOPT(h, CURLOPT_XFERINFODATA, &xf);
    SETOPT(h, CURLOPT_HTTP_VERSION, (long)(g_http2 ? CURL_HTTP_VERSION_2TLS : CURL_HTTP_VERSION_1_1));
    if (g_share)
        SETOPT(h, CURLOPT_SHARE, g_share);

    // The method and the body.
    switch (r.method)
    {
    case Method::Get:
        // Without this a GET with a body would go out as PUT (CURLOPT_UPLOAD's
        // default method), which neither of the other backends does.
        if (has_body)
            SETOPT(h, CURLOPT_CUSTOMREQUEST, "GET");
        break;
    case Method::Head:
        SETOPT(h, CURLOPT_NOBODY, 1L);
        break;
    default:
        SETOPT(h, CURLOPT_CUSTOMREQUEST, method_name(r.method));
        break;
    }
    if (has_body && r.method != Method::Head)
    {
        SETOPT(h, CURLOPT_UPLOAD, 1L);
        SETOPT(h, CURLOPT_READFUNCTION, &on_read);
        SETOPT(h, CURLOPT_READDATA, &xf);
        if (body_length >= 0)
            SETOPT(h, CURLOPT_INFILESIZE_LARGE, (curl_off_t)body_length);
    }

    // The headers: the request's own, plus what keeps curl from adding or waiting on its own.
    for (const Headers::Entry& e : r.headers)
    {
        const std::string line = e.value.empty() ? e.name + ";" : e.name + ": " + e.value;
        header_list            = c.curl_slist_append(header_list, line.c_str());
    }
    if (!r.headers.has("Expect"))
        header_list = c.curl_slist_append(header_list, "Expect:");
    if (chunked && !r.headers.has("Transfer-Encoding"))
        header_list = c.curl_slist_append(header_list, "Transfer-Encoding: chunked");
    SETOPT(h, CURLOPT_HTTPHEADER, header_list);

    // Timeouts: the connect and, for the gap between pieces of the answer, a floor of one byte a second.
    if (r.connect_timeout_ms > 0)
        SETOPT(h, CURLOPT_CONNECTTIMEOUT_MS, (long)r.connect_timeout_ms);
    if (r.read_timeout_ms > 0)
    {
        SETOPT(h, CURLOPT_LOW_SPEED_LIMIT, 1L);
        SETOPT(h, CURLOPT_LOW_SPEED_TIME, (long)((r.read_timeout_ms + 999) / 1000));
    }

    // A proxy: the request's (without credentials -- those took the other route above unless the address
    // was not one we could parse), else the environment's, which curl reads itself, else the desktop's.
    if (!r.proxy.empty())
    {
        SETOPT(h, CURLOPT_PROXY, r.proxy.c_str());
        if (!r.proxy_user.empty())
        {
            SETOPT(h, CURLOPT_PROXYUSERNAME, r.proxy_user.c_str());
            SETOPT(h, CURLOPT_PROXYPASSWORD, r.proxy_password.c_str());
            SETOPT(h, CURLOPT_PROXYAUTH, (long)CURLAUTH_ANY);
        }
    }
    else if (!proxy_spec.empty())
    {
        SETOPT(h, CURLOPT_PROXY, proxy_spec.c_str());
    }

    if (url.secure())
        apply_tls(c, h, r.tls, !r.tls.pins.empty() || r.tls.report_peer_pin, true, tls_setup);

    // One multi handle for this hop, on this thread, so that every callback the Transfer has runs here.
    CURLM* m = c.curl_multi_init();
    if (!m)
    {
        c.curl_easy_cleanup(h);
        c.curl_slist_free_all(header_list);
        fail(out, Error::Internal, "libcurl would not make a multi handle");
        return;
    }
    Cancel cancel;
    cancel.multi = m;
    cancel.c     = &c;
    Abortable abortable(t, &cancel);

    c.curl_multi_add_handle(m, h);
    CURLcode res     = CURLE_OK;
    bool     done    = false;
    bool     aborted = false;
    int      running = 0;
    while (!done)
    {
        const CURLMcode mc = c.curl_multi_perform(m, &running);
        if (mc != CURLM_OK && mc != CURLM_CALL_MULTI_PERFORM)
        {
            res  = CURLE_FAILED_INIT;
            done = true;
            break;
        }
        int left = 0;
        while (CURLMsg* msg = c.curl_multi_info_read(m, &left))
            if (msg->msg == CURLMSG_DONE && msg->easy_handle == h)
            {
                res  = msg->data.result;
                done = true;
            }
        if (done)
            break;
        if (cancel.flag.load())
        {
            aborted = true;
            break;
        }
        if (xf.stopped)
            break;
        int nfds = 0;
        if (c.curl_multi_poll)
            c.curl_multi_poll(m, nullptr, 0, 200, &nfds);
        else
            c.curl_multi_wait(m, nullptr, 0, 100, &nfds);
    }

    // What is read off the handle before it goes.
    long status = 0;
    c.curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status);
    // The CONNECT's own answer, for a tunnel the proxy refused: its headers
    // are suppressed, so this is where the 407 and the offered schemes are.
    long connect_code = 0;
    long proxy_auth   = 0;
    if (url.secure() && (have_proxy || !r.proxy.empty()))
    {
        c.curl_easy_getinfo(h, CURLINFO_HTTP_CONNECTCODE, &connect_code);
        c.curl_easy_getinfo(h, CURLINFO_PROXYAUTH_AVAIL, &proxy_auth);
    }
    std::string spki, whole;
    const bool  have_cert = url.secure() && (!r.tls.pins.empty() || r.tls.report_peer_pin) && leaf_pins(c, h, spki, whole);
    const std::string why_text = errbuf[0] ? std::string(errbuf) : std::string(c.curl_easy_strerror(res));

    // Down in the order that matters: the registration first, so no cancel is waking a multi that is going.
    abortable.release();
    c.curl_multi_remove_handle(m, h);
    c.curl_easy_cleanup(h);
    c.curl_multi_cleanup(m);
    c.curl_slist_free_all(header_list);

    if (have_cert)
    {
        out.peer_pin  = spki.empty() ? whole : spki;
        out.peer_cert = whole;
    }
    out.url = url.str();

    if (aborted)
    {
        fail(out, Error::Cancelled, "cancelled");
        return;
    }

    const bool head_in = xf.head_done || (status > 0 && xf.status > 0);
    if (xf.stopped && (res == CURLE_OK || res == CURLE_WRITE_ERROR || res == CURLE_ABORTED_BY_CALLBACK ||
                       res == CURLE_READ_ERROR || res == CURLE_RECV_ERROR))
    {
        // The core stopped the transfer and says why itself.
        if (head_in)
        {
            out.status      = xf.status;
            out.status_text = xf.status_text;
            out.headers     = xf.headers;
        }
        return;
    }

    if (res != CURLE_OK)
    {
        // The proxy refused the CONNECT: that 407 is the hop's answer -- so the
        // stored-credentials hook and on_proxy_auth_required() hear about it,
        // exactly as they do for a plain-http 407. The schemes the proxy
        // offered are rebuilt from what curl kept of the suppressed headers.
        if (connect_code == 407)
        {
            out.status      = 407;
            out.status_text = "Proxy Authentication Required";
            if (proxy_auth & CURLAUTH_NEGOTIATE)
                out.headers.add("Proxy-Authenticate", "Negotiate");
            if (proxy_auth & CURLAUTH_NTLM)
                out.headers.add("Proxy-Authenticate", "NTLM");
            if (proxy_auth & CURLAUTH_DIGEST)
                out.headers.add("Proxy-Authenticate", "Digest");
            if (proxy_auth & CURLAUTH_BASIC)
                out.headers.add("Proxy-Authenticate", "Basic");
            out.error = Error::None;
            out.message.clear();
            out.body.clear();
            return;
        }

        const Error e = classify(res);
        std::string why;
        if (res == CURLE_SSL_PINNEDPUBKEYNOTMATCH)
            why = "the server's certificate does not match any pin" +
                  (have_cert ? " (it is " + out.peer_pin + ")" : std::string());
        else if (e == Error::Tls)
            why = "the secure connection failed: " + why_text;
        else
            why = why_text + " (curl " + std::to_string((int)res) + ")";
        if (head_in && e != Error::Tls && e != Error::Resolve && e != Error::Connect)
        {
            // The status line arrived and the body did not finish: the status is true, what came of the body
            // is a fragment, so it goes.
            out.status      = xf.status;
            out.status_text = xf.status_text;
            out.headers     = xf.headers;
            out.error       = e;
            out.message     = "reading the answer: " + why;
            out.body.clear();
            return;
        }
        fail(out, e, why);
        return;
    }

    out.status      = xf.status > 0 ? xf.status : (int)status;
    out.status_text = xf.status_text;
    out.headers     = xf.headers;
    if (out.status <= 0)
        fail(out, Error::Io, "no status line came back");
}

//-----------------------------------------------------------------------------
// Logging
//-----------------------------------------------------------------------------

bool log_enabled()
{
    const char* v = getenv("DIL_NET_LOG");
    return v && v[0] && v[0] != '0';
}

void log(const char* text) { dil::log_text(dil::LogLevel::Info, "dilnet", text); }

namespace curl {

detail::h1::Connector& connector() { return g_connector; }

} // namespace curl

} // namespace backend

// A request that carries proxy credentials goes through our own HTTP/1.1 client without being asked to
// (see perform()), so there is nothing to install.
void enable_proxy_auth() {}

} // namespace net
} // namespace dil
