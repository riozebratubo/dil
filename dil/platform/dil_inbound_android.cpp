// inbound_host_start() on Android -- see dil_inbound.h. The trampoline activity
// (dil/platform/android/dil/DilInbound.java, in classes.dex with LINKS or
// SHARE_IN) queues what it was sent; this drains the queue when the app
// starts and each time it comes back to the front.

#include "dil/platform/dil_inbound.h"
#include "dil/support/dil_android.h"

#include <jni.h>

#include <cstdlib>
#include <string>
#include <vector>

namespace dil {
namespace platform {
namespace {

bool failed(JNIEnv* env)
{
    if (!env->ExceptionCheck())
        return false;
    env->ExceptionDescribe();
    env->ExceptionClear();
    return true;
}

std::string cstr(JNIEnv* env, jstring s)
{
    return android::utf8_string(env, s);   // real UTF-8, not modified
}

std::vector<std::string> take()
{
    std::vector<std::string> out;
    JNIEnv* const env = dil::android::jni_thread();
    jobject const ctx = dil::android::context();
    if (!env || !ctx)
        return out;
    jclass const cls = dil::android::app_class(env, "dil.DilInbound");
    if (!cls)
        return out;
    jmethodID const m = env->GetStaticMethodID(cls, "take", "(Landroid/content/Context;)[Ljava/lang/String;");
    if (!m || failed(env))
    {
        env->DeleteLocalRef(cls);
        return out;
    }
    jobjectArray const a = (jobjectArray)env->CallStaticObjectMethod(cls, m, ctx);
    if (!failed(env) && a)
    {
        const jsize n = env->GetArrayLength(a);
        out.reserve((size_t)n);
        for (jsize i = 0; i < n; ++i)
        {
            jstring const s = (jstring)env->GetObjectArrayElement(a, i);
            out.push_back(cstr(env, s));
            env->DeleteLocalRef(s);
        }
        env->DeleteLocalRef(a);
    }
    env->DeleteLocalRef(cls);
    return out;
}

// Records as DilInbound.take() flattens them: a length, then that many fields.
//   "L", url
//   "S", text, subject, then path, MIME type per file
void drain(bool at_launch)
{
    const std::vector<std::string> f = take();
    size_t i = 0;
    while (i < f.size())
    {
        const size_t n = (size_t)std::atoi(f[i].c_str());
        ++i;
        if (n == 0 || i + n > f.size())
            break;
        const std::string& kind = f[i];
        if (kind == "L" && n >= 2)
            deliver_link(f[i + 1], at_launch);
        else if (kind == "S" && n >= 3)
        {
            Shared s;
            s.text    = f[i + 1];
            s.subject = f[i + 2];
            for (size_t k = 3; k + 1 < n; k += 2)
            {
                s.files.push_back(f[i + k]);
                s.mime_types.push_back(f[i + k + 1]);
            }
            deliver_shared(s);
        }
        i += n;
    }
}

void on_resume() { drain(false); }

} // namespace

void inbound_host_start()
{
    install_links();
    drain(true);   // what started the app
    dil::android::add_resume_hook(&on_resume);
}

} // namespace platform
} // namespace dil
