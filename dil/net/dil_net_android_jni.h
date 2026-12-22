// dil::net on Android, inside: what dil_net_android.cpp shares with the other
// Android translation units -- the socket connector under proxy authentication
// and WebSockets (dil_net_socket_android.cpp). Not part of the API.
#pragma once

#include "dil/net/dil_net.h"

#include <jni.h>

#include <string>

namespace dil {
namespace net {
namespace backend {
namespace jni {

// java.net's classes, looked up once (dil_net_android.cpp's load_java()).
bool load(JNIEnv* env, std::string& why);

// A pending Java exception, cleared and described: what DIL calls it, and
// what Java said. False when there was none.
bool exception(JNIEnv* env, Error& kind, std::string& message);

// An SSLSocketFactory that trusts this PEM and nothing else (a local
// reference), or null with `why`.
jobject ca_factory(JNIEnv* env, const std::string& pem, std::string& why);

// The two pins of a leaf certificate (a java.security.cert.Certificate):
// "sha256/..." of its public key and "cert-sha256/..." of the whole thing.
bool leaf_pins(JNIEnv* env, jobject leaf, std::string& spki, std::string& whole);

// The request path that does not use HttpURLConnection: installed by
// enable_proxy_auth() (dil_net_socket_android.cpp), taken for a request that
// carries proxy credentials. It returns false when it would rather not --
// no proxy at all -- and the request then goes the ordinary way.
using ProxyPath = bool (*)(const Request& r, Response& out, Transfer& t);
void set_proxy_path(ProxyPath p);

} // namespace jni
} // namespace backend
} // namespace net
} // namespace dil
