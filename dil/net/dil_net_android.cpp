// dil::net on Android: java.net.HttpURLConnection, over plain JNI.
//
// No .java, no classes.dex, no JDK to build with, and the manifest's
// android:hasCode="false" stays true -- the same trick dil/support already
// uses for the clipboard and the window insets, which is to call framework
// classes that are already in every process. All the app supplies is the
// INTERNET permission.
//
// What the platform gives us for free by being Java: TLS with the system trust
// store, the system proxy, HTTP/2 where the server offers it, connection reuse
// and IPv6. What it costs is a JNI call per step and a byte[] per block, which
// against a network round trip is nothing.
//
// This runs on a pool worker, never on the frame thread, so every call here
// may block. dil::android::jni_thread() attaches the worker to the VM the
// first time and arranges for it to detach when the thread ends.
//
// One hop only: dil_net.cpp follows redirects itself (see
// backend::perform()'s contract), so setInstanceFollowRedirects is off and a
// 3xx comes back as a 3xx.
//
// Three things here are stage 3's:
//
//   * the body moves in blocks both ways, through Transfer::pull and
//     Transfer::push, so a 10 MB download never exists in memory at once and
//     an upload may be larger than the heap;
//   * the connection is registered with the core as abortable, and a cancel
//     from the frame thread calls disconnect() on it, which is how a blocked
//     read is broken off rather than waited out;
//   * TLS. A custom CA is an SSLContext built out of framework classes
//     (CertificateFactory, KeyStore, TrustManagerFactory, SSLContext) and
//     handed to setSSLSocketFactory. A pin is checked inside the handshake
//     by DilPinning, a trust manager in DIL's embedded dex, so a refused
//     server is sent nothing, headers included; getServerCertificates() is
//     still read afterwards, for report_peer_pin and as a second look.

#include "dil/net/dil_net.h"
#include "dil/net/dil_net_android_jni.h"
#include "dil/runtime/dil_log.h"

#include "dil/support/dil_android.h"

#include <android/log.h>
#include <jni.h>
#include <sys/system_properties.h>

#include <string.h>

#include <mutex>

namespace dil {
namespace net {
namespace backend {

namespace {

//-----------------------------------------------------------------------------
// JNI odds and ends
//-----------------------------------------------------------------------------

jstring to_java(JNIEnv* env, const std::string& s)
{
    return android::java_string(env, s);   // real UTF-8, not modified
}

std::string from_java(JNIEnv* env, jstring s)
{
    return android::utf8_string(env, s);   // real UTF-8, not modified
}

// What a Java exception was, in two parts: the class name -- which is how the
// failure is classified, since java.net says what went wrong by which
// exception it throws -- and toString(), which is what a person reads.
struct Thrown
{
    std::string type;      // e.g. "java.net.SocketTimeoutException"
    std::string message;   // e.g. "java.net.SocketTimeoutException: timeout"

    bool none() const { return type.empty() && message.empty(); }
};

// Clears any pending exception and describes it. JNI forbids almost every
// other call while one is pending, so this has to happen before anything else.
bool take_exception(JNIEnv* env, Thrown& out)
{
    out = Thrown{};   // so that none() after a false return means what it says
    if (!env->ExceptionCheck())
        return false;

    jthrowable t = env->ExceptionOccurred();
    env->ExceptionClear();
    if (!t)
    {
        out.message = "a Java exception with nothing in it";
        return true;
    }

    if (jclass obj_cls = env->FindClass("java/lang/Object"))
    {
        if (jmethodID to_string = env->GetMethodID(obj_cls, "toString", "()Ljava/lang/String;"))
        {
            jstring s = (jstring)env->CallObjectMethod(t, to_string);
            if (env->ExceptionCheck())
                env->ExceptionClear();   // toString() itself threw; nothing to say
            else
            {
                out.message = from_java(env, s);
                if (s)
                    env->DeleteLocalRef(s);
            }
        }
        env->DeleteLocalRef(obj_cls);
    }

    if (jclass cls = env->GetObjectClass(t))
    {
        if (jclass class_cls = env->FindClass("java/lang/Class"))
        {
            if (jmethodID get_name = env->GetMethodID(class_cls, "getName", "()Ljava/lang/String;"))
            {
                jstring s = (jstring)env->CallObjectMethod(cls, get_name);
                if (env->ExceptionCheck())
                    env->ExceptionClear();
                else
                {
                    out.type = from_java(env, s);
                    if (s)
                        env->DeleteLocalRef(s);
                }
            }
            env->DeleteLocalRef(class_cls);
        }
        env->DeleteLocalRef(cls);
    }

    env->DeleteLocalRef(t);
    if (out.message.empty())
        out.message = out.type.empty() ? "a Java exception" : out.type;
    return true;
}

// Which java.net exception means what. The names are the classification: this
// is how the platform reports a failure, and mapping them here is what lets an
// app say "the host does not resolve" rather than print a stack trace.
Error classify(const Thrown& t)
{
    const char* n = t.type.c_str();
    auto        is = [n](const char* needle) { return strstr(n, needle) != nullptr; };

    if (is("UnknownHostException"))
        return Error::Resolve;
    if (is("SocketTimeoutException") || is("ConnectTimeoutException"))
        return Error::Timeout;
    if (is("ConnectException") || is("NoRouteToHostException") || is("PortUnreachableException"))
        return Error::Connect;
    if (is("SSL") || is("CertificateException") || is("CertPathValidatorException"))
        return Error::Tls;
    if (is("MalformedURLException") || is("URISyntaxException"))
        return Error::BadUrl;
    // Cleartext blocked by the network security config, an unknown scheme, or
    // -- the usual one -- no INTERNET permission in the manifest, which Android
    // reports as a SecurityException whose message says exactly that.
    if (is("UnknownServiceException") || is("SecurityException"))
        return Error::Unsupported;
    return Error::Io;
}

void fail(Response& out, Error e, const std::string& message)
{
    out.error   = e;
    out.message = message;
    out.status  = 0;
    out.status_text.clear();
    out.body.clear();
}

// Frees local references as they go out of scope. A worker's JNI frame is not
// the frame thread's, and a request that reads a hundred header fields would
// otherwise fill the local reference table.
struct Local
{
    JNIEnv* env = nullptr;
    jobject ref = nullptr;

    Local(JNIEnv* e, jobject r)
        : env(e)
        , ref(r)
    {
    }
    ~Local()
    {
        if (env && ref)
            env->DeleteLocalRef(ref);
    }
    Local(const Local&)            = delete;
    Local& operator=(const Local&) = delete;

    operator jobject() const { return ref; }
    explicit operator bool() const { return ref != nullptr; }
};

//-----------------------------------------------------------------------------
// The classes and methods, looked up once
//-----------------------------------------------------------------------------
//
// Global references, taken the first time a request is made and kept for the
// process: FindClass is not free, and a worker doing it per request would pay
// it per request. Filled under a lock, because two requests started in the same
// frame are two workers, and both would be here at once.
//
// The TLS and proxy halves are optional: a phone that cannot give us one of
// those classes can still make an ordinary request, and only the feature that
// needed it says it cannot.

struct Java
{
    bool ready = false;

    jclass url_cls  = nullptr;
    jclass conn_cls = nullptr;
    jclass in_cls   = nullptr;
    jclass out_cls  = nullptr;

    jmethodID url_ctor        = nullptr;   // URL(String)
    jmethodID url_open        = nullptr;   // openConnection()
    jmethodID url_open_proxy  = nullptr;   // openConnection(Proxy)
    jmethodID url_to_str      = nullptr;   // toString()

    jmethodID set_method        = nullptr;
    jmethodID set_connect_ms    = nullptr;
    jmethodID set_read_ms       = nullptr;
    jmethodID set_follow        = nullptr;
    jmethodID set_caches        = nullptr;
    jmethodID set_do_output     = nullptr;
    jmethodID set_property      = nullptr;
    jmethodID set_fixed_long    = nullptr;   // setFixedLengthStreamingMode(long)
    jmethodID set_fixed_length  = nullptr;   // setFixedLengthStreamingMode(int)
    jmethodID set_chunked       = nullptr;
    jmethodID connect           = nullptr;
    jmethodID get_code          = nullptr;
    jmethodID get_message       = nullptr;
    jmethodID get_header_key    = nullptr;
    jmethodID get_header_at     = nullptr;
    jmethodID get_input         = nullptr;
    jmethodID get_error         = nullptr;
    jmethodID get_output        = nullptr;
    jmethodID get_url           = nullptr;
    jmethodID disconnect        = nullptr;

    jmethodID in_read   = nullptr;   // InputStream.read(byte[])
    jmethodID in_close  = nullptr;
    jmethodID out_write = nullptr;   // OutputStream.write(byte[], int, int)
    jmethodID out_flush = nullptr;
    jmethodID out_close = nullptr;

    // TLS
    jclass    https_cls    = nullptr;
    jmethodID set_ssl      = nullptr;   // setSSLSocketFactory(SSLSocketFactory)
    jmethodID set_verifier = nullptr;   // setHostnameVerifier(HostnameVerifier)
    jmethodID server_certs = nullptr;   // getServerCertificates()
    jclass    cert_cls     = nullptr;   // java.security.cert.Certificate
    jmethodID cert_encoded = nullptr;
    jmethodID cert_pubkey  = nullptr;
    jclass    key_cls      = nullptr;   // java.security.Key
    jmethodID key_encoded  = nullptr;
    jclass    digest_cls   = nullptr;   // java.security.MessageDigest
    jmethodID digest_get   = nullptr;
    jmethodID digest_do    = nullptr;

    // A custom CA
    jclass    certfac_cls  = nullptr;
    jmethodID certfac_get  = nullptr;
    jmethodID certfac_make = nullptr;
    jmethodID certfac_all  = nullptr;   // generateCertificates(InputStream): every one in the PEM
    jclass    coll_cls     = nullptr;   // java.util.Collection
    jmethodID coll_array   = nullptr;   // toArray()
    jclass    bais_cls     = nullptr;
    jmethodID bais_ctor    = nullptr;
    jclass    keystore_cls = nullptr;
    jmethodID ks_get       = nullptr;
    jmethodID ks_default   = nullptr;
    jmethodID ks_load      = nullptr;
    jmethodID ks_set_cert  = nullptr;
    jclass    tmf_cls      = nullptr;
    jmethodID tmf_get      = nullptr;
    jmethodID tmf_default  = nullptr;
    jmethodID tmf_init     = nullptr;
    jmethodID tmf_managers = nullptr;
    jclass    sslctx_cls   = nullptr;
    jmethodID ssl_get      = nullptr;
    jmethodID ssl_init     = nullptr;
    jmethodID ssl_factory  = nullptr;

    // A proxy
    jclass    proxy_cls    = nullptr;
    jmethodID proxy_ctor   = nullptr;
    jclass    proxytype_cls = nullptr;
    jobject   proxytype_http = nullptr;
    jclass    isa_cls      = nullptr;
    jmethodID isa_ctor     = nullptr;
};

Java       g_java;
std::mutex g_java_lock;

// The request path for proxy credentials, when enable_proxy_auth() installed
// it (dil_net_socket_android.cpp). Null in an app that never answers a proxy,
// which then links none of it.
jni::ProxyPath g_proxy_path = nullptr;

jclass global_class(JNIEnv* env, const char* name)
{
    jclass local = env->FindClass(name);
    if (!local)
    {
        if (env->ExceptionCheck())
            env->ExceptionClear();
        return nullptr;
    }
    jclass global = (jclass)env->NewGlobalRef(local);
    env->DeleteLocalRef(local);
    return global;
}

// The optional halves: everything TLS control, and everything a proxy needs.
// A missing class here is not a failure to load -- it is a feature that will
// report that it is unavailable if someone asks for it.
void load_tls(JNIEnv* env, Java& j)
{
    j.https_cls = global_class(env, "javax/net/ssl/HttpsURLConnection");
    if (j.https_cls)
    {
        j.set_ssl      = env->GetMethodID(j.https_cls, "setSSLSocketFactory",
                                          "(Ljavax/net/ssl/SSLSocketFactory;)V");
        j.server_certs = env->GetMethodID(j.https_cls, "getServerCertificates",
                                          "()[Ljava/security/cert/Certificate;");
        j.set_verifier = env->GetMethodID(j.https_cls, "setHostnameVerifier",
                                          "(Ljavax/net/ssl/HostnameVerifier;)V");
        if (env->ExceptionCheck())
        {
            env->ExceptionClear();
            j.set_verifier = nullptr;
        }
    }
    j.cert_cls = global_class(env, "java/security/cert/Certificate");
    if (j.cert_cls)
    {
        j.cert_encoded = env->GetMethodID(j.cert_cls, "getEncoded", "()[B");
        j.cert_pubkey  = env->GetMethodID(j.cert_cls, "getPublicKey", "()Ljava/security/PublicKey;");
    }
    j.key_cls = global_class(env, "java/security/Key");
    if (j.key_cls)
        j.key_encoded = env->GetMethodID(j.key_cls, "getEncoded", "()[B");

    j.digest_cls = global_class(env, "java/security/MessageDigest");
    if (j.digest_cls)
    {
        j.digest_get = env->GetStaticMethodID(j.digest_cls, "getInstance",
                                              "(Ljava/lang/String;)Ljava/security/MessageDigest;");
        j.digest_do  = env->GetMethodID(j.digest_cls, "digest", "([B)[B");
    }

    j.certfac_cls = global_class(env, "java/security/cert/CertificateFactory");
    if (j.certfac_cls)
    {
        j.certfac_get  = env->GetStaticMethodID(
            j.certfac_cls, "getInstance", "(Ljava/lang/String;)Ljava/security/cert/CertificateFactory;");
        j.certfac_make = env->GetMethodID(j.certfac_cls, "generateCertificate",
                                          "(Ljava/io/InputStream;)Ljava/security/cert/Certificate;");
        j.certfac_all  = env->GetMethodID(j.certfac_cls, "generateCertificates",
                                          "(Ljava/io/InputStream;)Ljava/util/Collection;");
        if (env->ExceptionCheck())
        {
            env->ExceptionClear();
            j.certfac_all = nullptr;
        }
    }
    j.coll_cls = global_class(env, "java/util/Collection");
    if (j.coll_cls)
        j.coll_array = env->GetMethodID(j.coll_cls, "toArray", "()[Ljava/lang/Object;");
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        j.coll_array = nullptr;
    }
    j.bais_cls = global_class(env, "java/io/ByteArrayInputStream");
    if (j.bais_cls)
        j.bais_ctor = env->GetMethodID(j.bais_cls, "<init>", "([B)V");

    j.keystore_cls = global_class(env, "java/security/KeyStore");
    if (j.keystore_cls)
    {
        j.ks_get     = env->GetStaticMethodID(j.keystore_cls, "getInstance",
                                              "(Ljava/lang/String;)Ljava/security/KeyStore;");
        j.ks_default = env->GetStaticMethodID(j.keystore_cls, "getDefaultType",
                                              "()Ljava/lang/String;");
        j.ks_load    = env->GetMethodID(j.keystore_cls, "load", "(Ljava/io/InputStream;[C)V");
        j.ks_set_cert = env->GetMethodID(j.keystore_cls, "setCertificateEntry",
                                         "(Ljava/lang/String;Ljava/security/cert/Certificate;)V");
    }
    j.tmf_cls = global_class(env, "javax/net/ssl/TrustManagerFactory");
    if (j.tmf_cls)
    {
        j.tmf_get     = env->GetStaticMethodID(j.tmf_cls, "getInstance",
                                               "(Ljava/lang/String;)Ljavax/net/ssl/TrustManagerFactory;");
        j.tmf_default = env->GetStaticMethodID(j.tmf_cls, "getDefaultAlgorithm",
                                               "()Ljava/lang/String;");
        j.tmf_init    = env->GetMethodID(j.tmf_cls, "init", "(Ljava/security/KeyStore;)V");
        j.tmf_managers = env->GetMethodID(j.tmf_cls, "getTrustManagers",
                                          "()[Ljavax/net/ssl/TrustManager;");
    }
    j.sslctx_cls = global_class(env, "javax/net/ssl/SSLContext");
    if (j.sslctx_cls)
    {
        j.ssl_get = env->GetStaticMethodID(j.sslctx_cls, "getInstance",
                                           "(Ljava/lang/String;)Ljavax/net/ssl/SSLContext;");
        j.ssl_init = env->GetMethodID(j.sslctx_cls, "init",
                                      "([Ljavax/net/ssl/KeyManager;[Ljavax/net/ssl/TrustManager;"
                                      "Ljava/security/SecureRandom;)V");
        j.ssl_factory = env->GetMethodID(j.sslctx_cls, "getSocketFactory",
                                         "()Ljavax/net/ssl/SSLSocketFactory;");
    }

    if (env->ExceptionCheck())
        env->ExceptionClear();
}

void load_proxy(JNIEnv* env, Java& j)
{
    j.proxy_cls = global_class(env, "java/net/Proxy");
    if (j.proxy_cls)
        j.proxy_ctor = env->GetMethodID(j.proxy_cls, "<init>",
                                        "(Ljava/net/Proxy$Type;Ljava/net/SocketAddress;)V");
    j.proxytype_cls = global_class(env, "java/net/Proxy$Type");
    if (j.proxytype_cls)
    {
        jfieldID http = env->GetStaticFieldID(j.proxytype_cls, "HTTP", "Ljava/net/Proxy$Type;");
        if (http)
        {
            jobject v = env->GetStaticObjectField(j.proxytype_cls, http);
            if (v)
            {
                j.proxytype_http = env->NewGlobalRef(v);
                env->DeleteLocalRef(v);
            }
        }
    }
    j.isa_cls = global_class(env, "java/net/InetSocketAddress");
    if (j.isa_cls)
        j.isa_ctor = env->GetMethodID(j.isa_cls, "<init>", "(Ljava/lang/String;I)V");

    if (env->ExceptionCheck())
        env->ExceptionClear();
}

bool load_java(JNIEnv* env, std::string& why)
{
    std::lock_guard<std::mutex> lock(g_java_lock);
    if (g_java.ready)
        return true;

    Java j;
    j.url_cls  = global_class(env, "java/net/URL");
    j.conn_cls = global_class(env, "java/net/HttpURLConnection");
    j.in_cls   = global_class(env, "java/io/InputStream");
    j.out_cls  = global_class(env, "java/io/OutputStream");
    if (!j.url_cls || !j.conn_cls || !j.in_cls || !j.out_cls)
    {
        why = "java.net is not reachable from this process";
        return false;
    }

    j.url_ctor       = env->GetMethodID(j.url_cls, "<init>", "(Ljava/lang/String;)V");
    j.url_open       = env->GetMethodID(j.url_cls, "openConnection", "()Ljava/net/URLConnection;");
    j.url_open_proxy = env->GetMethodID(j.url_cls, "openConnection",
                                        "(Ljava/net/Proxy;)Ljava/net/URLConnection;");
    j.url_to_str     = env->GetMethodID(j.url_cls, "toString", "()Ljava/lang/String;");

    j.set_method       = env->GetMethodID(j.conn_cls, "setRequestMethod", "(Ljava/lang/String;)V");
    j.set_connect_ms   = env->GetMethodID(j.conn_cls, "setConnectTimeout", "(I)V");
    j.set_read_ms      = env->GetMethodID(j.conn_cls, "setReadTimeout", "(I)V");
    j.set_follow       = env->GetMethodID(j.conn_cls, "setInstanceFollowRedirects", "(Z)V");
    j.set_caches       = env->GetMethodID(j.conn_cls, "setUseCaches", "(Z)V");
    j.set_do_output    = env->GetMethodID(j.conn_cls, "setDoOutput", "(Z)V");
    j.set_property     = env->GetMethodID(j.conn_cls, "setRequestProperty",
                                          "(Ljava/lang/String;Ljava/lang/String;)V");
    j.set_fixed_long   = env->GetMethodID(j.conn_cls, "setFixedLengthStreamingMode", "(J)V");
    if (env->ExceptionCheck())
        env->ExceptionClear();   // the long form is API 19+; the int form always is
    j.set_fixed_length = env->GetMethodID(j.conn_cls, "setFixedLengthStreamingMode", "(I)V");
    j.set_chunked      = env->GetMethodID(j.conn_cls, "setChunkedStreamingMode", "(I)V");
    j.connect          = env->GetMethodID(j.conn_cls, "connect", "()V");
    j.get_code         = env->GetMethodID(j.conn_cls, "getResponseCode", "()I");
    j.get_message      = env->GetMethodID(j.conn_cls, "getResponseMessage", "()Ljava/lang/String;");
    j.get_header_key   = env->GetMethodID(j.conn_cls, "getHeaderFieldKey", "(I)Ljava/lang/String;");
    j.get_header_at    = env->GetMethodID(j.conn_cls, "getHeaderField", "(I)Ljava/lang/String;");
    j.get_input        = env->GetMethodID(j.conn_cls, "getInputStream", "()Ljava/io/InputStream;");
    j.get_error        = env->GetMethodID(j.conn_cls, "getErrorStream", "()Ljava/io/InputStream;");
    j.get_output       = env->GetMethodID(j.conn_cls, "getOutputStream", "()Ljava/io/OutputStream;");
    j.get_url          = env->GetMethodID(j.conn_cls, "getURL", "()Ljava/net/URL;");
    j.disconnect       = env->GetMethodID(j.conn_cls, "disconnect", "()V");

    j.in_read   = env->GetMethodID(j.in_cls, "read", "([B)I");
    j.in_close  = env->GetMethodID(j.in_cls, "close", "()V");
    j.out_write = env->GetMethodID(j.out_cls, "write", "([BII)V");
    j.out_flush = env->GetMethodID(j.out_cls, "flush", "()V");
    j.out_close = env->GetMethodID(j.out_cls, "close", "()V");

    load_tls(env, j);
    load_proxy(env, j);

    if (env->ExceptionCheck())
        env->ExceptionClear();

    if (!j.url_ctor || !j.url_open || !j.set_method || !j.get_code || !j.in_read)
    {
        why = "java.net.HttpURLConnection is not the one this was written against";
        return false;
    }

    j.ready = true;
    g_java  = j;
    return true;
}

//-----------------------------------------------------------------------------
// Blocks
//-----------------------------------------------------------------------------

// 16 KB at a time: big enough that the JNI call is not the cost, small enough
// that a cancel is noticed within a few milliseconds of being asked for.
constexpr jsize kChunk = 16 * 1024;

std::string bytes_of(JNIEnv* env, jbyteArray a)
{
    if (!a)
        return std::string();
    const jsize n = env->GetArrayLength(a);
    std::string out;
    out.resize((size_t)n);
    if (n)
        env->GetByteArrayRegion(a, 0, n, (jbyte*)&out[0]);
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        return std::string();
    }
    return out;
}

//-----------------------------------------------------------------------------
// Cancellation
//-----------------------------------------------------------------------------
//
// The core calls this from the frame thread while it holds the registration
// lock, so the connection is guaranteed to be alive. disconnect() is what
// java.net documents for stopping a request from another thread: the socket
// closes and the worker's blocked read comes back with an IOException, which
// the core then calls what it is -- a cancel.

void abort_connection(void* target)
{
    JNIEnv* env = dil::android::jni_thread();
    if (!env || !target)
        return;
    env->CallVoidMethod((jobject)target, g_java.disconnect);
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

// Holds the global reference the abort needs, and takes the registration down
// before the reference goes away.
struct Abortable
{
    JNIEnv*   env = nullptr;
    Transfer* t   = nullptr;
    jobject   ref = nullptr;

    Abortable(JNIEnv* e, Transfer& tr, jobject conn)
        : env(e)
        , t(&tr)
    {
        if (!t->abortable)
            return;
        ref = env->NewGlobalRef(conn);
        if (ref)
            t->abortable(t->ctx, ref, &abort_connection);
    }

    ~Abortable()
    {
        if (!ref)
            return;
        t->abortable(t->ctx, nullptr, nullptr);   // no abort can be running after this
        env->DeleteGlobalRef(ref);
    }

    Abortable(const Abortable&)            = delete;
    Abortable& operator=(const Abortable&) = delete;
};

//-----------------------------------------------------------------------------
// TLS
//-----------------------------------------------------------------------------

// SHA-256 of some bytes, as Java does it -- there being no reason to carry a
// hash here when every process already has one.
bool sha256(JNIEnv* env, const std::string& in, std::string& out)
{
    if (!g_java.digest_cls || !g_java.digest_get || !g_java.digest_do)
        return false;

    Local name(env, to_java(env, "SHA-256"));
    Local md(env, env->CallStaticObjectMethod(g_java.digest_cls, g_java.digest_get,
                                              (jstring)name.ref));
    if (env->ExceptionCheck() || !md)
    {
        env->ExceptionClear();
        return false;
    }

    Local data(env, env->NewByteArray((jsize)in.size()));
    if (!data)
    {
        env->ExceptionClear();
        return false;
    }
    if (!in.empty())
        env->SetByteArrayRegion((jbyteArray)data.ref, 0, (jsize)in.size(), (const jbyte*)in.data());

    Local digest(env, env->CallObjectMethod(md, g_java.digest_do, (jbyteArray)data.ref));
    if (env->ExceptionCheck() || !digest)
    {
        env->ExceptionClear();
        return false;
    }
    out = bytes_of(env, (jbyteArray)digest.ref);
    return out.size() == 32;
}

// The two pins a server's leaf certificate has: of its public key, which
// survives the certificate being renewed, and of the certificate itself.
struct PeerPins
{
    std::string spki;   // "sha256/<base64>"
    std::string cert;   // "cert-sha256/<base64>"
    bool        got = false;
};

// Both pins of one certificate: of its public key and of the whole thing.
bool hash_leaf(JNIEnv* env, jobject leaf, PeerPins& out)
{
    std::string digest;
    if (g_java.cert_encoded)
    {
        Local der(env, env->CallObjectMethod(leaf, g_java.cert_encoded));
        if (env->ExceptionCheck())
            env->ExceptionClear();
        else if (der && sha256(env, bytes_of(env, (jbyteArray)der.ref), digest))
            out.cert = "cert-sha256/" + base64_encode(digest);
    }
    if (g_java.cert_pubkey && g_java.key_encoded)
    {
        Local key(env, env->CallObjectMethod(leaf, g_java.cert_pubkey));
        if (env->ExceptionCheck())
            env->ExceptionClear();
        else if (key)
        {
            Local spki(env, env->CallObjectMethod(key, g_java.key_encoded));
            if (env->ExceptionCheck())
                env->ExceptionClear();
            else if (spki && sha256(env, bytes_of(env, (jbyteArray)spki.ref), digest))
                out.spki = "sha256/" + base64_encode(digest);
        }
    }
    out.got = !out.spki.empty() || !out.cert.empty();
    return out.got;
}

bool peer_pins(JNIEnv* env, jobject conn, PeerPins& out, std::string& why)
{
    if (!g_java.https_cls || !g_java.server_certs || !g_java.cert_cls)
    {
        why = "this platform does not offer the server's certificate";
        return false;
    }
    if (!env->IsInstanceOf(conn, g_java.https_cls))
    {
        why = "not an https connection, so there is no certificate to pin";
        return false;
    }

    Local certs(env, env->CallObjectMethod(conn, g_java.server_certs));
    Thrown thrown;
    if (take_exception(env, thrown) || !certs)
    {
        why = thrown.none() ? "the server sent no certificate chain" : thrown.message;
        return false;
    }
    if (env->GetArrayLength((jobjectArray)certs.ref) == 0)
    {
        why = "the server's certificate chain is empty";
        return false;
    }

    Local leaf(env, env->GetObjectArrayElement((jobjectArray)certs.ref, 0));
    if (env->ExceptionCheck() || !leaf)
    {
        env->ExceptionClear();
        why = "the server's certificate could not be read";
        return false;
    }

    if (!hash_leaf(env, leaf, out))
        why = "the server's certificate could not be hashed";
    return out.got;
}

// An SSLSocketFactory that trusts one PEM certificate and nothing else, built
// entirely out of classes the framework already has.
jobject ca_socket_factory(JNIEnv* env, const std::string& pem, std::string& why)
{
    if (!g_java.certfac_cls || !g_java.bais_cls || !g_java.keystore_cls || !g_java.tmf_cls ||
        !g_java.sslctx_cls || !g_java.certfac_make || !g_java.ks_load || !g_java.ssl_init)
    {
        why = "this platform does not offer the pieces a custom CA needs";
        return nullptr;
    }

    Thrown thrown;

    Local x509(env, to_java(env, "X.509"));
    Local factory(env, env->CallStaticObjectMethod(g_java.certfac_cls, g_java.certfac_get,
                                                   (jstring)x509.ref));
    if (take_exception(env, thrown) || !factory)
    {
        why = thrown.none() ? "no X.509 certificate factory" : thrown.message;
        return nullptr;
    }

    Local raw(env, env->NewByteArray((jsize)pem.size()));
    if (!raw)
    {
        env->ExceptionClear();
        why = "out of memory reading the CA";
        return nullptr;
    }
    env->SetByteArrayRegion((jbyteArray)raw.ref, 0, (jsize)pem.size(), (const jbyte*)pem.data());

    // Every certificate in the PEM, as Windows, the curl backend and a pinned
    // request's DilPinning all trust (review 2026-11-04b: only the first was,
    // so a bundle of two CAs failed for the second's servers). One alone where
    // the platform has no generateCertificates().
    Local stream(env, env->NewObject(g_java.bais_cls, g_java.bais_ctor, (jbyteArray)raw.ref));
    Local certs(env, nullptr);
    Local cert(env, nullptr);
    if (g_java.certfac_all && g_java.coll_array)
    {
        Local all(env, env->CallObjectMethod(factory, g_java.certfac_all, stream.ref));
        if (!take_exception(env, thrown) && all)
            certs.ref = env->CallObjectMethod(all, g_java.coll_array);
        if (take_exception(env, thrown) || !certs || env->GetArrayLength((jobjectArray)certs.ref) == 0)
        {
            why = thrown.none() ? "the CA is not a certificate" : thrown.message;
            return nullptr;
        }
    }
    else
    {
        cert.ref = env->CallObjectMethod(factory, g_java.certfac_make, stream.ref);
        if (take_exception(env, thrown) || !cert)
        {
            why = thrown.none() ? "the CA is not a certificate" : thrown.message;
            return nullptr;
        }
    }

    Local ks_type(env, env->CallStaticObjectMethod(g_java.keystore_cls, g_java.ks_default));
    Local ks(env, env->CallStaticObjectMethod(g_java.keystore_cls, g_java.ks_get,
                                              (jstring)ks_type.ref));
    if (take_exception(env, thrown) || !ks)
    {
        why = thrown.none() ? "no key store" : thrown.message;
        return nullptr;
    }
    // An empty store. Both arguments are typed rather than a bare nullptr:
    // these go through varargs, where a null of no particular type is not the
    // same thing as a null jobject.
    env->CallVoidMethod(ks, g_java.ks_load, (jobject) nullptr, (jcharArray) nullptr);
    if (take_exception(env, thrown))
    {
        why = thrown.message;
        return nullptr;
    }
    const jsize count = certs ? env->GetArrayLength((jobjectArray)certs.ref) : 1;
    for (jsize i = 0; i < count; ++i)
    {
        Local one(env, certs ? env->GetObjectArrayElement((jobjectArray)certs.ref, i) : nullptr);
        Local alias(env, to_java(env, "dil-ca" + std::to_string((int)i)));
        env->CallVoidMethod(ks, g_java.ks_set_cert, (jstring)alias.ref, certs ? one.ref : cert.ref);
        if (take_exception(env, thrown))
        {
            why = thrown.message;
            return nullptr;
        }
    }

    Local algo(env, env->CallStaticObjectMethod(g_java.tmf_cls, g_java.tmf_default));
    Local tmf(env, env->CallStaticObjectMethod(g_java.tmf_cls, g_java.tmf_get, (jstring)algo.ref));
    if (take_exception(env, thrown) || !tmf)
    {
        why = thrown.none() ? "no trust manager factory" : thrown.message;
        return nullptr;
    }
    env->CallVoidMethod(tmf, g_java.tmf_init, ks.ref);
    if (take_exception(env, thrown))
    {
        why = thrown.message;
        return nullptr;
    }
    Local managers(env, env->CallObjectMethod(tmf, g_java.tmf_managers));
    if (take_exception(env, thrown) || !managers)
    {
        why = thrown.none() ? "the trust manager factory gave nothing back" : thrown.message;
        return nullptr;
    }

    Local tls(env, to_java(env, "TLS"));
    Local ctx(env, env->CallStaticObjectMethod(g_java.sslctx_cls, g_java.ssl_get, (jstring)tls.ref));
    if (take_exception(env, thrown) || !ctx)
    {
        why = thrown.none() ? "no TLS context" : thrown.message;
        return nullptr;
    }
    env->CallVoidMethod(ctx, g_java.ssl_init, (jobjectArray) nullptr,
                        (jobjectArray)managers.ref, (jobject) nullptr);
    if (take_exception(env, thrown))
    {
        why = thrown.message;
        return nullptr;
    }

    jobject sf = env->CallObjectMethod(ctx, g_java.ssl_factory);
    if (take_exception(env, thrown) || !sf)
    {
        why = thrown.none() ? "no socket factory" : thrown.message;
        return nullptr;
    }
    return sf;   // a local reference; the caller owns it
}

//-----------------------------------------------------------------------------
// A proxy
//-----------------------------------------------------------------------------

// "host:port", or "http://host:port". Empty host means the request said
// nothing and the system's own settings are used.
bool parse_proxy(const std::string& text, std::string& host, int& port)
{
    std::string rest = text;
    const size_t scheme = rest.find("://");
    if (scheme != std::string::npos)
        rest = rest.substr(scheme + 3);
    const size_t slash = rest.find('/');
    if (slash != std::string::npos)
        rest.resize(slash);
    const size_t colon = rest.rfind(':');
    if (colon == std::string::npos)
        return false;
    host = rest.substr(0, colon);
    port = 0;
    for (size_t i = colon + 1; i < rest.size(); ++i)
    {
        if (rest[i] < '0' || rest[i] > '9')
            return false;
        port = port * 10 + (rest[i] - '0');
    }
    return !host.empty() && port > 0 && port <= 65535;
}

} // namespace

//-----------------------------------------------------------------------------
// The backend
//-----------------------------------------------------------------------------

void perform(const Request& r, Response& out, Transfer& t)
{
    JNIEnv* env = dil::android::jni_thread();
    if (!env)
    {
        fail(out, Error::Internal, "no JVM: dil::android::attach() has not run, or the activity is gone");
        return;
    }

    std::string why;
    if (!load_java(env, why))
    {
        fail(out, Error::Internal, why);
        return;
    }

    // Credentials for a proxy: HttpURLConnection can answer a proxy only with
    // Basic, so the request goes over DIL's own HTTP/1.1 client instead --
    // installed by enable_proxy_auth(), which set_proxy_credentials() and
    // proxy_login() call. It declines (and the request comes back here) when
    // there is no proxy to answer.
    if (!r.proxy_user.empty())
    {
        if (g_proxy_path)
        {
            if (g_proxy_path(r, out, t))
                return;
        }
        else if (log_enabled())
            log("proxy credentials were given, but enable_proxy_auth() never ran: "
                "HttpURLConnection will not answer the proxy with them");
    }

    Thrown thrown;

    // new URL(<the request's url>)
    Local url_text(env, to_java(env, r.url));
    Local url(env, env->NewObject(g_java.url_cls, g_java.url_ctor, (jstring)url_text.ref));
    if (take_exception(env, thrown) || !url)
    {
        fail(out, thrown.none() ? Error::BadUrl : classify(thrown),
             thrown.none() ? ("not a URL: " + r.url) : thrown.message);
        return;
    }

    // url.openConnection(), which does not connect yet -- through a proxy if
    // the request named one, and otherwise however the system is set up.
    Local proxy(env, nullptr);
    if (!r.proxy.empty())
    {
        std::string host;
        int         port = 0;
        if (!parse_proxy(r.proxy, host, port))
        {
            fail(out, Error::BadUrl, "not a proxy address: " + r.proxy);
            return;
        }
        if (!g_java.proxy_cls || !g_java.isa_cls || !g_java.proxytype_http || !g_java.url_open_proxy)
        {
            fail(out, Error::Unsupported, "this platform does not offer a per-request proxy");
            return;
        }
        Local host_text(env, to_java(env, host));
        Local address(env, env->NewObject(g_java.isa_cls, g_java.isa_ctor, (jstring)host_text.ref,
                                          (jint)port));
        if (take_exception(env, thrown) || !address)
        {
            fail(out, Error::BadUrl, thrown.none() ? ("not a proxy address: " + r.proxy)
                                                   : thrown.message);
            return;
        }
        proxy.ref = env->NewObject(g_java.proxy_cls, g_java.proxy_ctor, g_java.proxytype_http,
                                   address.ref);
        if (take_exception(env, thrown) || !proxy)
        {
            fail(out, Error::Internal, thrown.none() ? "the proxy could not be made"
                                                     : thrown.message);
            return;
        }
    }

    Local conn(env, proxy ? env->CallObjectMethod(url, g_java.url_open_proxy, proxy.ref)
                          : env->CallObjectMethod(url, g_java.url_open));
    if (take_exception(env, thrown) || !conn)
    {
        fail(out, thrown.none() ? Error::Internal : classify(thrown),
             thrown.none() ? "openConnection() gave nothing back" : thrown.message);
        return;
    }
    if (!env->IsInstanceOf(conn, g_java.conn_cls))
    {
        fail(out, Error::BadUrl, "not an http or https URL: " + r.url);
        return;
    }

    // From here the connection exists, so a cancel from the frame thread has
    // something to close. It is taken down again when this goes out of scope,
    // before the connection does.
    Abortable abortable(env, t, conn.ref);

    // Pins, checked inside the handshake by DilPinning's trust manager, so a
    // server that does not match is refused before anything is written to it.
    // Checking after the handshake is not enough for a request with a body:
    // getOutputStream() sends the headers -- an Authorization among them --
    // as it opens the stream. The factory also carries the request's CA, or
    // no chain check at all when verification is off.
    const bool body_coming = t.length != 0 || r.method == Method::Post ||
                             r.method == Method::Put || r.method == Method::Patch;
    bool pinned_in_handshake = false;
    if (!r.tls.pins.empty() && g_java.https_cls && env->IsInstanceOf(conn, g_java.https_cls))
    {
        jclass const pin_cls = dil::android::dex_class(env, "dil.DilPinning");
        jmethodID const make =
            pin_cls ? env->GetStaticMethodID(pin_cls, "socketFactory",
                                             "([Ljava/lang/String;ZLjava/lang/String;)Ljavax/net/ssl/SSLSocketFactory;")
                    : nullptr;
        if (env->ExceptionCheck())
            env->ExceptionClear();
        if (make && g_java.set_ssl)
        {
            jclass const string_cls = env->FindClass("java/lang/String");
            Local pins(env, string_cls ? env->NewObjectArray((jsize)r.tls.pins.size(), string_cls, nullptr)
                                       : nullptr);
            if (string_cls)
                env->DeleteLocalRef(string_cls);
            if (take_exception(env, thrown) || !pins)
            {
                fail(out, Error::Internal, "no memory for the pins");
                return;
            }
            for (size_t i = 0; i < r.tls.pins.size(); ++i)
            {
                Local one(env, to_java(env, r.tls.pins[i]));
                env->SetObjectArrayElement((jobjectArray)pins.ref, (jsize)i, one.ref);
            }
            Local ca(env, to_java(env, r.tls.ca_pem));
            Local factory(env, env->CallStaticObjectMethod(pin_cls, make, pins.ref,
                                                           (jboolean)(r.tls.verify ? JNI_TRUE : JNI_FALSE),
                                                           ca.ref));
            if (take_exception(env, thrown) || !factory)
            {
                fail(out, Error::Tls, thrown.none() ? "the pinned TLS context could not be made"
                                                    : thrown.message);
                return;
            }
            env->CallVoidMethod(conn, g_java.set_ssl, factory.ref);
            if (take_exception(env, thrown))
            {
                fail(out, Error::Tls, thrown.message);
                return;
            }
            pinned_in_handshake = true;
        }
        else if (body_coming)
        {
            fail(out, Error::Unsupported,
                 "pinning a request that has a body needs DIL's embedded dex, which this build does "
                 "not carry: without it the request's headers would reach the server before its "
                 "certificate is checked");
            return;
        }
    }

    // A CA of the request's own, which replaces the system's trust store for
    // this connection. (A pinned request's factory already trusts it.)
    if (!r.tls.ca_pem.empty() && !pinned_in_handshake)
    {
        if (!g_java.https_cls || !g_java.set_ssl || !env->IsInstanceOf(conn, g_java.https_cls))
        {
            fail(out, Error::Tls, "a custom CA needs an https URL");
            return;
        }
        Local factory(env, ca_socket_factory(env, r.tls.ca_pem, why));
        if (!factory)
        {
            fail(out, Error::Tls, "the custom CA could not be used: " + why);
            return;
        }
        env->CallVoidMethod(conn, g_java.set_ssl, factory.ref);
        if (take_exception(env, thrown))
        {
            fail(out, Error::Tls, thrown.message);
            return;
        }
    }

    // Verification off (Tls::verify): a trust manager and a name check that
    // accept anything, out of DIL's embedded dex. The pins below are then the
    // only check, and they still run before anything is sent.
    if (!r.tls.verify && g_java.https_cls && env->IsInstanceOf(conn, g_java.https_cls))
    {
        jclass const trust = dil::android::dex_class(env, "dil.DilTrustAll");
        jmethodID const make_factory =
            trust ? env->GetStaticMethodID(trust, "socketFactory", "()Ljavax/net/ssl/SSLSocketFactory;") : nullptr;
        jmethodID const make_verifier =
            trust ? env->GetStaticMethodID(trust, "hostnameVerifier", "()Ljavax/net/ssl/HostnameVerifier;") : nullptr;
        if (env->ExceptionCheck())
            env->ExceptionClear();
        if (!trust || !make_factory || !make_verifier || !g_java.set_ssl || !g_java.set_verifier)
        {
            fail(out, Error::Unsupported,
                 "turning certificate verification off needs DIL's embedded dex, which this build does not carry");
            return;
        }
        if (r.tls.ca_pem.empty() && !pinned_in_handshake)
        {
            Local factory(env, env->CallStaticObjectMethod(trust, make_factory));
            if (take_exception(env, thrown) || !factory)
            {
                fail(out, Error::Tls, thrown.none() ? "no TLS context" : thrown.message);
                return;
            }
            env->CallVoidMethod(conn, g_java.set_ssl, factory.ref);
        }
        Local verifier(env, env->CallStaticObjectMethod(trust, make_verifier));
        if (!take_exception(env, thrown) && verifier)
            env->CallVoidMethod(conn, g_java.set_verifier, verifier.ref);
        if (take_exception(env, thrown))
        {
            fail(out, Error::Tls, thrown.message);
            return;
        }
    }

    // Everything that has to be said before the connection is made.
    //
    // setRequestMethod() is also where PATCH stops: java.net.HttpURLConnection
    // has a fixed list of methods and PATCH is not on it, so Android refuses
    // it with a ProtocolException. That is the platform's answer, so it is
    // reported as one rather than dressed up as a transport failure.
    {
        Local method(env, to_java(env, method_name(r.method)));
        env->CallVoidMethod(conn, g_java.set_method, (jstring)method.ref);
        if (take_exception(env, thrown))
        {
            fail(out, Error::Unsupported,
                 std::string(method_name(r.method)) + " is not a method java.net will send: " +
                     thrown.message);
            env->CallVoidMethod(conn, g_java.disconnect);
            if (env->ExceptionCheck())
                env->ExceptionClear();
            return;
        }
    }

    env->CallVoidMethod(conn, g_java.set_connect_ms, (jint)(r.connect_timeout_ms < 0 ? 0 : r.connect_timeout_ms));
    env->CallVoidMethod(conn, g_java.set_read_ms, (jint)(r.read_timeout_ms < 0 ? 0 : r.read_timeout_ms));
    env->CallVoidMethod(conn, g_java.set_follow, JNI_FALSE);   // dil_net.cpp follows
    env->CallVoidMethod(conn, g_java.set_caches, JNI_FALSE);   // no HTTP cache in v13
    if (env->ExceptionCheck())
        env->ExceptionClear();

    for (const Headers::Entry& h : r.headers)
    {
        Local name(env, to_java(env, h.name));
        Local value(env, to_java(env, h.value));
        env->CallVoidMethod(conn, g_java.set_property, (jstring)name.ref, (jstring)value.ref);
        if (env->ExceptionCheck())
            env->ExceptionClear();   // a header the platform reserves; not fatal
    }

    // Whether the pins are checked, and what happens if they do not match, is
    // the same wherever the handshake ends up happening.
    const bool wants_pins = !r.tls.pins.empty() || r.tls.report_peer_pin;
    auto check_pins = [&]() -> bool {
        if (!wants_pins)
            return true;

        PeerPins pins;
        std::string trouble;
        if (!peer_pins(env, conn, pins, trouble))
        {
            if (r.tls.pins.empty())
                return true;   // only asked to report; nothing to enforce
            fail(out, Error::Tls, trouble);
            return false;
        }
        out.peer_pin  = pins.spki.empty() ? pins.cert : pins.spki;
        out.peer_cert = pins.cert;
        if (r.tls.pins.empty())
            return true;

        for (const std::string& want : r.tls.pins)
            if (want == pins.spki || want == pins.cert)
                return true;

        fail(out, Error::Tls,
             "the server's certificate does not match any pin (it is " + out.peer_pin + ")");
        return false;
    };

    // The body, if there is one. Streaming rather than the default, which
    // buffers the whole request in the VM's heap first, and in blocks pulled
    // from the core, so what is being sent may be a file far larger than
    // memory.
    const bool has_body = t.length != 0 ||
                          r.method == Method::Post || r.method == Method::Put ||
                          r.method == Method::Patch;

    if (has_body)
    {
        env->CallVoidMethod(conn, g_java.set_do_output, JNI_TRUE);
        if (t.length >= 0 && g_java.set_fixed_long)
            env->CallVoidMethod(conn, g_java.set_fixed_long, (jlong)t.length);
        else if (t.length >= 0 && t.length <= 0x7fffffff && g_java.set_fixed_length)
            env->CallVoidMethod(conn, g_java.set_fixed_length, (jint)t.length);
        else if (g_java.set_chunked)
            env->CallVoidMethod(conn, g_java.set_chunked, (jint)0);
        if (env->ExceptionCheck())
            env->ExceptionClear();

        // getOutputStream() is what performs the handshake, so this is where a
        // pinned request finds out whether it is talking to the right server
        // -- before a byte of the body has gone out.
        Local stream(env, env->CallObjectMethod(conn, g_java.get_output));
        if (take_exception(env, thrown) || !stream)
        {
            fail(out, thrown.none() ? Error::Io : classify(thrown),
                 thrown.none() ? "the request body had nowhere to go" : thrown.message);
            env->CallVoidMethod(conn, g_java.disconnect);
            if (env->ExceptionCheck())
                env->ExceptionClear();
            return;
        }

        if (!check_pins())
        {
            env->CallVoidMethod(conn, g_java.disconnect);
            if (env->ExceptionCheck())
                env->ExceptionClear();
            return;
        }

        Local block(env, env->NewByteArray(kChunk));
        if (!block)
        {
            env->ExceptionClear();
            fail(out, Error::Internal, "no memory for a transfer buffer");
            env->CallVoidMethod(conn, g_java.disconnect);
            if (env->ExceptionCheck())
                env->ExceptionClear();
            return;
        }

        std::string buffer;
        buffer.resize((size_t)kChunk);

        bool    wrote = true;
        int64_t sent  = 0;
        for (;;)
        {
            if (t.cancelled && t.cancelled(t.ctx))
            {
                wrote = false;
                thrown.message = "cancelled";
                break;
            }
            const size_t n = t.pull ? t.pull(t.ctx, (uint8_t*)&buffer[0], (size_t)kChunk) : 0;
            if (n == 0)
            {
                // A body that could not be read is broken off, not ended.
                if (t.cancelled && t.cancelled(t.ctx))
                {
                    wrote          = false;
                    thrown.message = "cancelled";
                }
                break;
            }
            env->SetByteArrayRegion((jbyteArray)block.ref, 0, (jsize)n, (const jbyte*)buffer.data());
            env->CallVoidMethod(stream, g_java.out_write, (jbyteArray)block.ref, (jint)0, (jint)n);
            if (take_exception(env, thrown))
            {
                wrote = false;
                break;
            }
            sent += (int64_t)n;
            if (t.sent)
                t.sent(t.ctx, sent, t.length);
        }
        if (wrote)
        {
            env->CallVoidMethod(stream, g_java.out_flush);
            take_exception(env, thrown);
        }
        else
        {
            // Broken off: the connection goes first, so closing the stream
            // cannot end a chunked body as though it were whole.
            env->CallVoidMethod(conn, g_java.disconnect);
            if (env->ExceptionCheck())
                env->ExceptionClear();
        }
        env->CallVoidMethod(stream, g_java.out_close);
        if (env->ExceptionCheck())
            env->ExceptionClear();

        if (!wrote)
        {
            fail(out, classify(thrown), thrown.message);
            env->CallVoidMethod(conn, g_java.disconnect);
            if (env->ExceptionCheck())
                env->ExceptionClear();
            return;
        }
    }
    else if (wants_pins)
    {
        // Nothing to send, so the handshake has to be asked for before there
        // is anything to check.
        env->CallVoidMethod(conn, g_java.connect);
        if (take_exception(env, thrown))
        {
            fail(out, classify(thrown), thrown.message);
            env->CallVoidMethod(conn, g_java.disconnect);
            if (env->ExceptionCheck())
                env->ExceptionClear();
            return;
        }
        if (!check_pins())
        {
            env->CallVoidMethod(conn, g_java.disconnect);
            if (env->ExceptionCheck())
                env->ExceptionClear();
            return;
        }
    }

    // getResponseCode() is what actually connects when nothing above did, and
    // reads the status line, so this is where nearly every failure shows up.
    const jint code = env->CallIntMethod(conn, g_java.get_code);
    if (take_exception(env, thrown) || code <= 0)
    {
        fail(out, thrown.none() ? Error::Io : classify(thrown),
             thrown.none() ? "no status line came back" : thrown.message);
        env->CallVoidMethod(conn, g_java.disconnect);
        if (env->ExceptionCheck())
            env->ExceptionClear();
        return;
    }
    out.status = (int)code;

    {
        Local msg(env, env->CallObjectMethod(conn, g_java.get_message));
        if (env->ExceptionCheck())
            env->ExceptionClear();
        out.status_text = from_java(env, (jstring)msg.ref);
    }

    // Where it ended up. With redirects off this is where it was sent, but the
    // platform may still have rewritten it, and the cookie jar wants the truth
    // rather than the intention.
    {
        Local final_url(env, env->CallObjectMethod(conn, g_java.get_url));
        if (env->ExceptionCheck())
            env->ExceptionClear();
        else if (final_url && g_java.url_to_str)
        {
            Local s(env, env->CallObjectMethod(final_url, g_java.url_to_str));
            if (env->ExceptionCheck())
                env->ExceptionClear();
            else if (s)
                out.url = from_java(env, (jstring)s.ref);
        }
    }

    // The headers, in the order they arrived. Field 0 is the status line: it
    // has a value and no key, so it is skipped rather than stored.
    for (jint i = 0;; ++i)
    {
        Local key(env, env->CallObjectMethod(conn, g_java.get_header_key, i));
        if (env->ExceptionCheck())
        {
            env->ExceptionClear();
            break;
        }
        Local value(env, env->CallObjectMethod(conn, g_java.get_header_at, i));
        if (env->ExceptionCheck())
        {
            env->ExceptionClear();
            break;
        }
        if (!key && !value)
            break;   // past the end
        if (!key)
            continue;   // the status line
        out.headers.add(from_java(env, (jstring)key.ref), from_java(env, (jstring)value.ref));
    }

    // How big the answer is, if the server said -- read from the header rather
    // than through another JNI call, and only so progress has a total.
    int64_t total = -1;
    if (const std::string* len = out.headers.find("Content-Length"))
    {
        int64_t v      = 0;
        bool    digits = false;
        for (char c : *len)
        {
            if (c == ' ')
                continue;
            if (c < '0' || c > '9' || v > (INT64_MAX - 9) / 10)
            {
                digits = false;
                break;
            }
            digits = true;
            v      = v * 10 + (c - '0');
        }
        if (digits)
            total = v;
    }
    // The status line and the headers are in: the wait for the answer is over,
    // and what the two-phase timeout watches from here is the gaps.
    if (t.answering)
        t.answering(t.ctx);
    if (t.received)
        t.received(t.ctx, 0, total);

    // The body. 4xx and 5xx put theirs on the error stream, and it is usually
    // the part worth reading -- an API's reason for saying no.
    if (r.method != Method::Head)
    {
        const jmethodID which = code >= 400 ? g_java.get_error : g_java.get_input;
        Local           stream(env, env->CallObjectMethod(conn, which));
        if (take_exception(env, thrown))
        {
            // A body that will not open after a status line did arrive: keep
            // the status, and say why there is nothing under it.
            out.message = thrown.message;
        }
        else if (stream)
        {
            Local buffer(env, env->NewByteArray(kChunk));
            if (!buffer)
                env->ExceptionClear();

            std::string block;
            block.resize((size_t)kChunk);
            int64_t got = 0;

            while (buffer)
            {
                if (t.cancelled && t.cancelled(t.ctx))
                    break;

                const jint n = env->CallIntMethod(stream, g_java.in_read, (jbyteArray)buffer.ref);
                if (take_exception(env, thrown))
                {
                    // The status line arrived and the body did not finish.
                    // The status stays -- it is true, and worth showing --
                    // but what came of the body is a fragment, so it goes.
                    out.error   = classify(thrown);
                    out.message = thrown.message;
                    out.body.clear();
                    break;
                }
                if (n < 0)
                    break;   // end of stream
                if (n == 0)
                    continue;

                env->GetByteArrayRegion((jbyteArray)buffer.ref, 0, n, (jbyte*)&block[0]);
                if (take_exception(env, thrown))
                {
                    out.error   = Error::Internal;
                    out.message = thrown.message;
                    break;
                }

                got += (int64_t)n;
                if (t.push && !t.push(t.ctx, (const uint8_t*)block.data(), (size_t)n))
                    break;   // the core is done with this transfer; it says why
                if (t.received)
                    t.received(t.ctx, got, total);
            }

            env->CallVoidMethod(stream, g_java.in_close);
            if (env->ExceptionCheck())
                env->ExceptionClear();
        }
    }

    env->CallVoidMethod(conn, g_java.disconnect);
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

//-----------------------------------------------------------------------------
// What the other Android translation units share (dil_net_android_jni.h)
//-----------------------------------------------------------------------------

namespace jni {

bool load(JNIEnv* env, std::string& why) { return load_java(env, why); }

bool exception(JNIEnv* env, Error& kind, std::string& message)
{
    Thrown t;
    if (!take_exception(env, t))
        return false;
    kind    = classify(t);
    message = t.message;
    return true;
}

jobject ca_factory(JNIEnv* env, const std::string& pem, std::string& why)
{
    return ca_socket_factory(env, pem, why);
}

bool leaf_pins(JNIEnv* env, jobject leaf, std::string& spki, std::string& whole)
{
    PeerPins p;
    if (!hash_leaf(env, leaf, p))
        return false;
    spki  = p.spki;
    whole = p.cert;
    return true;
}

void set_proxy_path(ProxyPath p) { g_proxy_path = p; }

} // namespace jni

//-----------------------------------------------------------------------------
// Logging
//-----------------------------------------------------------------------------

bool log_enabled()
{
    // A system property read is a shared-memory read, and this happens once
    // per request rather than per byte, so it needs no caching.
    char v[PROP_VALUE_MAX] = {};
    __system_property_get("debug.dil.net", v);
    return v[0] && v[0] != '0';
}

void log(const char* text) { dil::log_text(dil::LogLevel::Info, "dilnet", text); }

} // namespace backend
} // namespace net
} // namespace dil
