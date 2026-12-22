// dil::net on Windows: WinHTTP, so the preview fetches for real.
//
// The same surface as the Android backend, and as close to the same behaviour
// as two HTTP stacks can be made: one hop, no redirect following (the core
// does that), the body pulled in blocks and pushed back in blocks, progress as
// it moves, and a hop that another thread can break off.
//
// Async, and blocking anyway. WinHTTP's synchronous mode has no way to stop a
// request that is waiting on a socket -- closing its handle from another
// thread is not supported and will eventually take the process with it -- so
// every call here is the asynchronous one, waited on immediately. That costs a
// few event objects per request and buys the one thing the core asks a backend
// for that cannot be faked: Handle::cancel() breaking a running transfer,
// which is what the Download page's Cancel button does.
//
// What is honoured here, and how:
//
//   redirects      not followed (WINHTTP_DISABLE_REDIRECTS); the 3xx and its
//                  Location go back to the core, which decides
//   cookies        not WinHTTP's (WINHTTP_DISABLE_COOKIES); dil::net's jar is
//                  the same one on both platforms
//   gzip           decompressed transparently, as HttpURLConnection does, so a
//                  screen sees the same bytes on the phone and here
//   proxy          the system's by default, or the request's, set on the
//                  request handle
//   streaming      WinHttpWriteData / WinHttpReadData a block at a time; a
//                  body of unknown length is sent with chunked framing this
//                  file writes itself, WinHTTP having none
//   pinning        the leaf's public key hashed straight after the handshake,
//                  in the SENDING_REQUEST callback, before a byte of the
//                  request -- its headers included -- goes out; a mismatch
//                  closes the request there. The same rule as the Android
//                  backend, whose trust manager does it inside the handshake
//   a custom CA    WinHTTP is told to accept an unknown issuer, and the chain
//                  is then built here against the PEM alone, so trusting a
//                  private CA replaces the system store for that request
//                  rather than adding to it
//
// Nothing throws: the preview is built with exceptions on, but this file is
// the same code the device's rules apply to, and every failure is a value.

#include "dil/net/dil_net.h"
#include "dil/net/dil_net_win32_detail.h"
#include "dil/runtime/dil_log.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <wincrypt.h>
#include <winhttp.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <map>
#include <mutex>
#include <string>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "advapi32.lib")

namespace dil {
namespace net {
namespace backend {

namespace {

// How much moves per call, in and out. The same 16 KB the Android backend
// uses, for no deeper reason than that a screen taking chunks a frame at a
// time should see them arrive the same size on both.
constexpr DWORD kChunk = 16 * 1024;

//-----------------------------------------------------------------------------
// Strings
//-----------------------------------------------------------------------------

std::wstring widen(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0)
        return std::wstring();
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], n);
    return out;
}

std::string narrow(const wchar_t* s, size_t len)
{
    if (!s || !len)
        return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, s, (int)len, nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return std::string();
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, (int)len, &out[0], n, nullptr, nullptr);
    return out;
}

//-----------------------------------------------------------------------------
// What went wrong
//-----------------------------------------------------------------------------

Error classify(DWORD code)
{
    switch (code)
    {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
        return Error::Resolve;
    case ERROR_WINHTTP_CANNOT_CONNECT:
        return Error::Connect;
    case ERROR_WINHTTP_TIMEOUT:
        return Error::Timeout;
    case ERROR_WINHTTP_SECURE_FAILURE:
    case ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED:
        return Error::Tls;
    case ERROR_WINHTTP_OPERATION_CANCELLED:
        return Error::Cancelled;
    case ERROR_WINHTTP_UNRECOGNIZED_SCHEME:
    case ERROR_WINHTTP_INVALID_URL:
        return Error::BadUrl;
    case ERROR_NOT_ENOUGH_MEMORY:
        return Error::Internal;
    case ERROR_WINHTTP_CONNECTION_ERROR:
    case ERROR_WINHTTP_INVALID_SERVER_RESPONSE:
    case ERROR_WINHTTP_REDIRECT_FAILED:
    default:
        return Error::Io;
    }
}

const char* winhttp_text(DWORD code)
{
    switch (code)
    {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:      return "the host name could not be resolved";
    case ERROR_WINHTTP_CANNOT_CONNECT:         return "the connection was refused";
    case ERROR_WINHTTP_TIMEOUT:                return "the request timed out";
    case ERROR_WINHTTP_SECURE_FAILURE:         return "the secure connection could not be trusted";
    case ERROR_WINHTTP_OPERATION_CANCELLED:    return "the request was cancelled";
    case ERROR_WINHTTP_CONNECTION_ERROR:       return "the connection was broken";
    case ERROR_WINHTTP_INVALID_SERVER_RESPONSE:return "the server's answer was not HTTP";
    case ERROR_WINHTTP_UNRECOGNIZED_SCHEME:    return "that is not a scheme WinHTTP speaks";
    case ERROR_WINHTTP_INVALID_URL:            return "that is not a URL WinHTTP accepts";
    case ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED:return "the server asked for a client certificate";
    case ERROR_NOT_ENOUGH_MEMORY:              return "out of memory";
    default:                                   return "";
    }
}

std::string message_for(DWORD code, const char* doing)
{
    char        buf[96];
    const char* text = winhttp_text(code);
    snprintf(buf, sizeof(buf), " (WinHTTP %lu)", (unsigned long)code);

    std::string s = doing ? std::string(doing) + ": " : std::string();
    s += text[0] ? text : "the request failed";
    s += buf;
    return s;
}

// What SECURE_FAILURE said, which is the only useful part of a TLS error.
std::string secure_text(DWORD flags)
{
    std::string s;
    auto add = [&](const char* what) {
        if (!s.empty())
            s += ", ";
        s += what;
    };
    if (flags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_REV_FAILED)
        add("revocation could not be checked");
    if (flags & WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CERT)
        add("the certificate is not valid");
    if (flags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_REVOKED)
        add("the certificate was revoked");
    if (flags & WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CA)
        add("the issuer is not trusted");
    if (flags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_CN_INVALID)
        add("the certificate is for another host");
    if (flags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_DATE_INVALID)
        add("the certificate has expired");
    if (flags & WINHTTP_CALLBACK_STATUS_FLAG_SECURITY_CHANNEL_ERROR)
        add("the handshake failed");
    return s;
}

void fail(Response& out, Error e, const std::string& message)
{
    out.error   = e;
    out.message = message;
    out.status  = 0;
    out.body.clear();
}

//-----------------------------------------------------------------------------
// The session
//-----------------------------------------------------------------------------
//
// One for the process, made on the first request: WinHTTP pools connections
// under it, so a second request to the same host reuses the socket, which is
// what java.net does on the phone. Its handles are used from several worker
// threads at once, which WinHTTP allows.

std::mutex g_session_lock;
HINTERNET  g_session = nullptr;

// A session per named proxy, beside the default one. A request-level
// WINHTTP_OPTION_PROXY is ignored by a session opened with
// WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY -- the automatic lookup runs and wins --
// so a request that names a proxy gets a session that was opened with that
// proxy instead. There are as many as there are distinct proxy strings, which
// in an app is one; they last as long as the process, like the default one,
// and WinHTTP pools connections under each.
std::map<std::string, HINTERNET> g_proxy_sessions;

HINTERNET session(const std::string& proxy)
{
    std::lock_guard<std::mutex> lock(g_session_lock);

    if (!proxy.empty())
    {
        auto at = g_proxy_sessions.find(proxy);
        if (at != g_proxy_sessions.end())
            return at->second;

        // "http://host:port" and "host:port" both name the same proxy.
        std::string  spec = proxy;
        const size_t sep  = spec.find("://");
        if (sep != std::string::npos)
            spec = spec.substr(sep + 3);

        std::wstring    wide = widen(spec);
        HINTERNET const one  = WinHttpOpen(L"DIL/1.0", WINHTTP_ACCESS_TYPE_NAMED_PROXY, &wide[0],
                                           WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
        // Only a session that opened is kept: caching a failure would make
        // every later request through this proxy fail for the process's life.
        if (one)
            g_proxy_sessions[proxy] = one;
        return one;
    }

    if (g_session)
        return g_session;

    // AUTOMATIC_PROXY is "whatever this machine is configured to do", WPAD
    // included; it is Windows 8.1 and later, and the fallback is the static
    // configuration.
    g_session = WinHttpOpen(L"DIL/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
    if (!g_session)
        g_session = WinHttpOpen(L"DIL/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS,
                                WINHTTP_FLAG_ASYNC);
    return g_session;
}

//-----------------------------------------------------------------------------
// One asynchronous call at a time
//-----------------------------------------------------------------------------
//
// Every WinHTTP call this file makes is started and then waited for, so only
// one is ever outstanding on a request handle and one event is enough. The
// second event is the handle closing, which is how a cancel from another
// thread gets noticed even if the pending call never completes.

struct Op
{
    HANDLE done   = nullptr;   // auto-reset: one completion
    HANDLE closed = nullptr;   // manual-reset: the handle is going away

    DWORD error  = 0;          // the WinHTTP error of the last completion
    DWORD bytes  = 0;          // READ_COMPLETE / WRITE_COMPLETE
    DWORD secure = 0;          // what SECURE_FAILURE said, if it did

    // Set under the core's abort lock by the cancel, read by the worker: the
    // request handle has already been closed and must not be touched again.
    volatile LONG aborted = 0;

    // The TLS check, made from the SENDING_REQUEST callback: the handshake is
    // done there and not one byte of the request -- headers included, and so
    // any Authorization or Cookie -- has been written. A request that fails it
    // is closed from the callback. `cancel` is the claim on the handle, shared
    // with a cancel from the frame thread so that only one of them closes it.
    const Request* tls_req     = nullptr;
    Response*      tls_out     = nullptr;
    struct Cancel* cancel      = nullptr;
    bool           tls_checked = false;
    bool           tls_bad     = false;
    std::string    tls_why;

    Op()
    {
        done   = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        closed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }
    ~Op()
    {
        if (done)
            CloseHandle(done);
        if (closed)
            CloseHandle(closed);
    }

    bool usable() const { return done && closed; }

    Op(const Op&)            = delete;
    Op& operator=(const Op&) = delete;
};

bool check_tls(HINTERNET request, const Request& r, Response& out, std::string& why);
void close_claimed(struct Cancel* c, bool aborting);

void CALLBACK status_callback(HINTERNET handle, DWORD_PTR context, DWORD status, LPVOID info, DWORD len)
{
    Op* op = (Op*)context;
    if (!op)
        return;

    switch (status)
    {
    case WINHTTP_CALLBACK_STATUS_SENDING_REQUEST:
        // After the handshake, before the headers: the one moment a pin or a
        // CA of the request's own can refuse a server that has been told
        // nothing yet.
        if (op->tls_req && !op->tls_checked)
        {
            op->tls_checked = true;
            std::string why;
            if (!check_tls(handle, *op->tls_req, *op->tls_out, why))
            {
                op->tls_bad = true;
                op->tls_why = why;
                close_claimed(op->cancel, false);   // the send comes back cancelled
            }
        }
        break;

    case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
    case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
        op->error = 0;
        SetEvent(op->done);
        break;

    case WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE:
        op->error = 0;
        op->bytes = info ? *(DWORD*)info : 0;
        SetEvent(op->done);
        break;

    case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
        op->error = 0;
        op->bytes = len;   // how many bytes landed in the buffer; 0 is the end
        SetEvent(op->done);
        break;

    case WINHTTP_CALLBACK_STATUS_SECURE_FAILURE:
        // Not a completion of its own -- REQUEST_ERROR follows -- but it is
        // where the reason is.
        op->secure = info ? *(DWORD*)info : 0;
        break;

    case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
    {
        WINHTTP_ASYNC_RESULT* r = (WINHTTP_ASYNC_RESULT*)info;
        op->error               = r ? r->dwError : (DWORD)ERROR_WINHTTP_INTERNAL_ERROR;
        SetEvent(op->done);
        break;
    }

    case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
        SetEvent(op->closed);
        break;

    default:
        break;
    }
}

// Waits for the call that was just started. False when it failed or the handle
// was closed under it; op.error says which.
bool await(Op& op)
{
    HANDLE      waits[2] = { op.done, op.closed };
    const DWORD which    = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
    if (which == WAIT_OBJECT_0)
        return op.error == 0;

    // The handle closed with the call still outstanding: a cancel, and
    // whatever the call would have said no longer matters.
    op.error = ERROR_WINHTTP_OPERATION_CANCELLED;
    return false;
}

// What a WinHTTP call that returned FALSE before starting anything left
// behind. There will be no callback, so this is the whole story.
bool started(BOOL ok, Op& op)
{
    if (ok)
        return true;
    op.error = GetLastError();
    return false;
}

//-----------------------------------------------------------------------------
// Stopping one from another thread
//-----------------------------------------------------------------------------
//
// The core calls abort() from the frame thread while it holds the registration
// lock, so the request handle is alive for as long as the call takes. Closing
// it is what WinHTTP documents for cancelling an asynchronous request: the
// outstanding call comes back as ERROR_WINHTTP_OPERATION_CANCELLED and
// HANDLE_CLOSING follows.

struct Cancel
{
    HINTERNET request = nullptr;
    Op*       op      = nullptr;
};

// Closes the request handle if nobody has yet: a cancel on the frame thread
// and a failed TLS check in the status callback may both want to, and the
// exchange lets exactly one of them. After it the worker must not close it a
// second time (Abortable::taken()).
void close_claimed(Cancel* c, bool aborting)
{
    if (!c)
        return;
    HINTERNET const h = (HINTERNET)InterlockedExchangePointer((PVOID volatile*)&c->request, nullptr);
    if (!h)
        return;
    if (aborting)
        InterlockedExchange(&c->op->aborted, 1);
    WinHttpCloseHandle(h);
}

void abort_request(void* target)
{
    close_claimed((Cancel*)target, true);
}

// Puts the registration up for as long as there is something to abort, and --
// which is the part that matters -- takes it down before the handle goes away.
struct Abortable
{
    Transfer* t = nullptr;
    Cancel    c;

    Abortable(Transfer& tr, HINTERNET request, Op& op)
        : t(&tr)
    {
        c.request = request;
        c.op      = &op;
        if (t->abortable)
            t->abortable(t->ctx, &c, &abort_request);
    }

    ~Abortable() { release(); }

    // Takes the registration down. The core does this under the same lock it
    // calls an abort under, so when it returns no abort is running and none
    // can start.
    void release()
    {
        if (released)
            return;
        released = true;
        if (t->abortable)
            t->abortable(t->ctx, nullptr, nullptr);
    }

    // Whether the cancel got there first -- which is only a question worth
    // asking once the registration is down.
    bool taken() const { return c.request == nullptr; }

    bool released = false;

    Abortable(const Abortable&)            = delete;
    Abortable& operator=(const Abortable&) = delete;
};

//-----------------------------------------------------------------------------
// TLS
//-----------------------------------------------------------------------------

bool sha256(const void* data, size_t n, std::string& out)
{
    HCRYPTPROV prov = 0;
    if (!CryptAcquireContextW(&prov, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT))
        return false;

    HCRYPTHASH hash = 0;
    bool       ok   = false;
    if (CryptCreateHash(prov, CALG_SHA_256, 0, 0, &hash))
    {
        if (CryptHashData(hash, (const BYTE*)data, (DWORD)n, 0))
        {
            BYTE  digest[32];
            DWORD len = sizeof(digest);
            if (CryptGetHashParam(hash, HP_HASHVAL, digest, &len, 0))
            {
                out.assign((const char*)digest, len);
                ok = true;
            }
        }
        CryptDestroyHash(hash);
    }
    CryptReleaseContext(prov, 0);
    return ok;
}

// "sha256/<base64 of the leaf's public key>" and "cert-sha256/<the whole
// certificate>" -- the same two spellings the Android backend produces, and
// from the same bytes: an X.509 SubjectPublicKeyInfo is what Java's
// getPublicKey().getEncoded() gives back.
bool peer_pins(PCCERT_CONTEXT cert, std::string& spki, std::string& whole)
{
    if (!cert)
        return false;

    std::string digest;
    if (sha256(cert->pbCertEncoded, cert->cbCertEncoded, digest))
        whole = "cert-sha256/" + base64_encode(digest);

    BYTE* encoded = nullptr;
    DWORD size    = 0;
    if (CryptEncodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO,
                            &cert->pCertInfo->SubjectPublicKeyInfo, CRYPT_ENCODE_ALLOC_FLAG,
                            nullptr, &encoded, &size) &&
        encoded)
    {
        if (sha256(encoded, size, digest))
            spki = "sha256/" + base64_encode(digest);
        LocalFree(encoded);
    }

    return !spki.empty() || !whole.empty();
}

// Every certificate in a PEM, into a store of its own. Split here rather than
// left to CryptStringToBinaryA, which decodes one block and does not say how
// much of the text it used -- so a PEM with a chain in it would lose all but
// the first.
HCERTSTORE store_from_pem(const std::string& pem)
{
    HCERTSTORE store = CertOpenStore(CERT_STORE_PROV_MEMORY, X509_ASN_ENCODING, 0,
                                     CERT_STORE_CREATE_NEW_FLAG, nullptr);
    if (!store)
        return nullptr;

    size_t at    = 0;
    int    added = 0;
    for (;;)
    {
        const size_t begin = pem.find("-----BEGIN", at);
        if (begin == std::string::npos)
            break;
        const size_t end = pem.find("-----END", begin);
        if (end == std::string::npos)
            break;
        size_t stop = pem.find('\n', end);
        stop        = (stop == std::string::npos) ? pem.size() : stop + 1;

        const std::string one = pem.substr(begin, stop - begin);
        at                    = stop;

        DWORD size = 0;
        if (!CryptStringToBinaryA(one.data(), (DWORD)one.size(), CRYPT_STRING_BASE64HEADER,
                                  nullptr, &size, nullptr, nullptr) ||
            size == 0)
            continue;

        std::vector<BYTE> der((size_t)size);
        if (!CryptStringToBinaryA(one.data(), (DWORD)one.size(), CRYPT_STRING_BASE64HEADER,
                                  der.data(), &size, nullptr, nullptr))
            continue;

        if (CertAddEncodedCertificateToStore(store, X509_ASN_ENCODING, der.data(), size,
                                             CERT_STORE_ADD_ALWAYS, nullptr))
            ++added;
    }

    if (added == 0)
    {
        CertCloseStore(store, 0);
        return nullptr;
    }
    return store;
}

// Does this certificate chain to one of the certificates in `trusted`, and to
// nothing else? WinHTTP has already checked the host name and the dates; what
// is left is the issuer, which is the whole point of a custom CA.
//
// `engine` null is the machine's own: it builds the path it likes best, which can
// end at a root of the system's -- a site served with a cross-signed chain has
// one through each, and the shorter one wins. The caller's first try is an engine
// whose only roots are the supplied ones, which finds the path through them.
bool chain_ends_in(HCERTCHAINENGINE engine, PCCERT_CONTEXT leaf, HCERTSTORE trusted, std::string& why)
{
    CERT_CHAIN_PARA para;
    memset(&para, 0, sizeof(para));
    para.cbSize = sizeof(para);

    PCCERT_CHAIN_CONTEXT chain = nullptr;
    if (!CertGetCertificateChain(engine, leaf, nullptr, trusted, &para,
                                 CERT_CHAIN_DISABLE_AUTH_ROOT_AUTO_UPDATE, nullptr, &chain) ||
        !chain)
    {
        why = "the certificate chain could not be built";
        return false;
    }

    bool ok = false;
    do
    {
        // An untrusted root is expected -- the CA is the request's, not the
        // machine's -- and is the only complaint that may be waved through.
        const DWORD status = chain->TrustStatus.dwErrorStatus & ~(DWORD)CERT_TRUST_IS_UNTRUSTED_ROOT;
        if (status != 0)
        {
            char buf[64];
            snprintf(buf, sizeof(buf), "0x%08lx", (unsigned long)status);
            why = std::string("the certificate chain is not good (") + buf + ")";
            break;
        }
        if (chain->cChain == 0 || chain->rgpChain[0]->cElement == 0)
        {
            why = "the certificate chain came back empty";
            break;
        }

        const CERT_SIMPLE_CHAIN* simple = chain->rgpChain[0];
        PCCERT_CONTEXT const     top    = simple->rgpElement[simple->cElement - 1]->pCertContext;

        // The last certificate has to be one of the ones that were handed in;
        // otherwise the chain merely passed through them.
        PCCERT_CONTEXT const found =
            CertFindCertificateInStore(trusted, X509_ASN_ENCODING, 0, CERT_FIND_EXISTING, top, nullptr);
        if (!found)
        {
            why = "the certificate does not chain to the CA this request trusts";
            break;
        }
        CertFreeCertificateContext(found);
        ok = true;
    } while (false);

    CertFreeCertificateChain(chain);
    return ok;
}

bool chains_to(PCCERT_CONTEXT leaf, HCERTSTORE trusted, std::string& why)
{
    // First through an engine that trusts only the supplied certificates, so the path it
    // builds is one that ends in them whenever one exists. Without it the machine's own
    // roots took the shorter way round and a valid chain was refused (a Let's Encrypt
    // chain cross-signed from ISRG Root X2, to a request trusting that root).
    CERT_CHAIN_ENGINE_CONFIG cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.cbSize         = sizeof(cfg);
    cfg.hExclusiveRoot = trusted;
    HCERTCHAINENGINE engine = nullptr;
    if (CertCreateCertificateChainEngine(&cfg, &engine) && engine)
    {
        std::string unused;
        const bool  ok = chain_ends_in(engine, leaf, trusted, unused);
        CertFreeCertificateChainEngine(engine);
        if (ok)
            return true;
    }
    // ...then as before, for a store the exclusive engine does not take as roots (certificates that
    // are not self-signed).
    return chain_ends_in(nullptr, leaf, trusted, why);
}

// Everything TLS this request asked for, at the one moment it can be asked:
// the handshake is done and not a byte of the body has moved.
bool check_tls(HINTERNET request, const Request& r, Response& out, std::string& why)
{
    const bool wants = !r.tls.pins.empty() || r.tls.report_peer_pin || !r.tls.ca_pem.empty();
    if (!wants)
        return true;

    PCCERT_CONTEXT cert = nullptr;
    DWORD          size = sizeof(cert);
    if (!WinHttpQueryOption(request, WINHTTP_OPTION_SERVER_CERT_CONTEXT, &cert, &size) || !cert)
    {
        why = "the server's certificate could not be read";
        return r.tls.pins.empty() && r.tls.ca_pem.empty();   // only asked to report: let it be
    }

    bool ok = true;

    if (!r.tls.ca_pem.empty())
    {
        HCERTSTORE trusted = store_from_pem(r.tls.ca_pem);
        if (!trusted)
        {
            why = "no certificate could be read out of tls.ca_pem";
            ok  = false;
        }
        else
        {
            ok = chains_to(cert, trusted, why);
            CertCloseStore(trusted, 0);
        }
    }

    if (ok && (!r.tls.pins.empty() || r.tls.report_peer_pin))
    {
        std::string spki, whole;
        if (!peer_pins(cert, spki, whole))
        {
            why = "the server's public key could not be hashed";
            ok  = r.tls.pins.empty();
        }
        else
        {
            out.peer_pin  = spki.empty() ? whole : spki;
            out.peer_cert = whole;
            if (!r.tls.pins.empty())
            {
                ok = false;
                for (const std::string& want : r.tls.pins)
                    if (want == spki || want == whole)
                    {
                        ok = true;
                        break;
                    }
                if (!ok)
                    why = "the server's certificate does not match any pin (it is " + out.peer_pin +
                          ")";
            }
        }
    }

    CertFreeCertificateContext(cert);
    return ok;
}

//-----------------------------------------------------------------------------
// Headers
//-----------------------------------------------------------------------------

std::wstring request_headers(const Request& r, bool chunked)
{
    std::string text;
    for (const Headers::Entry& h : r.headers)
    {
        text += h.name;
        text += ": ";
        text += h.value;
        text += "\r\n";
    }
    if (chunked && !r.headers.has("Transfer-Encoding"))
        text += "Transfer-Encoding: chunked\r\n";
    return widen(text);
}

// WINHTTP_QUERY_RAW_HEADERS_CRLF, taken apart: the status line, then one
// header a line, with a continuation line belonging to the header above it.
void parse_headers(const std::wstring& raw, Headers& out)
{
    size_t at    = 0;
    bool   first = true;

    // Gathered locally so a folded continuation extends exactly the entry
    // above it: set() on the Headers would collapse every entry of that name
    // (two Set-Cookie then a folded line would lose the first).
    std::vector<Headers::Entry> list;

    while (at < raw.size())
    {
        size_t end = raw.find(L"\r\n", at);
        if (end == std::wstring::npos)
            end = raw.size();
        const std::wstring line = raw.substr(at, end - at);
        at                      = end + 2;

        if (line.empty())
            continue;
        if (first)
        {
            first = false;   // HTTP/1.1 200 OK
            continue;
        }

        if (line[0] == L' ' || line[0] == L'\t')
        {
            // A folded value: the rest of the header above.
            const size_t start = line.find_first_not_of(L" \t");
            if (!list.empty() && start != std::wstring::npos)
            {
                const std::string more = narrow(line.c_str() + start, line.size() - start);
                std::string&      v    = list.back().value;
                v = v.empty() ? more : v + " " + more;
            }
            continue;
        }

        const size_t colon = line.find(L':');
        if (colon == std::wstring::npos)
            continue;

        size_t vs = colon + 1;
        while (vs < line.size() && (line[vs] == L' ' || line[vs] == L'\t'))
            ++vs;
        list.push_back(Headers::Entry{ narrow(line.c_str(), colon),
                                       narrow(line.c_str() + vs, line.size() - vs) });
    }

    for (Headers::Entry& e : list)
        out.add(e.name, e.value);
}

// A header WinHTTP holds, as a string; empty when it has none.
std::wstring query_header(HINTERNET request, DWORD what)
{
    DWORD size = 0;
    WinHttpQueryHeaders(request, what, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER,
                        &size, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0)
        return std::wstring();

    std::wstring text(size / sizeof(wchar_t) + 1, L'\0');
    if (!WinHttpQueryHeaders(request, what, WINHTTP_HEADER_NAME_BY_INDEX, &text[0], &size,
                             WINHTTP_NO_HEADER_INDEX))
        return std::wstring();
    text.resize(size / sizeof(wchar_t));
    return text;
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

    HINTERNET const sess = session(r.proxy);
    if (!sess)
    {
        fail(out, Error::Internal, message_for(GetLastError(), "WinHTTP would not start"));
        return;
    }

    Op op;
    if (!op.usable())
    {
        fail(out, Error::Internal, "no event objects for the request");
        return;
    }

    HINTERNET const conn =
        WinHttpConnect(sess, widen(url.host).c_str(), (INTERNET_PORT)url.effective_port(), 0);
    if (!conn)
    {
        fail(out, classify(GetLastError()), message_for(GetLastError(), "connecting"));
        return;
    }

    std::string target = url.path.empty() ? "/" : url.path;
    if (!url.query.empty())
    {
        target += "?";
        target += url.query;
    }

    // Whether there is a body, and whether its length is known: the same rule
    // as the Android backend's, so a POST with an empty body still says so.
    const bool has_body = t.length != 0 || r.method == Method::Post || r.method == Method::Put ||
                          r.method == Method::Patch;
    const bool chunked = has_body && (t.length < 0 || t.length > (int64_t)0xfffffff0);

    // The target goes out as written: the core already escaped what has to be
    // (escape_wire(): a space, UTF-8), and WinHTTP's own escaping of what is
    // left (" < > \ ^ ` { | }) made the request line differ from the URL the
    // Digest answer hashes as its uri= -- and from what curl and Android
    // send (review 2026-11-21b B2).
    const DWORD open_flags = (url.secure() ? WINHTTP_FLAG_SECURE : 0) | WINHTTP_FLAG_ESCAPE_DISABLE |
                             WINHTTP_FLAG_ESCAPE_DISABLE_QUERY;
    HINTERNET request = WinHttpOpenRequest(conn, widen(method_name(r.method)).c_str(),
                                           widen(target).c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, open_flags);
    if (!request)
    {
        const DWORD e = GetLastError();
        WinHttpCloseHandle(conn);
        fail(out, classify(e), message_for(e, "opening the request"));
        return;
    }

    WinHttpSetStatusCallback(request, &status_callback,
                             WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS |
                                 WINHTTP_CALLBACK_FLAG_SECURE_FAILURE |
                                 WINHTTP_CALLBACK_FLAG_HANDLES |
                                 WINHTTP_CALLBACK_FLAG_SEND_REQUEST,
                             0);

    DWORD_PTR const context = (DWORD_PTR)&op;
    WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, (LPVOID)&context, sizeof(context));

    // The core follows redirects and keeps the cookies, so WinHTTP does
    // neither. Decompression it does do, because HttpURLConnection does.
    DWORD feature = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
    WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &feature, sizeof(feature));
    DWORD decompress = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(request, WINHTTP_OPTION_DECOMPRESSION, &decompress, sizeof(decompress));

    // WinHTTP counts 0 as "no limit", which is what the Request means by it.
    // The four are per operation: resolving, connecting, one write and one
    // read. The fifth, below, is the one that covers waiting for a status line
    // -- a server that accepts the connection and then says nothing is not
    // caught by any of the four, because nothing is being read yet.
    const int connect_ms = r.connect_timeout_ms < 0 ? 0 : r.connect_timeout_ms;
    const int read_ms    = r.read_timeout_ms < 0 ? 0 : r.read_timeout_ms;
    WinHttpSetTimeouts(request, connect_ms, connect_ms, read_ms, read_ms);
    if (read_ms > 0)
    {
        DWORD answer_ms = (DWORD)read_ms;
        WinHttpSetOption(request, WINHTTP_OPTION_RECEIVE_RESPONSE_TIMEOUT, &answer_ms,
                         sizeof(answer_ms));
    }

    // The proxy is the session's, not the request's -- see session() -- so
    // there is nothing to set here.

    // A CA of the request's own: WinHTTP is told not to mind an issuer it does
    // not know, and the chain is checked here instead, against that CA alone.
    if (!r.tls.ca_pem.empty() || !r.tls.verify)
    {
        DWORD relax = SECURITY_FLAG_IGNORE_UNKNOWN_CA;
        // Verification off: nothing about the certificate is held against
        // it, and the pins check_tls() applies are all that is left.
        if (!r.tls.verify)
            relax |= SECURITY_FLAG_IGNORE_CERT_CN_INVALID | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID |
                     SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
        WinHttpSetOption(request, WINHTTP_OPTION_SECURITY_FLAGS, &relax, sizeof(relax));
    }

    // Only now, with everything set, is the handle handed to the core: a
    // cancel closes it, and nothing here may touch it after that.
    Abortable abortable(t, request, op);

    // The TLS check runs in the callback, before the headers go out.
    op.cancel  = &abortable.c;
    op.tls_req = &r;
    op.tls_out = &out;

    // From here every exit goes through one place, and the order in it is the
    // point. The registration comes down first, so no cancel can be closing
    // the handle while this does; then whichever of the two closes it, the
    // callback is still installed, so HANDLE_CLOSING is coming and `op` --
    // which lives on this stack -- has to still be here when it arrives.
    auto finish = [&]() {
        abortable.release();
        if (!abortable.taken())
            WinHttpCloseHandle(request);
        WaitForSingleObject(op.closed, 5000);
        WinHttpCloseHandle(conn);
    };

    // Headers out, and the handshake with them.
    const std::wstring headers = request_headers(r, chunked);
    const DWORD        total   = chunked ? WINHTTP_IGNORE_REQUEST_TOTAL_LENGTH
                                         : (has_body ? (DWORD)(t.length < 0 ? 0 : t.length) : 0);

    // A proxy that says 407 is answered here, by WinHTTP itself once it has
    // credentials -- the request's, or the signed-in user's when it asked for
    // those -- and the whole request goes again, body and all, on the same
    // handle. WinHTTP carries NTLM's and Negotiate's extra round inside one
    // send, or asks for the request again (ERROR_WINHTTP_RESEND_REQUEST) when there
    // is a body. Five tries, then the 407 is the answer.
    const bool proxy_creds = !r.proxy_user.empty() || r.proxy_system_credentials;
    if (r.proxy_system_credentials)
    {
        DWORD policy = WINHTTP_AUTOLOGON_SECURITY_LEVEL_LOW;
        WinHttpSetOption(request, WINHTTP_OPTION_AUTOLOGON_POLICY, &policy, sizeof(policy));
    }
    for (int proxy_round = 0;; ++proxy_round)
    {
        // Each round may ride a new TLS connection -- WinHTTP reconnects as it
        // pleases while answering a proxy -- so the pins and a request-own CA
        // are checked per round, not once per request. Re-checking an
        // unchanged connection reads the same certificate again, nothing more.
        op.tls_checked = false;

        if (!started(WinHttpSendRequest(request, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS
                                                                 : headers.c_str(),
                                        headers.empty() ? 0 : (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0,
                                        total, context),
                     op) ||
            !await(op))
        {
            if (op.tls_bad)
            {
                // Refused in the callback, before a header was written.
                fail(out, Error::Tls, op.tls_why);
                finish();
                return;
            }
            const Error e = classify(op.error);
            std::string why = message_for(op.error, "sending the request");
            if (e == Error::Tls && op.secure)
                why = "the secure connection failed: " + secure_text(op.secure);
            fail(out, e, why);
            finish();
            return;
        }

        // Normally checked already, in the callback; this is the backstop for a
        // WinHTTP that did not say SENDING_REQUEST.
        if (!op.tls_checked)
        {
            op.tls_checked = true;
            std::string why;
            if (!check_tls(request, r, out, why))
            {
                fail(out, Error::Tls, why);
                finish();
                return;
            }
        }

        if (has_body)
        {
            std::string block;
            block.resize((size_t)kChunk);
            int64_t sent = 0;

            for (;;)
            {
                if (t.cancelled && t.cancelled(t.ctx))
                {
                    fail(out, Error::Cancelled, "cancelled");
                    finish();
                    return;
                }

                const size_t n = t.pull ? t.pull(t.ctx, (uint8_t*)&block[0], (size_t)kChunk) : 0;
                if (n == 0 && t.cancelled && t.cancelled(t.ctx))
                {
                    // Broken off (a body that could not be read): no last
                    // chunk, which would make it look whole.
                    fail(out, Error::Cancelled, "cancelled");
                    finish();
                    return;
                }

                // Chunked framing, which WinHTTP does not do for us: the size in
                // hex, the bytes, and a zero-length chunk to end it.
                std::string frame;
                const char* data = block.data();
                DWORD       len  = (DWORD)n;
                if (chunked)
                {
                    char head[32];
                    snprintf(head, sizeof(head), "%zx\r\n", n);
                    frame = head;
                    frame.append(block.data(), n);
                    frame += "\r\n";   // for n == 0 this is the terminating chunk
                    data = frame.data();
                    len  = (DWORD)frame.size();
                }
                else if (n == 0)
                {
                    break;
                }

                if (!started(WinHttpWriteData(request, data, len, nullptr), op) || !await(op))
                {
                    fail(out, classify(op.error), message_for(op.error, "sending the body"));
                    finish();
                    return;
                }

                if (n == 0)
                    break;   // the chunked terminator has gone out

                sent += (int64_t)n;
                if (t.sent)
                    t.sent(t.ctx, sent, t.length);
            }
        }

        if (!started(WinHttpReceiveResponse(request, nullptr), op) || !await(op))
        {
            // In the middle of answering a proxy with NTLM or Negotiate,
            // WinHTTP needs the request sent again -- body included -- for
            // the next leg of the handshake. That is its way of asking.
            if (op.error == ERROR_WINHTTP_RESEND_REQUEST && proxy_creds && proxy_round < 5 &&
                (!has_body || (t.rewind && t.rewind(t.ctx))))
            {
                if (t.sent)
                    t.sent(t.ctx, 0, t.length);
                continue;
            }
            const Error e   = classify(op.error);
            std::string why = message_for(op.error, "waiting for the answer");
            if (e == Error::Tls && op.secure)
                why = "the secure connection failed: " + secure_text(op.secure);
            fail(out, e, why);
            finish();
            return;
        }

        {
            DWORD code = 0, size = sizeof(code);
            if (WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX))
                out.status = (int)code;
        }
        if (out.status <= 0)
        {
            fail(out, Error::Io, "no status line came back");
            finish();
            return;
        }

        if (out.status == 407 && proxy_creds && proxy_round < 5)
        {
            DWORD supported = 0, first = 0, asked_by = 0;
            DWORD scheme    = 0;
            if (WinHttpQueryAuthSchemes(request, &supported, &first, &asked_by) &&
                asked_by == WINHTTP_AUTH_TARGET_PROXY)
            {
                // Strongest first. The signed-in user can only be offered to
                // the two schemes that take a Windows logon.
                const bool named = !r.proxy_user.empty();
                if (supported & WINHTTP_AUTH_SCHEME_NEGOTIATE)
                    scheme = WINHTTP_AUTH_SCHEME_NEGOTIATE;
                else if (supported & WINHTTP_AUTH_SCHEME_NTLM)
                    scheme = WINHTTP_AUTH_SCHEME_NTLM;
                else if (named && (supported & WINHTTP_AUTH_SCHEME_DIGEST))
                    scheme = WINHTTP_AUTH_SCHEME_DIGEST;
                else if (named && (supported & WINHTTP_AUTH_SCHEME_BASIC))
                    scheme = WINHTTP_AUTH_SCHEME_BASIC;
            }
            // The body goes again from its start, which a drained BodySource
            // cannot do: then the 407 stands.
            const bool again = scheme && (!has_body || (t.rewind && t.rewind(t.ctx)));
            if (again)
            {
                const std::wstring user = widen(r.proxy_user);
                const std::wstring pass = widen(r.proxy_password);
                const BOOL set = r.proxy_user.empty()
                                     ? WinHttpSetCredentials(request, WINHTTP_AUTH_TARGET_PROXY, scheme,
                                                             nullptr, nullptr, nullptr)
                                     : WinHttpSetCredentials(request, WINHTTP_AUTH_TARGET_PROXY, scheme,
                                                             user.c_str(), pass.c_str(), nullptr);
                if (set)
                {
                    out.status = 0;
                    out.headers.clear();
                    if (t.sent)
                        t.sent(t.ctx, 0, t.length);
                    continue;
                }
            }
        }
        break;
    }

    {
        const std::wstring text = query_header(request, WINHTTP_QUERY_STATUS_TEXT);
        out.status_text         = narrow(text.c_str(), text.size());
    }
    {
        const std::wstring raw = query_header(request, WINHTTP_QUERY_RAW_HEADERS_CRLF);
        parse_headers(raw, out.headers);
    }

    // Where it came from. WinHTTP does not rewrite it -- redirects are off --
    // so this is where it was sent, which is what the core wants to resolve a
    // Location against.
    out.url = url.str();

    const int64_t total_in = content_length(out.headers);
    if (t.answering)
        t.answering(t.ctx);
    if (t.received)
        t.received(t.ctx, 0, total_in);

    if (r.method != Method::Head)
    {
        std::string block;
        block.resize((size_t)kChunk);
        int64_t got = 0;

        for (;;)
        {
            if (t.cancelled && t.cancelled(t.ctx))
                break;   // the core knows why; it fills in the error

            if (!started(WinHttpReadData(request, &block[0], kChunk, nullptr), op) || !await(op))
            {
                // The status line arrived and the body did not finish: the
                // status is true and worth keeping, what came of the body is a
                // fragment, so it goes.
                out.error   = classify(op.error);
                out.message = message_for(op.error, "reading the answer");
                out.body.clear();
                break;
            }

            const DWORD n = op.bytes;
            if (n == 0)
                break;   // the end

            got += (int64_t)n;
            if (t.push && !t.push(t.ctx, (const uint8_t*)block.data(), (size_t)n))
                break;   // the core is done with this transfer; it says why
            if (t.received)
                t.received(t.ctx, got, total_in);
        }
    }

    finish();
}

//-----------------------------------------------------------------------------
// What the WinHTTP WebSocket shares (dil_net_win32_detail.h)
//-----------------------------------------------------------------------------

namespace win32 {

HINTERNET session(const std::string& proxy) { return backend::session(proxy); }

bool check_tls(HINTERNET request, const Request& r, Response& out, std::string& why)
{
    return backend::check_tls(request, r, out, why);
}

Error        classify(DWORD code) { return backend::classify(code); }
std::string  message_for(DWORD code, const char* doing) { return backend::message_for(code, doing); }
std::string  secure_text(DWORD flags) { return backend::secure_text(flags); }
std::wstring widen(const std::string& s) { return backend::widen(s); }
std::string  narrow(const wchar_t* s, size_t len) { return backend::narrow(s, len); }
void         parse_headers(const std::wstring& raw, Headers& out) { backend::parse_headers(raw, out); }
std::wstring query_header(HINTERNET request, DWORD what) { return backend::query_header(request, what); }

} // namespace win32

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

// Nothing to install: WinHTTP answers a proxy itself (see perform()).
void enable_proxy_auth() {}

} // namespace net
} // namespace dil
