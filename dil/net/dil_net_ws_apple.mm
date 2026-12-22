// dil::net::ws over NSURLSessionWebSocketTask: the connection iOS and iPadOS use.
//
// NSURLSession does the handshake and the framing; this file is the blocking face the portable core (dil_net_ws.cpp)
// wants -- open() waits for the handshake, receive() for the next message, send() for the write to be taken. The pins
// go through the same server-trust challenge as a request's (dil_net_apple.h), so a wrong pin ends the handshake
// before anything is sent. The one thing it cannot do is a ping with a payload of the app's: NSURLSession sends an
// empty one and says when the pong came back, which is what ping() reports (can_ping() is true).

#include "dil/net/dil_net_apple.h"
#include "dil/net/dil_net_ws_backend.h"

#import <Foundation/Foundation.h>

#include <condition_variable>
#include <mutex>

namespace dil { namespace net { namespace ws { namespace detail { class AppleConn; } } } }

@interface DilWsDelegate : NSObject <NSURLSessionWebSocketDelegate>
{
@public
    std::mutex              m;
    std::condition_variable cv;
    bool                    opened;
    bool                    finished;   // the task completed (failed or closed)
    std::string             protocol;
    int                     close_code;
    std::string             close_reason;
    NSError*                error;
    dil::net::Tls           tls;
    std::string             host;
    dil::net::backend::apple::TrustResult trust;
    bool                    trust_seen;
}
@end

@implementation DilWsDelegate

- (instancetype)init
{
    if ((self = [super init]))
    {
        opened = finished = trust_seen = false;
        close_code = 0;
    }
    return self;
}

- (void)URLSession:(NSURLSession*)s webSocketTask:(NSURLSessionWebSocketTask*)t didOpenWithProtocol:(NSString*)p
{
    (void)s; (void)t;
    std::lock_guard<std::mutex> l(m);
    opened   = true;
    protocol = p ? std::string(p.UTF8String ?: "") : std::string();
    cv.notify_all();
}

- (void)URLSession:(NSURLSession*)s webSocketTask:(NSURLSessionWebSocketTask*)t didCloseWithCode:(NSURLSessionWebSocketCloseCode)code
            reason:(NSData*)reason
{
    (void)s; (void)t;
    std::lock_guard<std::mutex> l(m);
    close_code   = (int)code;
    close_reason = reason ? std::string((const char*)reason.bytes, reason.length) : std::string();
    finished     = true;
    cv.notify_all();
}

- (void)URLSession:(NSURLSession*)s task:(NSURLSessionTask*)t didCompleteWithError:(NSError*)e
{
    (void)s; (void)t;
    std::lock_guard<std::mutex> l(m);
    if (e)
        error = e;
    finished = true;
    cv.notify_all();
}

- (void)URLSession:(NSURLSession*)s task:(NSURLSessionTask*)t didReceiveChallenge:(NSURLAuthenticationChallenge*)ch
 completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential*))done
{
    (void)s; (void)t;
    NSURLProtectionSpace* ps = ch.protectionSpace;
    if ([ps.authenticationMethod isEqualToString:NSURLAuthenticationMethodServerTrust] &&
        dil::net::backend::apple::tls_is_special(tls))
    {
        dil::net::backend::apple::TrustResult r =
            dil::net::backend::apple::check_trust(ps.serverTrust, std::string(ps.host.UTF8String ?: ""), tls);
        {
            std::lock_guard<std::mutex> l(m);
            trust      = r;
            trust_seen = true;
        }
        if (!r.accepted)
        {
            done(NSURLSessionAuthChallengeCancelAuthenticationChallenge, nil);
            return;
        }
        done(NSURLSessionAuthChallengeUseCredential, [NSURLCredential credentialForTrust:ps.serverTrust]);
        return;
    }
    done(NSURLSessionAuthChallengePerformDefaultHandling, nil);
}

@end

namespace dil {
namespace net {
namespace ws {
namespace detail {

class AppleConn : public Conn
{
public:
    NSURLSession*              session = nil;
    NSURLSessionWebSocketTask* task = nil;
    DilWsDelegate*             delegate = nil;

    ~AppleConn() override
    {
        [task cancel];
        [session invalidateAndCancel];
    }

    bool send(bool binary, const std::string& data) override
    {
        NSURLSessionWebSocketMessage* m =
            binary ? [[NSURLSessionWebSocketMessage alloc] initWithData:[NSData dataWithBytes:data.data() length:data.size()]]
                   : [[NSURLSessionWebSocketMessage alloc] initWithString:[[NSString alloc] initWithBytes:data.data() length:data.size()
                                                                                                encoding:NSUTF8StringEncoding] ?: @""];
        __block bool ok = false;
        dispatch_semaphore_t s = dispatch_semaphore_create(0);
        [task sendMessage:m completionHandler:^(NSError* e) {
            ok = e == nil;
            dispatch_semaphore_signal(s);
        }];
        dispatch_semaphore_wait(s, DISPATCH_TIME_FOREVER);
        return ok;
    }

    bool ping(const std::string&) override
    {
        __block bool ok = false;
        dispatch_semaphore_t s = dispatch_semaphore_create(0);
        [task sendPingWithPongReceiveHandler:^(NSError* e) {
            ok = e == nil;
            dispatch_semaphore_signal(s);
        }];
        dispatch_semaphore_wait(s, dispatch_time(DISPATCH_TIME_NOW, 30 * NSEC_PER_SEC));
        return ok;
    }

    bool close(int code, const std::string& reason) override
    {
        NSData* r = reason.empty() ? nil : [NSData dataWithBytes:reason.data() length:reason.size()];
        [task cancelWithCloseCode:(NSURLSessionWebSocketCloseCode)(code ? code : 1000) reason:r];
        return true;
    }

    void receive(Incoming& in) override
    {
        __block NSURLSessionWebSocketMessage* got = nil;
        __block NSError* err = nil;
        dispatch_semaphore_t s = dispatch_semaphore_create(0);
        [task receiveMessageWithCompletionHandler:^(NSURLSessionWebSocketMessage* m, NSError* e) {
            got = m;
            err = e;
            dispatch_semaphore_signal(s);
        }];
        dispatch_semaphore_wait(s, DISPATCH_TIME_FOREVER);
        if (got)
        {
            if (got.type == NSURLSessionWebSocketMessageTypeString)
            {
                in.kind = Incoming::Text;
                in.data = std::string(got.string.UTF8String ?: "");
            }
            else
            {
                in.kind = Incoming::Binary;
                in.data.assign((const char*)got.data.bytes, got.data.length);
            }
            return;
        }
        // The task ended: a close the peer sent (with its code), or the connection failing.
        {
            std::unique_lock<std::mutex> l(delegate->m);
            delegate->cv.wait_for(l, std::chrono::milliseconds(200), [&] { return delegate->finished; });
        }
        const NSInteger code = task.closeCode;
        if (code != NSURLSessionWebSocketCloseCodeInvalid && !(err && err.code == NSURLErrorCancelled && code == 0))
        {
            in.kind   = Incoming::Close;
            in.code   = (int)code;
            in.reason = task.closeReason ? std::string((const char*)task.closeReason.bytes, task.closeReason.length) : std::string();
            return;
        }
        in.kind = Incoming::Failed;
        in.err  = Error::Io;
        in.why  = err ? std::string(err.localizedDescription.UTF8String ?: "") : "the connection closed";
    }

    void abort() override { [task cancel]; }
};

namespace {
struct Box { NSURLSessionWebSocketTask* task = nil; };
void cancel_box(void* p) { [((Box*)p)->task cancel]; }
}

Conn* open(const Target& t, OpenError& e, Abort& abort)
{
    @autoreleasepool
    {
        const Options& o = t.options;
        NSURL* url = [NSURL URLWithString:[NSString stringWithUTF8String:t.url.c_str()]];
        if (!url)
        {
            e.err = Error::BadUrl;
            e.why = "not a URL: " + t.url;
            return nullptr;
        }
        NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:url];
        req.timeoutInterval = o.connect_timeout_ms > 0 ? o.connect_timeout_ms / 1000.0 : 15.0;
        req.HTTPShouldHandleCookies = NO;
        for (const Headers::Entry& h : o.headers)
            [req addValue:[NSString stringWithUTF8String:h.value.c_str()] forHTTPHeaderField:[NSString stringWithUTF8String:h.name.c_str()]];
        if (!t.cookie.empty() && !o.headers.has("Cookie"))
            [req setValue:[NSString stringWithUTF8String:t.cookie.c_str()] forHTTPHeaderField:@"Cookie"];
        if (!o.origin.empty())
            [req setValue:[NSString stringWithUTF8String:o.origin.c_str()] forHTTPHeaderField:@"Origin"];
        if (!o.protocols.empty())
        {
            std::string joined;
            for (const std::string& p : o.protocols)
                joined += (joined.empty() ? "" : ", ") + p;
            [req setValue:[NSString stringWithUTF8String:joined.c_str()] forHTTPHeaderField:@"Sec-WebSocket-Protocol"];
        }

        DilWsDelegate* d = [[DilWsDelegate alloc] init];
        d->tls  = o.tls;
        d->host = t.u.host;
        NSURLSessionConfiguration* c = NSURLSessionConfiguration.ephemeralSessionConfiguration;
        c.HTTPCookieStorage = nil;
        c.HTTPShouldSetCookies = NO;
        c.URLCache = nil;
        NSOperationQueue* q = [[NSOperationQueue alloc] init];
        q.maxConcurrentOperationCount = 1;
        NSURLSession* session = [NSURLSession sessionWithConfiguration:c delegate:d delegateQueue:q];
        NSURLSessionWebSocketTask* task = [session webSocketTaskWithRequest:req];
        task.maximumMessageSize = (NSInteger)o.max_message;
        Box box;
        box.task = task;
        abort.set(&box, &cancel_box);
        [task resume];

        // The handshake: opened, or ended.
        bool opened = false;
        {
            std::unique_lock<std::mutex> l(d->m);
            d->cv.wait(l, [&] { return d->opened || d->finished; });
            opened = d->opened;
        }
        abort.set(nullptr, nullptr);
        NSHTTPURLResponse* resp = [task.response isKindOfClass:NSHTTPURLResponse.class] ? (NSHTTPURLResponse*)task.response : nil;
        Headers headers;
        if (resp)
            for (NSString* k in resp.allHeaderFields)
                headers.add(std::string(k.UTF8String ?: ""), std::string([NSString stringWithFormat:@"%@", resp.allHeaderFields[k]].UTF8String ?: ""));
        if (!opened)
        {
            e.status  = resp ? (int)resp.statusCode : 0;
            e.headers = headers;
            bool tls_failed;
            std::string tls_why;
            {
                std::lock_guard<std::mutex> l(d->m);
                tls_failed = d->trust_seen && !d->trust.accepted;
                tls_why    = d->trust.why;
            }
            NSError* err = d->error;
            if (tls_failed)
            {
                e.err = Error::Tls;
                e.why = tls_why;
            }
            else if (err && err.code == NSURLErrorCancelled)
            {
                e.err = Error::Cancelled;
                e.why = "cancelled";
            }
            else if (err && [err.domain isEqualToString:NSURLErrorDomain])
            {
                switch (err.code)
                {
                case NSURLErrorTimedOut: e.err = Error::Timeout; break;
                case NSURLErrorCannotFindHost: case NSURLErrorDNSLookupFailed: e.err = Error::Resolve; break;
                case NSURLErrorCannotConnectToHost: e.err = Error::Connect; break;
                case NSURLErrorNotConnectedToInternet: e.err = Error::Offline; break;
                case NSURLErrorSecureConnectionFailed: case NSURLErrorServerCertificateUntrusted:
                case NSURLErrorServerCertificateHasUnknownRoot: case NSURLErrorServerCertificateHasBadDate:
                    e.err = Error::Tls; break;
                default: e.err = Error::Io; break;
                }
                e.why = std::string(err.localizedDescription.UTF8String ?: "");
            }
            else
            {
                e.err = Error::Io;
                e.why = e.status ? "the server answered " + std::to_string(e.status) + " to the upgrade" : "the handshake failed";
            }
            [session invalidateAndCancel];
            return nullptr;
        }
        AppleConn* c2 = new AppleConn();
        c2->session  = session;
        c2->task     = task;
        c2->delegate = d;
        {
            std::lock_guard<std::mutex> l(d->m);
            c2->protocol = d->protocol;
        }
        c2->headers = headers;
        return c2;
    }
}

bool can_ping() { return true; }

} // namespace detail
} // namespace ws
} // namespace net
} // namespace dil
