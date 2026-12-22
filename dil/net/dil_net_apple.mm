// dil::net over NSURLSession: the backend iOS and iPadOS use, and which also builds
// for the Mac, where it is a second check beside the libcurl one (tools/ios/net-tests-mac.sh).
//
//   one session     a shared ephemeral session carries every ordinary request: HTTP/2, connection reuse, the
//                   system's proxies and trust. No cookies and no cache of its own -- DIL's jar and DIL's cache are
//                   above (Request::use_cookies, cache_mode) -- and no redirects: a 3xx comes back as the answer
//                   with its Location, and dil_net.cpp decides (max_redirects, the POST-to-GET rule).
//   pins and trust  a request with pins, a CA of its own, verification off, or a proxy of its own gets a session of
//                   its own, so it makes a connection of its own: a pin never rides on a connection made earlier.
//                   The pins are checked in the server-trust challenge (dil_net_apple.h), in the handshake, before
//                   a byte of the request goes out.
//   threads         NSURLSession calls its delegate on a queue of its own; everything it learns is queued for the
//                   worker thread that is performing the request, which then makes the calls the Transfer
//                   promises to be on that thread (push, received, sent, answering). The queue is bounded: a slow
//                   consumer holds the socket, rather than the process's memory.
//   uploads         a body held whole goes as data; a pulled one (a file, a BodySource) as a stream fed by a thread
//                   of its own, with Content-Length when the length is known and chunked when it is not.
//   cancelling      Transfer::abortable registers the task; cancel() from the frame thread cancels it.
//
// Headers come out of allHeaderFields, which is unordered and folds repeats: Set-Cookie is unfolded again (a comma
// that starts a new `name=` is a boundary, one inside an Expires date is not) so the jar hears each cookie.
// connect_timeout_ms and read_timeout_ms are one number to NSURLSession (the longest silence): the read timeout is used.

#include "dil/net/dil_net.h"
#include "dil/net/dil_net_apple.h"
#include "dil/runtime/dil_log.h"

#import <Foundation/Foundation.h>
#import <Security/Security.h>
#include <CommonCrypto/CommonDigest.h>

#include <stdlib.h>
#include <strings.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace dil {
namespace net {
namespace backend {

namespace apple {

namespace {

std::string sha256(const uint8_t* p, size_t n)
{
    uint8_t h[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(p, (CC_LONG)n, h);
    return std::string((const char*)h, sizeof h);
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
    if (l > end - (at + header))
        return false;
    len = l;
    return true;
}

// The certificates in a PEM, as DER.
std::vector<std::string> pem_certs(const std::string& pem)
{
    std::vector<std::string> out;
    size_t at = 0;
    for (;;)
    {
        const size_t begin = pem.find("-----BEGIN CERTIFICATE-----", at);
        if (begin == std::string::npos)
            break;
        const size_t body = begin + 27;
        const size_t end  = pem.find("-----END", body);
        if (end == std::string::npos)
            break;
        std::string der;
        unsigned acc = 0;   // unsigned: only its low bits are read, and an int overflowed (UB)
        int bits = 0;
        for (size_t i = body; i < end; ++i)
        {
            const char c = pem[i];
            int v;
            if (c >= 'A' && c <= 'Z') v = c - 'A';
            else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
            else if (c >= '0' && c <= '9') v = c - '0' + 52;
            else if (c == '+') v = 62;
            else if (c == '/') v = 63;
            else continue;
            acc = (acc << 6) | (unsigned)v;
            bits += 6;
            if (bits >= 8)
            {
                bits -= 8;
                der.push_back((char)((acc >> bits) & 0xFF));
            }
        }
        if (!der.empty())
            out.push_back(der);
        at = end + 5;
    }
    return out;
}

} // namespace

bool pins_of_der(const std::string& der, std::string& spki_pin, std::string& cert_pin)
{
    cert_pin = "cert-sha256/" + base64_encode(sha256((const uint8_t*)der.data(), der.size()));
    uint8_t tag;
    size_t  h, l;
    if (!tlv(der, 0, der.size(), tag, h, l) || tag != 0x30)
        return false;
    size_t at = h;
    if (!tlv(der, at, der.size(), tag, h, l) || tag != 0x30)
        return false;
    const size_t tbs_end = at + h + l;
    at += h;
    int skip = 5;   // serial, signature, issuer, validity, subject
    if (tlv(der, at, tbs_end, tag, h, l) && tag == 0xA0)
        at += h + l;
    while (skip--)
    {
        if (!tlv(der, at, tbs_end, tag, h, l))
            return false;
        at += h + l;
    }
    if (!tlv(der, at, tbs_end, tag, h, l) || tag != 0x30)
        return false;
    spki_pin = "sha256/" + base64_encode(sha256((const uint8_t*)der.data() + at, h + l));
    return true;
}

bool tls_is_special(const Tls& tls)
{
    return !tls.pins.empty() || !tls.ca_pem.empty() || !tls.verify || tls.report_peer_pin;
}

TrustResult check_trust(SecTrustRef trust, const std::string& host, const Tls& tls)
{
    TrustResult r;
    // The leaf, as the server sent it.
    std::string der;
    if (CFArrayRef chain = SecTrustCopyCertificateChain(trust))
    {
        if (CFArrayGetCount(chain) > 0)
        {
            SecCertificateRef leaf = (SecCertificateRef)CFArrayGetValueAtIndex(chain, 0);
            if (CFDataRef d = SecCertificateCopyData(leaf))
            {
                der.assign((const char*)CFDataGetBytePtr(d), (size_t)CFDataGetLength(d));
                CFRelease(d);
            }
        }
        CFRelease(chain);
    }
    std::string spki, whole;
    const bool have = !der.empty() && pins_of_der(der, spki, whole);
    if (have || !whole.empty())
    {
        r.peer_pin  = spki.empty() ? whole : spki;
        r.peer_cert = whole;
    }

    // The chain and the name: the system's roots, or the CA the request brought and nothing else, or none of it.
    if (!tls.ca_pem.empty())
    {
        NSMutableArray* anchors = [NSMutableArray array];
        for (const std::string& c : pem_certs(tls.ca_pem))
        {
            NSData* d = [NSData dataWithBytes:c.data() length:c.size()];
            if (SecCertificateRef cert = SecCertificateCreateWithData(nullptr, (__bridge CFDataRef)d))
                [anchors addObject:(__bridge_transfer id)cert];
        }
        if (anchors.count == 0)
        {
            r.accepted = false;
            r.why      = "the CA certificate could not be read";
            return r;
        }
        SecTrustSetAnchorCertificates(trust, (__bridge CFArrayRef)anchors);
        SecTrustSetAnchorCertificatesOnly(trust, true);
    }
    if (tls.verify || !tls.ca_pem.empty())
    {
        SecPolicyRef policy = SecPolicyCreateSSL(true, (__bridge CFStringRef)[NSString stringWithUTF8String:host.c_str()]);
        SecTrustSetPolicies(trust, policy);
        CFRelease(policy);
        CFErrorRef err = nullptr;
        if (!SecTrustEvaluateWithError(trust, &err))
        {
            r.accepted = false;
            NSError* e = err ? (__bridge_transfer NSError*)err : nil;
            r.why = std::string("the certificate is not trusted: ") + (e.localizedDescription.UTF8String ?: "unknown");
            return r;
        }
    }

    if (!tls.pins.empty())
    {
        bool ok = false;
        for (const std::string& want : tls.pins)
            if (have && (want == spki || want == whole))
                ok = true;
        if (!ok)
        {
            r.accepted   = false;
            r.pin_failed = true;
            r.why        = "the server's certificate does not match any pin" +
                           (r.peer_pin.empty() ? std::string() : " (it is " + r.peer_pin + ")");
        }
    }
    return r;
}

} // namespace apple

namespace {

//-----------------------------------------------------------------------------
// One hop's state, shared between the worker and NSURLSession's queue
//-----------------------------------------------------------------------------

struct Event
{
    enum Kind { Head, Data, Sent, Done } kind = Done;
    int         status = 0;
    std::string text;       // the status text
    Headers     headers;
    std::string data;
    int64_t     a = 0, b = -1;
    int         code = 0;   // Done: the NSURLError code, or 0
    std::string domain;
    std::string message;
};

constexpr size_t kMaxQueued = 4u << 20;

struct Hop
{
    const Request* r = nullptr;
    Transfer*      t = nullptr;
    std::string    host;
    bool           secure = false;

    std::mutex              m;
    std::condition_variable cv;      // the worker waits on it
    std::condition_variable space;   // the delegate waits on it when the queue is full
    std::deque<Event>       q;
    size_t                  queued = 0;
    std::atomic<bool>       stopped{ false };   // the worker no longer wants data

    apple::TrustResult trust;
    bool               trust_seen = false;
    int                feeders = 0;

    // Held round every pull a body feeder makes, and taken once by the worker
    // after it sets `stopped`: past that, no pull is running and none starts,
    // so `t` -- the worker's, on its stack -- is never read once the hop is
    // over. A server that answers before the body is all sent (a 401, a 413)
    // ended the hop with the feeder still pulling from a file the core had
    // closed (review 2026-11-04b).
    std::mutex pull_m;
};

NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }
std::string utf8(NSString* s) { return s ? std::string(s.UTF8String ?: "") : std::string(); }

const char* reason_phrase(int s)
{
    switch (s)
    {
    case 100: return "Continue"; case 101: return "Switching Protocols";
    case 200: return "OK"; case 201: return "Created"; case 202: return "Accepted"; case 204: return "No Content";
    case 205: return "Reset Content"; case 206: return "Partial Content";
    case 300: return "Multiple Choices"; case 301: return "Moved Permanently"; case 302: return "Found";
    case 303: return "See Other"; case 304: return "Not Modified"; case 307: return "Temporary Redirect";
    case 308: return "Permanent Redirect";
    case 400: return "Bad Request"; case 401: return "Unauthorized"; case 403: return "Forbidden";
    case 404: return "Not Found"; case 405: return "Method Not Allowed"; case 406: return "Not Acceptable";
    case 407: return "Proxy Authentication Required"; case 408: return "Request Timeout"; case 409: return "Conflict";
    case 410: return "Gone"; case 411: return "Length Required"; case 412: return "Precondition Failed";
    case 413: return "Payload Too Large"; case 414: return "URI Too Long"; case 415: return "Unsupported Media Type";
    case 416: return "Range Not Satisfiable"; case 418: return "I'm a teapot"; case 422: return "Unprocessable Content";
    case 425: return "Too Early"; case 429: return "Too Many Requests";
    case 500: return "Internal Server Error"; case 501: return "Not Implemented"; case 502: return "Bad Gateway";
    case 503: return "Service Unavailable"; case 504: return "Gateway Timeout";
    default: return "";
    }
}

// Set-Cookie folded into one value by allHeaderFields: a comma followed by `name=` starts the next cookie; one
// followed by a date's day number does not.
void add_set_cookies(Headers& h, const std::string& folded)
{
    size_t start = 0;
    for (size_t i = 0; i < folded.size(); ++i)
    {
        if (folded[i] != ',')
            continue;
        size_t j = i + 1;
        while (j < folded.size() && folded[j] == ' ')
            ++j;
        size_t k = j;
        while (k < folded.size() && folded[k] != '=' && folded[k] != ';' && folded[k] != ',' && folded[k] != ' ')
            ++k;
        if (k > j && k < folded.size() && folded[k] == '=')
        {
            h.add("Set-Cookie", folded.substr(start, i - start));
            start = j;
        }
    }
    h.add("Set-Cookie", folded.substr(start));
}

Event head_of(NSHTTPURLResponse* resp)
{
    Event e;
    e.kind   = Event::Head;
    e.status = (int)resp.statusCode;
    e.text   = reason_phrase(e.status);
    for (NSString* k in resp.allHeaderFields)
    {
        NSString* v = [NSString stringWithFormat:@"%@", resp.allHeaderFields[k]];
        if ([k caseInsensitiveCompare:@"Set-Cookie"] == NSOrderedSame)
            add_set_cookies(e.headers, utf8(v));
        else
            e.headers.add(utf8(k), utf8(v));
    }
    e.a = resp.expectedContentLength;   // -1 when the server did not say
    return e;
}

Error classify(NSError* e, std::string& why)
{
    why = utf8(e.localizedDescription);
    // CFNetwork's own: a proxy that cannot be reached (kCFErrorHTTPProxyConnectionFailure 306, SOCKS 305, 310) is a connect failure.
    if ([e.domain isEqualToString:(__bridge NSString*)kCFErrorDomainCFNetwork] && (e.code == 305 || e.code == 306 || e.code == 310))
        return Error::Connect;
    if (![e.domain isEqualToString:NSURLErrorDomain])
        return Error::Io;
    switch (e.code)
    {
    case NSURLErrorBadURL:
    case NSURLErrorUnsupportedURL:
        return Error::BadUrl;
    case NSURLErrorCannotFindHost:
    case NSURLErrorDNSLookupFailed:
        return Error::Resolve;
    case NSURLErrorCannotConnectToHost:
        return Error::Connect;
    case NSURLErrorTimedOut:
        return Error::Timeout;
    case NSURLErrorNotConnectedToInternet:
    case NSURLErrorDataNotAllowed:
    case NSURLErrorInternationalRoamingOff:
        return Error::Offline;
    case NSURLErrorSecureConnectionFailed:
    case NSURLErrorServerCertificateHasBadDate:
    case NSURLErrorServerCertificateUntrusted:
    case NSURLErrorServerCertificateHasUnknownRoot:
    case NSURLErrorServerCertificateNotYetValid:
    case NSURLErrorClientCertificateRejected:
    case NSURLErrorClientCertificateRequired:
        return Error::Tls;
    case NSURLErrorAppTransportSecurityRequiresSecureConnection:
        why = "App Transport Security refused a plain http:// request: set \"allow_http\" in IosManifest.json";
        return Error::Unsupported;
    case NSURLErrorCancelled:
        return Error::Cancelled;
    default:
        return Error::Io;
    }
}

void fail(Response& out, Error e, const std::string& message)
{
    out.error   = e;
    out.message = message;
    out.status  = 0;
    out.body.clear();
}

//-----------------------------------------------------------------------------
// The body of a pulled upload: a stream fed by a thread of its own
//-----------------------------------------------------------------------------

} // namespace
} // namespace backend
} // namespace net
} // namespace dil

@interface DilBodyFeeder : NSObject
- (instancetype)initWithHop:(std::shared_ptr<dil::net::backend::Hop>)hop;
- (NSInputStream*)stream;
@end

@implementation DilBodyFeeder
{
    std::shared_ptr<dil::net::backend::Hop> _hop;   // kept: the thread reads it after the worker is gone
    NSOutputStream*                         _out;
}

- (instancetype)initWithHop:(std::shared_ptr<dil::net::backend::Hop>)hop
{
    if ((self = [super init]))
        _hop = std::move(hop);
    return self;
}

- (NSInputStream*)stream
{
    CFReadStreamRef  rs = nullptr;
    CFWriteStreamRef ws = nullptr;
    CFStreamCreateBoundPair(nullptr, &rs, &ws, 65536);
    if (!rs || !ws)
        return nil;
    NSInputStream* in = (__bridge_transfer NSInputStream*)rs;
    _out              = (__bridge_transfer NSOutputStream*)ws;
    NSOutputStream* out = _out;
    std::shared_ptr<dil::net::backend::Hop> hop = _hop;
    DilBodyFeeder* keep = self;   // lives as long as the thread
    std::thread([out, hop, keep]() {
        @autoreleasepool
        {
            [out open];
            std::vector<uint8_t> buf(16384);
            for (;;)
            {
                size_t n = 0;
                {
                    std::lock_guard<std::mutex> g(hop->pull_m);
                    if (hop->stopped.load())
                        break;
                    n = hop->t->pull(hop->t->ctx, buf.data(), buf.size());
                }
                if (n == 0)
                    break;
                size_t at       = 0;
                bool   gave_up  = false;
                while (at < n && !hop->stopped.load())
                {
                    const NSInteger w = [out write:buf.data() + at maxLength:n - at];
                    if (w <= 0)
                    {
                        gave_up = true;
                        break;
                    }
                    at += (size_t)w;
                }
                // The session let this stream go (a second needNewBodyStream, after a
                // rewind, or the task ending): no more pulls. Going on raced the next
                // feeder for the rewound body and handed each of them pieces of it.
                if (gave_up)
                    break;
            }
            [out close];
            (void)keep;
        }
    }).detach();
    return in;
}
@end

//-----------------------------------------------------------------------------
// The delegate
//-----------------------------------------------------------------------------

@interface DilNetRouter : NSObject <NSURLSessionDataDelegate>
- (void)track:(std::shared_ptr<dil::net::backend::Hop>)hop task:(NSURLSessionTask*)task;
- (void)untrack:(NSURLSessionTask*)task;
@end

namespace dil {
namespace net {
namespace backend {
namespace {

void push_event(Hop& h, Event&& e)
{
    std::unique_lock<std::mutex> lock(h.m);
    if (e.kind == Event::Data)
    {
        // A consumer that is slow holds the socket, not the process's memory.
        h.space.wait(lock, [&] { return h.queued < kMaxQueued || h.stopped.load(); });
        if (h.stopped.load())
            return;
        h.queued += e.data.size();
    }
    h.q.push_back(std::move(e));
    h.cv.notify_one();
}

} // namespace
} // namespace backend
} // namespace net
} // namespace dil

@implementation DilNetRouter
{
    std::mutex _m;
    std::map<NSUInteger, std::shared_ptr<dil::net::backend::Hop>> _hops;
}

- (void)track:(std::shared_ptr<dil::net::backend::Hop>)hop task:(NSURLSessionTask*)task
{
    std::lock_guard<std::mutex> l(_m);
    _hops[task.taskIdentifier] = hop;
}

- (void)untrack:(NSURLSessionTask*)task
{
    std::lock_guard<std::mutex> l(_m);
    _hops.erase(task.taskIdentifier);
}

- (std::shared_ptr<dil::net::backend::Hop>)hopOf:(NSURLSessionTask*)task
{
    std::lock_guard<std::mutex> l(_m);
    auto it = _hops.find(task.taskIdentifier);
    return it == _hops.end() ? nullptr : it->second;
}

// A backend never follows a redirect: the 3xx is the answer.
- (void)URLSession:(NSURLSession*)s task:(NSURLSessionTask*)task willPerformHTTPRedirection:(NSHTTPURLResponse*)resp
        newRequest:(NSURLRequest*)req completionHandler:(void (^)(NSURLRequest*))done
{
    (void)s; (void)task; (void)resp; (void)req;
    done(nil);
}

- (void)URLSession:(NSURLSession*)s dataTask:(NSURLSessionDataTask*)task didReceiveResponse:(NSURLResponse*)resp
 completionHandler:(void (^)(NSURLSessionResponseDisposition))done
{
    (void)s;
    if (auto h = [self hopOf:task])
        if ([resp isKindOfClass:NSHTTPURLResponse.class])
            dil::net::backend::push_event(*h, dil::net::backend::head_of((NSHTTPURLResponse*)resp));
    done(NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession*)s dataTask:(NSURLSessionDataTask*)task didReceiveData:(NSData*)data
{
    (void)s;
    if (auto h = [self hopOf:task])
    {
        dil::net::backend::Event e;
        e.kind = dil::net::backend::Event::Data;
        e.data.assign((const char*)data.bytes, data.length);
        dil::net::backend::push_event(*h, std::move(e));
    }
}

- (void)URLSession:(NSURLSession*)s task:(NSURLSessionTask*)task didSendBodyData:(int64_t)n totalBytesSent:(int64_t)sent
    totalBytesExpectedToSend:(int64_t)total
{
    (void)s; (void)n;
    if (auto h = [self hopOf:task])
    {
        dil::net::backend::Event e;
        e.kind = dil::net::backend::Event::Sent;
        e.a    = sent;
        e.b    = total > 0 ? total : -1;
        dil::net::backend::push_event(*h, std::move(e));
    }
}

- (void)URLSession:(NSURLSession*)s task:(NSURLSessionTask*)task needNewBodyStream:(void (^)(NSInputStream*))done
{
    (void)s;
    auto h = [self hopOf:task];
    if (!h || !h->t || !h->t->pull)
    {
        done(nil);
        return;
    }
    // The first stream starts at the beginning; a second asks for the body again (a proxy's 407, a retried
    // connection): only a body that can be rewound can be sent twice. Under the pull lock, as a feeder's
    // pulls are: once the worker has stopped, `t` is not to be touched.
    {
        std::lock_guard<std::mutex> g(h->pull_m);
        if (h->stopped.load() || (h->feeders++ > 0 && !(h->t->rewind && h->t->rewind(h->t->ctx))))
        {
            done(nil);
            return;
        }
    }
    DilBodyFeeder* f = [[DilBodyFeeder alloc] initWithHop:h];
    done([f stream]);
}

- (void)URLSession:(NSURLSession*)s task:(NSURLSessionTask*)task didCompleteWithError:(NSError*)error
{
    (void)s;
    if (auto h = [self hopOf:task])
    {
        dil::net::backend::Event e;
        e.kind = dil::net::backend::Event::Done;
        if (error)
        {
            e.code    = (int)error.code;
            e.domain  = dil::net::backend::utf8(error.domain);
            e.message = dil::net::backend::utf8(error.localizedDescription);
            e.a       = error.code;
        }
        else
            e.a = 0;
        e.b = error ? 1 : 0;   // 1: an error
        dil::net::backend::push_event(*h, std::move(e));
    }
}

// A challenge raised for the connection rather than a task (a proxy's, on some systems): a session of its own has one hop,
// and it is that hop's.
- (void)URLSession:(NSURLSession*)s didReceiveChallenge:(NSURLAuthenticationChallenge*)ch
 completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential*))done
{
    (void)s;
    std::shared_ptr<dil::net::backend::Hop> h;
    {
        std::lock_guard<std::mutex> l(_m);
        if (_hops.size() == 1)
            h = _hops.begin()->second;
    }
    NSURLProtectionSpace* ps = ch.protectionSpace;
    if (ps.isProxy && h && !h->r->proxy_user.empty() && ch.previousFailureCount == 0)
    {
        done(NSURLSessionAuthChallengeUseCredential,
             [NSURLCredential credentialWithUser:dil::net::backend::ns(h->r->proxy_user)
                                        password:dil::net::backend::ns(h->r->proxy_password)
                                     persistence:NSURLCredentialPersistenceNone]);
        return;
    }
    done(NSURLSessionAuthChallengePerformDefaultHandling, nil);
}

// Server trust (the pins, a CA of the request's own, verification off) and a proxy's credentials.
- (void)URLSession:(NSURLSession*)s task:(NSURLSessionTask*)task didReceiveChallenge:(NSURLAuthenticationChallenge*)ch
 completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential*))done
{
    (void)s;
    auto h = [self hopOf:task];
    NSURLProtectionSpace* ps = ch.protectionSpace;
    if ([ps.authenticationMethod isEqualToString:NSURLAuthenticationMethodServerTrust])
    {
        if (!h || !dil::net::backend::apple::tls_is_special(h->r->tls))
        {
            done(NSURLSessionAuthChallengePerformDefaultHandling, nil);
            return;
        }
        dil::net::backend::apple::TrustResult r =
            dil::net::backend::apple::check_trust(ps.serverTrust, dil::net::backend::utf8(ps.host), h->r->tls);
        {
            std::lock_guard<std::mutex> l(h->m);
            h->trust      = r;
            h->trust_seen = true;
        }
        if (!r.accepted)
        {
            // Nothing has been sent: the handshake ends here.
            done(NSURLSessionAuthChallengeCancelAuthenticationChallenge, nil);
            return;
        }
        done(NSURLSessionAuthChallengeUseCredential, [NSURLCredential credentialForTrust:ps.serverTrust]);
        return;
    }
    if (ps.isProxy && h && !h->r->proxy_user.empty() && ch.previousFailureCount == 0)
    {
        done(NSURLSessionAuthChallengeUseCredential,
             [NSURLCredential credentialWithUser:dil::net::backend::ns(h->r->proxy_user)
                                        password:dil::net::backend::ns(h->r->proxy_password)
                                     persistence:NSURLCredentialPersistenceNone]);
        return;
    }
    // A server's 401 is the answer: Basic, Digest and the rest are answered above this layer, from the headers.
    done(NSURLSessionAuthChallengePerformDefaultHandling, nil);
}

@end

namespace dil {
namespace net {
namespace backend {
namespace {

DilNetRouter* shared_router = nil;
NSURLSession* shared_session = nil;

NSURLSessionConfiguration* base_config(const Request& r)
{
    NSURLSessionConfiguration* c = NSURLSessionConfiguration.ephemeralSessionConfiguration;
    c.HTTPCookieStorage      = nil;
    c.HTTPShouldSetCookies   = NO;
    c.URLCache               = nil;
    c.requestCachePolicy     = NSURLRequestReloadIgnoringLocalAndRemoteCacheData;
    c.timeoutIntervalForRequest  = 3600;
    c.timeoutIntervalForResource = 7 * 24 * 3600;
    c.waitsForConnectivity   = NO;
    c.HTTPMaximumConnectionsPerHost = 8;
    (void)r;
    return c;
}

// "[scheme://][user:password@]host[:port]" -> the dictionary NSURLSession wants.
bool proxy_dictionary(const std::string& spec, NSDictionary** dict, std::string& user, std::string& password)
{
    std::string s = spec;
    const size_t sch = s.find("://");
    if (sch != std::string::npos)
        s = s.substr(sch + 3);
    const size_t at = s.rfind('@');
    if (at != std::string::npos)
    {
        const std::string cred = s.substr(0, at);
        s = s.substr(at + 1);
        const size_t colon = cred.find(':');
        user     = percent_decode(colon == std::string::npos ? cred : cred.substr(0, colon));
        password = colon == std::string::npos ? std::string() : percent_decode(cred.substr(colon + 1));
    }
    while (!s.empty() && s.back() == '/')
        s.pop_back();
    std::string host = s;
    int port = 8080;
    const size_t colon = s.rfind(':');
    const size_t close = s.rfind(']');
    if (colon != std::string::npos && (close == std::string::npos || colon > close))
    {
        host = s.substr(0, colon);
        port = atoi(s.c_str() + colon + 1);
    }
    if (host.empty() || port <= 0)
        return false;
    *dict = @{ @"HTTPEnable" : @1, @"HTTPProxy" : ns(host), @"HTTPPort" : @(port),
               @"HTTPSEnable" : @1, @"HTTPSProxy" : ns(host), @"HTTPSPort" : @(port) };
    return true;
}

struct AbortBox
{
    NSURLSessionTask* task = nil;
};

void abort_task(void* p)
{
    AbortBox* b = (AbortBox*)p;
    [b->task cancel];
}

} // namespace

// `swallow_407`: a 407's own page is not pushed to the core -- the caller will
// ask again with credentials, and the page would otherwise land in the app's
// body, file or chunk handler ahead of the real answer.
static void perform_once(const Request& r, Response& out, Transfer& t, bool swallow_407 = false)
{
    Url url;
    if (!Url::parse(r.url, url) || (url.scheme != "http" && url.scheme != "https"))
    {
        fail(out, Error::BadUrl, "not an http or https URL: " + r.url);
        return;
    }
    @autoreleasepool
    {
        NSURL* nsurl = [NSURL URLWithString:ns(r.url)];
        if (!nsurl)
        {
            fail(out, Error::BadUrl, "not a URL: " + r.url);
            return;
        }

        auto hop = std::make_shared<Hop>();
        hop->r      = &r;
        hop->t      = &t;
        hop->host   = url.host;
        hop->secure = url.secure();
        const bool special = apple::tls_is_special(r.tls) && url.secure();

        // The session: the shared one, or one of its own when pins, a CA, relaxed verification or a proxy ask for a
        // connection that was made for them alone.
        DilNetRouter* router = nil;
        NSURLSession* session = nil;
        bool own_session = false;
        NSDictionary* proxy = nil;
        std::string proxy_user, proxy_password;
        const bool has_proxy = !r.proxy.empty() && proxy_dictionary(r.proxy, &proxy, proxy_user, proxy_password);
        if (!r.proxy.empty() && !has_proxy)
        {
            fail(out, Error::BadUrl, "not a proxy address: " + r.proxy);
            return;
        }
        if (special || has_proxy)
        {
            router = [[DilNetRouter alloc] init];
            NSURLSessionConfiguration* c = base_config(r);
            if (has_proxy)
                c.connectionProxyDictionary = proxy;
            NSOperationQueue* q = [[NSOperationQueue alloc] init];
            q.maxConcurrentOperationCount = 1;
            session     = [NSURLSession sessionWithConfiguration:c delegate:router delegateQueue:q];
            own_session = true;
        }
        else
        {
            static std::once_flag once;
            std::call_once(once, [] {
                shared_router = [[DilNetRouter alloc] init];
                NSOperationQueue* q = [[NSOperationQueue alloc] init];
                q.maxConcurrentOperationCount = 1;
                shared_session = [NSURLSession sessionWithConfiguration:base_config(Request()) delegate:shared_router delegateQueue:q];
            });
            router  = shared_router;
            session = shared_session;
        }

        // The request.
        NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:nsurl
                                                           cachePolicy:NSURLRequestReloadIgnoringLocalAndRemoteCacheData
                                                       timeoutInterval:3600];
        // One number for the longest silence: the read timeout when there is one (a stalled answer must end when the
        // request said), else the connect timeout.
        const int tmo = r.read_timeout_ms > 0 ? r.read_timeout_ms : r.connect_timeout_ms;
        if (tmo > 0)
            req.timeoutInterval = (double)tmo / 1000.0;
        req.HTTPMethod = ns(method_name(r.method));
        req.HTTPShouldHandleCookies = NO;
        for (const Headers::Entry& e : r.headers)
            [req addValue:ns(e.value) forHTTPHeaderField:ns(e.name)];
        if (!r.headers.has("User-Agent"))
            [req setValue:@"DIL/1.0" forHTTPHeaderField:@"User-Agent"];

        // The core always offers a pull (dil_net.cpp), with the length it will deliver: a body held whole goes as
        // data, a longer or open-ended one (a file, a BodySource) as a stream, and a length of 0 is no body at all.
        const bool whole    = !r.body.empty() && r.upload_from.empty() && !r.body_source;
        const bool streamed = !whole && t.pull != nullptr && t.length != 0;
        const bool has_body = streamed || whole;
        NSURLSessionTask* task = nil;
        if (streamed)
        {
            if (t.length >= 0)
                [req setValue:[NSString stringWithFormat:@"%lld", (long long)t.length] forHTTPHeaderField:@"Content-Length"];
            task = [session uploadTaskWithStreamedRequest:req];
        }
        else if (has_body && r.method != Method::Head)
        {
            NSData* d = [NSData dataWithBytes:r.body.data() length:r.body.size()];
            task = [session uploadTaskWithRequest:req fromData:d];
        }
        else
        {
            if (r.method == Method::Post || r.method == Method::Put || r.method == Method::Patch)
                req.HTTPBody = [NSData data];
            task = [session dataTaskWithRequest:req];
        }
        [router track:hop task:task];

        AbortBox box;
        box.task = task;
        if (t.abortable)
            t.abortable(t.ctx, &box, &abort_task);
        [task resume];

        // The worker's half: the calls the Transfer promises to be made on this thread.
        int       status = 0;
        std::string status_text;
        Headers   headers;
        int64_t   total = -1, got = 0;
        bool      head_in = false, stopped = false, aborted = false, done = false;
        Event     finish;
        while (!done)
        {
            Event e;
            {
                std::unique_lock<std::mutex> lock(hop->m);
                if (!hop->cv.wait_for(lock, std::chrono::milliseconds(100), [&] { return !hop->q.empty(); }))
                {
                    lock.unlock();
                    if (t.cancelled && t.cancelled(t.ctx) && !stopped)
                    {
                        aborted = true;
                        stopped = true;
                        hop->stopped = true;
                        hop->space.notify_all();
                        [task cancel];
                    }
                    continue;
                }
                e = std::move(hop->q.front());
                hop->q.pop_front();
                if (e.kind == Event::Data)
                {
                    hop->queued -= e.data.size();
                    hop->space.notify_all();
                }
            }
            switch (e.kind)
            {
            case Event::Head:
                status = e.status;
                status_text = e.text;
                headers = e.headers;
                total = e.a;
                head_in = true;
                if (t.answering)
                    t.answering(t.ctx);
                break;
            case Event::Data:
                if (stopped || (swallow_407 && status == 407))
                    break;
                if (t.push && !t.push(t.ctx, (const uint8_t*)e.data.data(), e.data.size()))
                {
                    stopped = true;
                    hop->stopped = true;
                    hop->space.notify_all();
                    [task cancel];
                    break;
                }
                got += (int64_t)e.data.size();
                if (t.received)
                    t.received(t.ctx, got, total);
                if (t.cancelled && t.cancelled(t.ctx) && !stopped)
                {
                    aborted = true;
                    stopped = true;
                    hop->stopped = true;
                    hop->space.notify_all();
                    [task cancel];
                }
                break;
            case Event::Sent:
                if (t.sent)
                    t.sent(t.ctx, e.a, e.b);
                break;
            case Event::Done:
                finish = std::move(e);
                done = true;
                break;
            }
        }

        // Down in the order that matters: the registration first, so no cancel is waking a task that is going.
        if (t.abortable)
            t.abortable(t.ctx, nullptr, nullptr);
        hop->stopped = true;
        hop->space.notify_all();
        {
            // Waits out a feeder's pull in flight; none starts after (Hop::pull_m).
            std::lock_guard<std::mutex> g(hop->pull_m);
        }
        [router untrack:task];
        if (own_session)
            [session finishTasksAndInvalidate];

        {
            std::lock_guard<std::mutex> l(hop->m);
            if (hop->trust_seen && !hop->trust.peer_pin.empty())
            {
                out.peer_pin  = hop->trust.peer_pin;
                out.peer_cert = hop->trust.peer_cert;
            }
        }
        out.url = url.str();

        if (aborted)
        {
            fail(out, Error::Cancelled, "cancelled");
            return;
        }
        if (stopped)
        {
            // The core stopped the transfer and says why itself.
            if (head_in)
            {
                out.status = status;
                out.status_text = status_text;
                out.headers = headers;
            }
            return;
        }
        if (finish.b == 1)
        {
            NSError* ne = [NSError errorWithDomain:ns(finish.domain) code:finish.code
                                          userInfo:@{ NSLocalizedDescriptionKey : ns(finish.message) }];
            std::string why;
            Error e = classify(ne, why);
            // A pin or a trust failure ended the handshake: that is a TLS error with its own words, whichever code
            // the cancelled challenge came back as.
            bool tls_failed = false;
            std::string tls_why;
            {
                std::lock_guard<std::mutex> l(hop->m);
                tls_failed = hop->trust_seen && !hop->trust.accepted;
                tls_why    = hop->trust.why;
            }
            if (tls_failed)
            {
                fail(out, Error::Tls, tls_why);
                return;
            }
            if (e == Error::Tls)
                why = "the secure connection failed: " + why;
            if (head_in && e != Error::Tls && e != Error::Resolve && e != Error::Connect && e != Error::Unsupported)
            {
                // The status line arrived and the body did not finish: the status is true, the body a fragment.
                out.status = status;
                out.status_text = status_text;
                out.headers = headers;
                out.error = e;
                out.message = "reading the answer: " + why;
                out.body.clear();
                return;
            }
            fail(out, e, why);
            return;
        }
        out.status      = status;
        out.status_text = status_text;
        out.headers     = headers;
        if (out.status <= 0)
            fail(out, Error::Io, "no status line came back");
    }
}

// Whether a Proxy-Authenticate value offers Basic among its challenges. One
// value may hold several ("Negotiate, Basic realm=\"x\""), and a challenge's
// parameters may be quoted strings with commas in them (RFC 9110 11.6.1): a
// scheme is a token at the start or after a comma, outside quotes. Only the
// first word was looked at, so a proxy that put Basic second was never
// answered.
static bool offers_basic(const std::string& v)
{
    bool   quoted = false, at_start = true;
    size_t i      = 0;
    while (i < v.size())
    {
        const char ch = v[i];
        if (quoted)
        {
            if (ch == '\\' && i + 1 < v.size())
                ++i;
            else if (ch == '"')
                quoted = false;
            ++i;
            continue;
        }
        if (ch == '"')
        {
            quoted   = true;
            at_start = false;
            ++i;
            continue;
        }
        if (ch == ',')
        {
            at_start = true;
            ++i;
            continue;
        }
        if (ch == ' ' || ch == '\t')
        {
            ++i;
            continue;
        }
        // A word: the scheme when it opens the value or follows a comma --
        // unless an '=' follows it, which makes it a parameter's name.
        size_t e = i;
        while (e < v.size() && v[e] != ' ' && v[e] != '\t' && v[e] != ',' && v[e] != '=' && v[e] != '"')
            ++e;
        if (at_start && e - i == 5 && strncasecmp(v.c_str() + i, "Basic", 5) == 0 &&
            (e == v.size() || v[e] != '='))
            return true;
        at_start = false;
        i        = e > i ? e : i + 1;
    }
    return false;
}

// A plain-http request through a proxy that answered 407 and offers Basic, with credentials in hand: asked again once with
// Proxy-Authorization, which only the proxy sees on a plain-http hop. (NSURLSession raises no proxy challenge for a
// proxy named in the request, and Digest and NTLM need the core's own HTTP/1.1 client over a connector of ours, which this
// backend does not have: those stay the 407 the request got, and `Request::proxy_login` apps use the Mac's curl.)
void perform(const Request& r, Response& out, Transfer& t)
{
    const bool may_answer = !r.proxy.empty() && !r.proxy_user.empty() && !r.headers.has("Proxy-Authorization") &&
                            r.url.compare(0, 7, "http://") == 0;
    perform_once(r, out, t, may_answer);
    if (!may_answer || out.error != Error::None || out.status != 407)
        return;
    bool basic = false;
    for (const Headers::Entry& e : out.headers)
        if (strcasecmp(e.name.c_str(), "Proxy-Authenticate") == 0 && offers_basic(e.value))
            basic = true;
    if (!basic || (t.length != 0 && !(t.rewind && t.rewind(t.ctx))))
        return;
    Request again = r;
    again.headers.set("Proxy-Authorization", "Basic " + base64_encode(r.proxy_user + ":" + r.proxy_password));
    // Into `out` itself: the body reaches the core through t.push, which writes
    // the core's Response -- this one. The answer was asked for into a second
    // Response and then moved over `out`, which threw the body (and the counts)
    // away (review 2026-11-05b).
    out.status = 0;
    out.status_text.clear();
    out.headers.clear();
    out.body.clear();
    perform_once(again, out, t);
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

} // namespace backend

// A proxy's 407 is answered in the delegate's challenge from the credentials the request carries: nothing to install.
void enable_proxy_auth() {}

} // namespace net
} // namespace dil
