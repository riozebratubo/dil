// dil::secret -- see dil_secret.h.

#include "dil/support/dil_secret.h"

#if defined(__ANDROID__)
#include "dil/support/dil_android.h"
#include <jni.h>
#include <mutex>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#pragma comment(lib, "crypt32.lib")
#endif

namespace dil {
namespace secret {

#if defined(__ANDROID__)

namespace {

struct Bridge
{
    jclass    cls   = nullptr;
    jmethodID seal  = nullptr;
    jmethodID open  = nullptr;
    bool      tried = false;
};

// Namespace scope and locked: seal() and open() may be called from any thread,
// and the build has -fno-threadsafe-statics.
Bridge     g_bridge;
std::mutex g_bridge_lock;

// The class and its two methods, once. KeyGenParameterSpec is API 23.
Bridge* bridge(JNIEnv* env)
{
    std::lock_guard<std::mutex> hold(g_bridge_lock);
    Bridge& b = g_bridge;
    if (b.tried)
        return b.cls ? &b : nullptr;
    // Asked before there is an activity or a headless Context (a background
    // job's process attaches one), or from a thread that cannot reach the VM:
    // not an answer yet, so it is asked again next time.
    if (!env || !dil::android::context())
        return nullptr;
    b.tried = true;
    if (dil::android::sdk_version() < 23)
        return nullptr;
    jclass const cls = dil::android::dex_class(env, "dil.DilSecret");
    if (!cls)
        return nullptr;
    b.seal = env->GetStaticMethodID(cls, "seal", "(Ljava/lang/String;[B)[B");
    b.open = env->GetStaticMethodID(cls, "open", "(Ljava/lang/String;[B)[B");
    if (env->ExceptionCheck())
        env->ExceptionClear();
    if (b.seal && b.open)
        b.cls = cls;
    return b.cls ? &b : nullptr;
}

bool call(jmethodID Bridge::*which, const std::string& key_name, const std::string& in, std::string& out)
{
    JNIEnv* const env = dil::android::jni_thread();
    Bridge* const b   = bridge(env);
    if (!b)
        return false;

    // Real UTF-8 through java_string(): NewStringUTF takes modified UTF-8, and a
    // key name with an emoji in it aborted a debuggable app (CheckJNI).
    jstring const    alias = dil::android::java_string(env, "dil.secret." + key_name);
    jbyteArray const bytes = env->NewByteArray((jsize)in.size());
    if (!alias || !bytes)
    {
        env->ExceptionClear();
        return false;
    }
    env->SetByteArrayRegion(bytes, 0, (jsize)in.size(), (const jbyte*)in.data());
    jbyteArray const result = (jbyteArray)env->CallStaticObjectMethod(b->cls, b->*which, alias, bytes);
    env->DeleteLocalRef(alias);
    env->DeleteLocalRef(bytes);
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        return false;
    }
    if (!result)
        return false;
    const jsize n = env->GetArrayLength(result);
    out.resize((size_t)n);
    if (n > 0)
        env->GetByteArrayRegion(result, 0, n, (jbyte*)&out[0]);
    env->DeleteLocalRef(result);
    return true;
}

} // namespace

bool available()
{
    return bridge(dil::android::jni_thread()) != nullptr;
}

bool seal(const std::string& key_name, const std::string& plain, std::string& sealed)
{
    std::string out;
    if (!call(&Bridge::seal, key_name, plain, out))
        return false;
    sealed.swap(out);
    return true;
}

bool open(const std::string& key_name, const std::string& sealed, std::string& plain)
{
    std::string out;
    if (!call(&Bridge::open, key_name, sealed, out))
        return false;
    plain.swap(out);
    return true;
}

#elif defined(_WIN32)

namespace {

bool protect(bool sealing, const std::string& key_name, const std::string& in, std::string& out)
{
    DATA_BLOB input;
    input.pbData = (BYTE*)in.data();
    input.cbData = (DWORD)in.size();
    DATA_BLOB entropy;
    entropy.pbData = (BYTE*)key_name.data();
    entropy.cbData = (DWORD)key_name.size();
    DATA_BLOB output = {};
    const BOOL ok = sealing
                        ? CryptProtectData(&input, L"dil.secret", &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                                           &output)
                        : CryptUnprotectData(&input, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                                             &output);
    if (!ok)
        return false;
    out.assign((const char*)output.pbData, output.cbData);
    SecureZeroMemory(output.pbData, output.cbData);
    LocalFree(output.pbData);
    return true;
}

} // namespace

bool available() { return true; }

bool seal(const std::string& key_name, const std::string& plain, std::string& sealed)
{
    return protect(true, key_name, plain, sealed);
}

bool open(const std::string& key_name, const std::string& sealed, std::string& plain)
{
    return protect(false, key_name, sealed, plain);
}

#elif defined(DIL_LINUX_DESKTOP)

// The Secret Service (org.freedesktop.secrets) through the platform layer's D-Bus services
// (dil/platform/dil_platform_linux.cpp); not available until a host has installed them, or without a keyring.
bool linux_available();
bool linux_seal(const std::string& key_name, const std::string& plain, std::string& sealed);
bool linux_open(const std::string& key_name, const std::string& sealed, std::string& plain);

bool available() { return linux_available(); }
bool seal(const std::string& key_name, const std::string& plain, std::string& sealed)
{
    return linux_seal(key_name, plain, sealed);
}
bool open(const std::string& key_name, const std::string& sealed, std::string& plain)
{
    return linux_open(key_name, sealed, plain);
}

#elif defined(DIL_IOS_HOST)

// The Keychain on iOS (dil/platform/dil_platform_ios.mm).
bool ios_available();
bool ios_seal(const std::string& key_name, const std::string& plain, std::string& sealed);
bool ios_open(const std::string& key_name, const std::string& sealed, std::string& plain);

bool available() { return ios_available(); }
bool seal(const std::string& key_name, const std::string& plain, std::string& sealed)
{
    return ios_seal(key_name, plain, sealed);
}
bool open(const std::string& key_name, const std::string& sealed, std::string& plain)
{
    return ios_open(key_name, sealed, plain);
}

#elif defined(DIL_MACOS_DESKTOP)

// The Keychain (dil/platform/dil_platform_macos.mm).
bool macos_available();
bool macos_seal(const std::string& key_name, const std::string& plain, std::string& sealed);
bool macos_open(const std::string& key_name, const std::string& sealed, std::string& plain);

bool available() { return macos_available(); }
bool seal(const std::string& key_name, const std::string& plain, std::string& sealed)
{
    return macos_seal(key_name, plain, sealed);
}
bool open(const std::string& key_name, const std::string& sealed, std::string& plain)
{
    return macos_open(key_name, sealed, plain);
}

#else

bool available() { return false; }
bool seal(const std::string&, const std::string&, std::string&) { return false; }
bool open(const std::string&, const std::string&, std::string&) { return false; }

#endif

} // namespace secret
} // namespace dil
