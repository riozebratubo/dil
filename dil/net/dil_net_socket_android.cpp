// dil::net on Android, below HttpURLConnection: java.net.Socket and SSLSocket,
// over plain JNI -- the connector under DIL's own HTTP/1.1 client (for a
// request that must answer a proxy with more than Basic) and under the
// WebSocket client.
//
// No .java: Socket, SSLSocketFactory, SSLSocket, HostnameVerifier and
// ProxySelector are all in every process. What TLS trusts is what the request
// said -- the system's store, a CA of its own (dil_net_android.cpp's factory),
// or nothing when verification is off (DilTrustAll, in DIL's embedded dex) --
// and the name is checked with the platform's own HostnameVerifier. A pin is
// compared the moment the handshake is over, which on a socket we drive
// ourselves is before a single byte of the request has been written.
//
// A stream is read and written on the worker that owns it; close() may come
// from the frame thread (a cancel) and is Socket.close(), which Java documents
// as the way to break another thread out of a blocking read.
//
// Its own translation unit: enable_proxy_auth() is what links it for requests,
// and the WebSocket client names it directly.

#include "dil/net/dil_net_android_jni.h"
#include "dil/net/dil_net_proxy.h"
#include "dil/net/dil_net_socket_android.h"

#include "dil/support/dil_android.h"

#include <jni.h>
#include <string.h>

#include <atomic>
#include <memory>
#include <mutex>

namespace dil {
namespace net {
namespace backend {
namespace sockets {

namespace {

//-----------------------------------------------------------------------------
// The classes, once
//-----------------------------------------------------------------------------

struct J
{
    bool ready = false;

    jclass    socket_cls  = nullptr;
    jmethodID socket_ctor = nullptr;
    jmethodID connect     = nullptr;   // connect(SocketAddress, int)
    jmethodID so_timeout  = nullptr;
    jmethodID no_delay    = nullptr;
    jmethodID get_in      = nullptr;
    jmethodID get_out     = nullptr;
    jmethodID close       = nullptr;

    jclass    isa_cls   = nullptr;
    jmethodID isa_ctor  = nullptr;
    jmethodID isa_host  = nullptr;   // getHostString()
    jmethodID isa_port  = nullptr;

    jmethodID in_read   = nullptr;   // read(byte[], int, int)
    jmethodID out_write = nullptr;   // write(byte[], int, int)
    jmethodID out_flush = nullptr;

    jclass    sslf_cls     = nullptr;   // javax.net.ssl.SSLSocketFactory
    jmethodID sslf_default = nullptr;   // static getDefault()
    jmethodID sslf_create  = nullptr;   // createSocket(Socket, String, int, boolean)
    jclass    ssl_cls      = nullptr;   // javax.net.ssl.SSLSocket
    jmethodID handshake    = nullptr;
    jmethodID session      = nullptr;
    jclass    sess_cls     = nullptr;
    jmethodID peer_certs   = nullptr;
    jclass    https_cls    = nullptr;
    jmethodID default_hv   = nullptr;   // static HttpsURLConnection.getDefaultHostnameVerifier()
    jclass    hv_cls       = nullptr;
    jmethodID hv_verify    = nullptr;

    jclass    selector_cls = nullptr;   // java.net.ProxySelector
    jmethodID selector_def = nullptr;
    jmethodID select       = nullptr;
    jclass    uri_cls      = nullptr;
    jmethodID uri_ctor     = nullptr;
    jclass    list_cls     = nullptr;
    jmethodID list_size    = nullptr;
    jmethodID list_get     = nullptr;
    jclass    proxy_cls    = nullptr;
    jmethodID proxy_type   = nullptr;
    jmethodID proxy_addr   = nullptr;
    jclass    enum_cls     = nullptr;
    jmethodID enum_name    = nullptr;
};

J          g_j;
std::mutex g_j_lock;

jclass global_class(JNIEnv* env, const char* name)
{
    jclass local = env->FindClass(name);
    if (!local)
    {
        env->ExceptionClear();
        return nullptr;
    }
    jclass g = (jclass)env->NewGlobalRef(local);
    env->DeleteLocalRef(local);
    return g;
}

bool load(JNIEnv* env, std::string& why)
{
    std::lock_guard<std::mutex> lock(g_j_lock);
    if (g_j.ready)
        return true;
    if (!jni::load(env, why))
        return false;

    J j;
    j.socket_cls = global_class(env, "java/net/Socket");
    j.isa_cls    = global_class(env, "java/net/InetSocketAddress");
    jclass in    = global_class(env, "java/io/InputStream");
    jclass out   = global_class(env, "java/io/OutputStream");
    if (!j.socket_cls || !j.isa_cls || !in || !out)
    {
        why = "java.net.Socket is not reachable from this process";
        return false;
    }
    j.socket_ctor = env->GetMethodID(j.socket_cls, "<init>", "()V");
    j.connect     = env->GetMethodID(j.socket_cls, "connect", "(Ljava/net/SocketAddress;I)V");
    j.so_timeout  = env->GetMethodID(j.socket_cls, "setSoTimeout", "(I)V");
    j.no_delay    = env->GetMethodID(j.socket_cls, "setTcpNoDelay", "(Z)V");
    j.get_in      = env->GetMethodID(j.socket_cls, "getInputStream", "()Ljava/io/InputStream;");
    j.get_out     = env->GetMethodID(j.socket_cls, "getOutputStream", "()Ljava/io/OutputStream;");
    j.close       = env->GetMethodID(j.socket_cls, "close", "()V");
    j.isa_ctor    = env->GetMethodID(j.isa_cls, "<init>", "(Ljava/lang/String;I)V");
    j.isa_host    = env->GetMethodID(j.isa_cls, "getHostString", "()Ljava/lang/String;");
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        j.isa_host = env->GetMethodID(j.isa_cls, "getHostName", "()Ljava/lang/String;");
    }
    j.isa_port  = env->GetMethodID(j.isa_cls, "getPort", "()I");
    j.in_read   = env->GetMethodID(in, "read", "([BII)I");
    j.out_write = env->GetMethodID(out, "write", "([BII)V");
    j.out_flush = env->GetMethodID(out, "flush", "()V");

    j.sslf_cls     = global_class(env, "javax/net/ssl/SSLSocketFactory");
    j.ssl_cls      = global_class(env, "javax/net/ssl/SSLSocket");
    j.sess_cls     = global_class(env, "javax/net/ssl/SSLSession");
    j.https_cls    = global_class(env, "javax/net/ssl/HttpsURLConnection");
    j.hv_cls       = global_class(env, "javax/net/ssl/HostnameVerifier");
    if (j.sslf_cls)
    {
        j.sslf_default = env->GetStaticMethodID(j.sslf_cls, "getDefault", "()Ljavax/net/SocketFactory;");
        j.sslf_create  = env->GetMethodID(j.sslf_cls, "createSocket",
                                          "(Ljava/net/Socket;Ljava/lang/String;IZ)Ljava/net/Socket;");
    }
    if (j.ssl_cls)
    {
        j.handshake = env->GetMethodID(j.ssl_cls, "startHandshake", "()V");
        j.session   = env->GetMethodID(j.ssl_cls, "getSession", "()Ljavax/net/ssl/SSLSession;");
    }
    if (j.sess_cls)
        j.peer_certs = env->GetMethodID(j.sess_cls, "getPeerCertificates", "()[Ljava/security/cert/Certificate;");
    if (j.https_cls)
        j.default_hv = env->GetStaticMethodID(j.https_cls, "getDefaultHostnameVerifier",
                                              "()Ljavax/net/ssl/HostnameVerifier;");
    if (j.hv_cls)
        j.hv_verify = env->GetMethodID(j.hv_cls, "verify", "(Ljava/lang/String;Ljavax/net/ssl/SSLSession;)Z");

    j.selector_cls = global_class(env, "java/net/ProxySelector");
    j.uri_cls      = global_class(env, "java/net/URI");
    j.list_cls     = global_class(env, "java/util/List");
    j.proxy_cls    = global_class(env, "java/net/Proxy");
    j.enum_cls     = global_class(env, "java/lang/Enum");
    if (j.selector_cls)
    {
        j.selector_def = env->GetStaticMethodID(j.selector_cls, "getDefault", "()Ljava/net/ProxySelector;");
        j.select       = env->GetMethodID(j.selector_cls, "select", "(Ljava/net/URI;)Ljava/util/List;");
    }
    if (j.uri_cls)
        j.uri_ctor = env->GetMethodID(j.uri_cls, "<init>", "(Ljava/lang/String;)V");
    if (j.list_cls)
    {
        j.list_size = env->GetMethodID(j.list_cls, "size", "()I");
        j.list_get  = env->GetMethodID(j.list_cls, "get", "(I)Ljava/lang/Object;");
    }
    if (j.proxy_cls)
    {
        j.proxy_type = env->GetMethodID(j.proxy_cls, "type", "()Ljava/net/Proxy$Type;");
        j.proxy_addr = env->GetMethodID(j.proxy_cls, "address", "()Ljava/net/SocketAddress;");
    }
    if (j.enum_cls)
        j.enum_name = env->GetMethodID(j.enum_cls, "name", "()Ljava/lang/String;");
    if (env->ExceptionCheck())
        env->ExceptionClear();

    env->DeleteLocalRef(in);
    env->DeleteLocalRef(out);
    if (!j.socket_ctor || !j.connect || !j.in_read || !j.out_write)
    {
        why = "java.net.Socket is not the one this was written against";
        return false;
    }
    j.ready = true;
    g_j     = j;
    return true;
}

std::string from_java(JNIEnv* env, jstring s)
{
    if (!s)
        return std::string();
    return android::utf8_string(env, s);   // real UTF-8, not modified
}

//-----------------------------------------------------------------------------
// A stream
//-----------------------------------------------------------------------------

constexpr jsize kBlock = 16 * 1024;

class JStream : public detail::h1::Stream
{
public:
    // Takes a local reference to a connected socket (plain or TLS).
    JStream(JNIEnv* env, jobject socket)
    {
        sock_ = env->NewGlobalRef(socket);
        jobject in  = env->CallObjectMethod(socket, g_j.get_in);
        jobject out = env->CallObjectMethod(socket, g_j.get_out);
        if (env->ExceptionCheck())
            env->ExceptionClear();
        in_  = in ? env->NewGlobalRef(in) : nullptr;
        out_ = out ? env->NewGlobalRef(out) : nullptr;
        if (in)
            env->DeleteLocalRef(in);
        if (out)
            env->DeleteLocalRef(out);
        // One byte[] for reading and another for writing: a WebSocket's reader
        // thread sits in read() while its writer thread sends, and a shared
        // array let the write's bytes land in (or be overwritten by) the read
        // that was filling it.
        jbyteArray b = env->NewByteArray(kBlock);
        buf_         = b ? (jbyteArray)env->NewGlobalRef(b) : nullptr;
        if (b)
            env->DeleteLocalRef(b);
        jbyteArray w = env->NewByteArray(kBlock);
        wbuf_        = w ? (jbyteArray)env->NewGlobalRef(w) : nullptr;
        if (w)
            env->DeleteLocalRef(w);
    }

    ~JStream() override
    {
        JNIEnv* env = dil::android::jni_thread();
        if (!env)
            return;
        close();
        for (jobject* r : { &in_, &out_, (jobject*)&buf_, (jobject*)&wbuf_ })
            if (*r)
            {
                env->DeleteGlobalRef(*r);
                *r = nullptr;
            }
        std::lock_guard<std::mutex> lock(close_lock_);
        if (sock_)
        {
            env->DeleteGlobalRef(sock_);
            sock_ = nullptr;
        }
    }

    bool ok() const { return in_ && out_ && buf_ && wbuf_; }
    jobject socket() const { return sock_; }

    // The socket is someone else's now (an SSLSocket wrapped around it closes
    // it when it closes): this stream lets go without closing it.
    void release()
    {
        JNIEnv* env = dil::android::jni_thread();
        std::lock_guard<std::mutex> lock(close_lock_);
        released_ = true;
        (void)env;
    }

    long read(uint8_t* buf, size_t n) override
    {
        JNIEnv* env = dil::android::jni_thread();
        if (!env || !ok())
            return fail_io("no JVM");
        const jint want = (jint)(n < (size_t)kBlock ? n : (size_t)kBlock);
        const jint got  = env->CallIntMethod(in_, g_j.in_read, buf_, (jint)0, want);
        Error       kind;
        std::string message;
        if (jni::exception(env, kind, message))
        {
            err = closed_ ? Error::Cancelled : kind;
            why = closed_ ? "closed" : message;
            return -1;
        }
        if (got < 0)
            return 0;
        env->GetByteArrayRegion(buf_, 0, got, (jbyte*)buf);
        return got;
    }

    bool write(const uint8_t* data, size_t n) override
    {
        JNIEnv* env = dil::android::jni_thread();
        if (!env || !ok())
            return fail_io("no JVM") >= 0;
        size_t at = 0;
        while (at < n)
        {
            const jint k = (jint)(n - at < (size_t)kBlock ? n - at : (size_t)kBlock);
            env->SetByteArrayRegion(wbuf_, 0, k, (const jbyte*)data + at);
            env->CallVoidMethod(out_, g_j.out_write, wbuf_, (jint)0, k);
            Error       kind;
            std::string message;
            if (jni::exception(env, kind, message))
            {
                err = closed_ ? Error::Cancelled : kind;
                why = closed_ ? "closed" : message;
                return false;
            }
            at += (size_t)k;
        }
        env->CallVoidMethod(out_, g_j.out_flush);
        if (env->ExceptionCheck())
            env->ExceptionClear();
        return true;
    }

    void close() override
    {
        JNIEnv* env = dil::android::jni_thread();
        std::lock_guard<std::mutex> lock(close_lock_);
        if (!env || !sock_ || closed_ || released_)
            return;
        closed_ = true;
        env->CallVoidMethod(sock_, g_j.close);
        if (env->ExceptionCheck())
            env->ExceptionClear();
    }

private:
    jobject           sock_ = nullptr;
    jobject           in_   = nullptr;
    jobject           out_  = nullptr;
    jbyteArray        buf_  = nullptr;   // read()'s
    jbyteArray        wbuf_ = nullptr;   // write()'s
    std::mutex        close_lock_;
    std::atomic<bool> closed_{ false };
    bool              released_ = false;

    long fail_io(const char* w)
    {
        err = Error::Internal;
        why = w;
        return -1;
    }
};

//-----------------------------------------------------------------------------
// The connector
//-----------------------------------------------------------------------------

class Connector : public detail::h1::Connector
{
public:
    detail::h1::Stream* connect(const std::string& host, int port, int connect_ms, int read_ms, Error& err,
                                std::string& why) override
    {
        JNIEnv* env = dil::android::jni_thread();
        if (!env || !load(env, why))
        {
            err = Error::Internal;
            if (why.empty())
                why = "no JVM";
            return nullptr;
        }
        jobject     s = env->NewObject(g_j.socket_cls, g_j.socket_ctor);
        jstring     h = android::java_string(env, host);   // an IDN host: real UTF-8, not modified
        jobject     a = env->NewObject(g_j.isa_cls, g_j.isa_ctor, h, (jint)port);
        env->DeleteLocalRef(h);
        std::string message;
        if (jni::exception(env, err, message) || !s || !a)
        {
            why = message.empty() ? "no socket" : message;
            if (s)
                env->DeleteLocalRef(s);
            if (a)
                env->DeleteLocalRef(a);
            return nullptr;
        }
        env->CallVoidMethod(s, g_j.connect, a, (jint)(connect_ms > 0 ? connect_ms : 0));
        env->DeleteLocalRef(a);
        if (jni::exception(env, err, message))
        {
            why = message;
            env->DeleteLocalRef(s);
            return nullptr;
        }
        env->CallVoidMethod(s, g_j.so_timeout, (jint)(read_ms > 0 ? read_ms : 0));
        if (g_j.no_delay)
            env->CallVoidMethod(s, g_j.no_delay, JNI_TRUE);
        if (env->ExceptionCheck())
            env->ExceptionClear();

        JStream* out = new JStream(env, s);
        env->DeleteLocalRef(s);
        if (!out->ok())
        {
            delete out;
            err = Error::Io;
            why = "the socket's streams could not be opened";
            return nullptr;
        }
        return out;
    }

    detail::h1::Stream* secure(detail::h1::Stream* plain_in, const std::string& host, int port, const Tls& tls,
                               int read_timeout_ms, Response& out, Error& err, std::string& why) override
    {
        // The plain socket's SO_TIMEOUT (set in connect()) carries over to the
        // SSLSocket wrapped around it, so the read timeout needs nothing here.
        (void)read_timeout_ms;
        std::unique_ptr<JStream> plain((JStream*)plain_in);
        JNIEnv*                  env = dil::android::jni_thread();
        if (!env || !g_j.sslf_cls || !g_j.sslf_create || !g_j.handshake)
        {
            err = Error::Unsupported;
            why = "this platform offers no TLS sockets";
            return nullptr;
        }

        // What to trust: the request's CA, nothing (verification off), or
        // the system's.
        jobject     factory = nullptr;
        std::string message;
        if (!tls.ca_pem.empty())
        {
            factory = jni::ca_factory(env, tls.ca_pem, message);
            if (!factory)
            {
                err = Error::Tls;
                why = "the custom CA could not be used: " + message;
                return nullptr;
            }
        }
        else if (!tls.verify)
        {
            jclass    trust = dil::android::dex_class(env, "dil.DilTrustAll");
            jmethodID make  = trust ? env->GetStaticMethodID(trust, "socketFactory",
                                                             "()Ljavax/net/ssl/SSLSocketFactory;")
                                    : nullptr;
            if (env->ExceptionCheck())
                env->ExceptionClear();
            factory = make ? env->CallStaticObjectMethod(trust, make) : nullptr;
            if (env->ExceptionCheck())
                env->ExceptionClear();
            if (!factory)
            {
                err = Error::Unsupported;
                why = "turning certificate verification off needs DIL's embedded dex, which this build "
                      "does not carry";
                return nullptr;
            }
        }
        else
        {
            factory = env->CallStaticObjectMethod(g_j.sslf_cls, g_j.sslf_default);
            if (jni::exception(env, err, message) || !factory)
            {
                err = Error::Tls;
                why = message.empty() ? "no TLS socket factory" : message;
                return nullptr;
            }
        }

        jstring h   = android::java_string(env, host);
        jobject ssl = env->CallObjectMethod(factory, g_j.sslf_create, plain->socket(), h, (jint)port, JNI_TRUE);
        env->DeleteLocalRef(h);
        env->DeleteLocalRef(factory);
        if (jni::exception(env, err, message) || !ssl)
        {
            err = Error::Tls;
            why = message.empty() ? "TLS could not be started" : message;
            return nullptr;
        }
        // The TLS socket owns the plain one now, and closes it.
        plain->release();

        env->CallVoidMethod(ssl, g_j.handshake);
        if (jni::exception(env, err, message))
        {
            if (err != Error::Timeout)
                err = Error::Tls;
            why = message;
            JStream dead(env, ssl);   // closes it
            env->DeleteLocalRef(ssl);
            return nullptr;
        }

        std::unique_ptr<JStream> secured(new JStream(env, ssl));
        jobject                  session = env->CallObjectMethod(ssl, g_j.session);
        env->DeleteLocalRef(ssl);
        if (env->ExceptionCheck())
            env->ExceptionClear();

        // The name, as HttpsURLConnection would have checked it. No verifier
        // reachable is a failed check, never a pass: an SSLSocket on its own
        // checks no name at all, so this is the only name check there is.
        if (tls.verify)
        {
            const bool have_hv = session && g_j.https_cls && g_j.default_hv && g_j.hv_verify;
            jobject    hv = have_hv ? env->CallStaticObjectMethod(g_j.https_cls, g_j.default_hv) : nullptr;
            if (env->ExceptionCheck())
                env->ExceptionClear();
            jboolean good = JNI_FALSE;
            if (hv)
            {
                jstring hn = android::java_string(env, host);
                good       = env->CallBooleanMethod(hv, g_j.hv_verify, hn, session);
                if (env->ExceptionCheck())
                {
                    env->ExceptionClear();
                    good = JNI_FALSE;
                }
                env->DeleteLocalRef(hn);
                env->DeleteLocalRef(hv);
            }
            if (!good)
            {
                if (session)
                    env->DeleteLocalRef(session);
                err = Error::Tls;
                why = hv ? "the server's certificate is not for " + host
                         : "the platform offers no hostname verifier to check " + host + " with";
                return nullptr;
            }
        }

        // The pins, before a byte of anything is written. A certificate that
        // cannot be read fails a pinned connection rather than waving it on.
        if (!tls.pins.empty() || tls.report_peer_pin)
        {
            std::string spki, whole;
            bool        got = false;
            if (session && g_j.peer_certs)
            {
                jobjectArray certs = (jobjectArray)env->CallObjectMethod(session, g_j.peer_certs);
                if (env->ExceptionCheck())
                    env->ExceptionClear();
                if (certs && env->GetArrayLength(certs) > 0)
                {
                    jobject leaf = env->GetObjectArrayElement(certs, 0);
                    got          = leaf && jni::leaf_pins(env, leaf, spki, whole);
                    if (leaf)
                        env->DeleteLocalRef(leaf);
                }
                if (certs)
                    env->DeleteLocalRef(certs);
            }
            if (got)
            {
                out.peer_pin  = spki.empty() ? whole : spki;
                out.peer_cert = whole;
            }
            if (!tls.pins.empty())
            {
                bool match = false;
                for (const std::string& p : tls.pins)
                    match = match || (got && (p == spki || p == whole));
                if (!match)
                {
                    if (session)
                        env->DeleteLocalRef(session);
                    err = Error::Tls;
                    why = got ? "the server's certificate does not match any pin (it is " + out.peer_pin + ")"
                              : "the server's certificate could not be read to check its pin";
                    return nullptr;
                }
            }
        }
        if (session)
            env->DeleteLocalRef(session);
        return secured.release();
    }
};

Connector g_connector;

//-----------------------------------------------------------------------------
// The system's proxy, when a request names none
//-----------------------------------------------------------------------------

bool system_proxy_for(JNIEnv* env, const std::string& url, detail::h1::Proxy& out)
{
    if (!g_j.selector_cls || !g_j.selector_def || !g_j.uri_ctor || !g_j.list_get)
        return false;
    jobject sel = env->CallStaticObjectMethod(g_j.selector_cls, g_j.selector_def);
    jstring u   = android::java_string(env, url);
    jobject uri = env->NewObject(g_j.uri_cls, g_j.uri_ctor, u);
    env->DeleteLocalRef(u);
    if (env->ExceptionCheck() || !sel || !uri)
    {
        env->ExceptionClear();
        return false;
    }
    jobject list = env->CallObjectMethod(sel, g_j.select, uri);
    env->DeleteLocalRef(sel);
    env->DeleteLocalRef(uri);
    if (env->ExceptionCheck() || !list)
    {
        env->ExceptionClear();
        return false;
    }
    const jint n = env->CallIntMethod(list, g_j.list_size);
    bool       found = false;
    for (jint i = 0; i < n && !found; ++i)
    {
        jobject p    = env->CallObjectMethod(list, g_j.list_get, i);
        jobject type = p ? env->CallObjectMethod(p, g_j.proxy_type) : nullptr;
        jstring name = type ? (jstring)env->CallObjectMethod(type, g_j.enum_name) : nullptr;
        if (from_java(env, name) == "HTTP")
        {
            jobject addr = env->CallObjectMethod(p, g_j.proxy_addr);
            if (addr && env->IsInstanceOf(addr, g_j.isa_cls))
            {
                jstring host = (jstring)env->CallObjectMethod(addr, g_j.isa_host);
                out.host     = from_java(env, host);
                out.port     = env->CallIntMethod(addr, g_j.isa_port);
                found        = !out.host.empty() && out.port > 0;
                if (host)
                    env->DeleteLocalRef(host);
            }
            if (addr)
                env->DeleteLocalRef(addr);
        }
        for (jobject r : { (jobject)name, type, p })
            if (r)
                env->DeleteLocalRef(r);
        if (env->ExceptionCheck())
            env->ExceptionClear();
    }
    env->DeleteLocalRef(list);
    return found;
}

// The request path enable_proxy_auth() installs in dil_net_android.cpp.
bool proxy_path(const Request& r, Response& out, Transfer& t)
{
    JNIEnv*     env = dil::android::jni_thread();
    std::string why;
    if (!env || !load(env, why))
        return false;
    detail::h1::Proxy p;
    if (!r.proxy.empty())
    {
        if (!detail::h1::parse_proxy(r.proxy, p))
        {
            out.error   = Error::BadUrl;
            out.message = "not a proxy address: " + r.proxy;
            return true;
        }
    }
    else if (!system_proxy_for(env, r.url, p))
        return false;   // no proxy: the credentials have nobody to go to
    detail::h1::perform(r, out, t, g_connector, p);
    return true;
}

} // namespace

detail::h1::Connector& connector() { return g_connector; }

bool system_proxy(const std::string& url, detail::h1::Proxy& out)
{
    JNIEnv*     env = dil::android::jni_thread();
    std::string why;
    return env && load(env, why) && system_proxy_for(env, url, out);
}

} // namespace sockets
} // namespace backend

void enable_proxy_auth() { backend::jni::set_proxy_path(&backend::sockets::proxy_path); }

} // namespace net
} // namespace dil
