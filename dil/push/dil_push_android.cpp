// dil::push on Android: DilFcm.java, over Firebase
// Messaging, both in classes.dex with dil_app(... PUSH). DilFcmService keeps
// every message and pokes nativeArrived() (registered by JNI_OnLoad through
// register_natives() below); the frame thread then takes them, and does so
// again each time the activity comes to the front.

#include "dil/push/dil_push_backend.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_log.h"
#include "dil/support/dil_android.h"

#include <jni.h>

#define LOGE(...) ::dil::log_error("dil.push", __VA_ARGS__)

namespace dil {
namespace push {
namespace {

std::string cstr(JNIEnv* env, jstring s)
{
    return android::utf8_string(env, s);   // real UTF-8, not modified
}

bool failed(JNIEnv* env)
{
    if (!env->ExceptionCheck())
        return false;
    env->ExceptionDescribe();
    env->ExceptionClear();
    return true;
}

jclass fcm(JNIEnv* env) { return dil::android::app_class(env, "dil.DilFcm"); }

// Frame thread (or a worker): the token and every kept message, to the front.
void take()
{
    JNIEnv* const env = dil::android::jni_thread();
    jobject const ctx = dil::android::context();
    jclass const  c   = env && ctx ? fcm(env) : nullptr;
    if (!c)
        return;

    if (jmethodID const m = env->GetStaticMethodID(c, "token", "(Landroid/content/Context;)Ljava/lang/String;"))
    {
        jstring const t = (jstring)env->CallStaticObjectMethod(c, m, ctx);
        if (!failed(env))
        {
            const std::string token = cstr(env, t);
            if (!token.empty())
                deliver_token(token);
        }
        if (t)
            env->DeleteLocalRef(t);
    }
    failed(env);

    if (jmethodID const m = env->GetStaticMethodID(c, "takeMessages", "(Landroid/content/Context;)[Ljava/lang/String;"))
    {
        jobjectArray const a = (jobjectArray)env->CallStaticObjectMethod(c, m, ctx);
        if (!failed(env) && a)
        {
            const jsize n = env->GetArrayLength(a);
            for (jsize i = 0; i + 4 < n; i += 5)
            {
                std::string f[5];
                for (int k = 0; k < 5; ++k)
                {
                    jstring const s = (jstring)env->GetObjectArrayElement(a, i + k);
                    f[k]            = cstr(env, s);
                    if (s)
                        env->DeleteLocalRef(s);
                }
                Message msg;
                msg.id    = f[0];
                msg.from  = f[1];
                msg.title = f[2];
                msg.body  = f[3];
                // "k=v" lines (DilFcm.takeMessages()): \n and \\ escaped in
                // both, '=' as \= in the key, which ends at the first bare '='.
                size_t at = 0;
                while (at < f[4].size())
                {
                    size_t nl = f[4].find('\n', at);
                    if (nl == std::string::npos)
                        nl = f[4].size();
                    const std::string line = f[4].substr(at, nl - at);
                    at                     = nl + 1;
                    std::string k, v;
                    bool        in_value = false;
                    for (size_t j = 0; j < line.size(); ++j)
                    {
                        char ch = line[j];
                        if (ch == '\\' && j + 1 < line.size())
                        {
                            ch = line[++j];
                            if (ch == 'n')
                                ch = '\n';
                        }
                        else if (ch == '=' && !in_value)
                        {
                            in_value = true;
                            continue;
                        }
                        (in_value ? v : k) += ch;
                    }
                    if (in_value)
                        msg.data.push_back({ k, v });
                }
                deliver_message(msg);
            }
        }
        if (a)
            env->DeleteLocalRef(a);
    }
    failed(env);
    env->DeleteLocalRef(c);
}

void call_topic(const char* name, const std::string& topic)
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? fcm(env) : nullptr;
    if (!c)
        return;
    if (jmethodID const m = env->GetStaticMethodID(c, name, "(Ljava/lang/String;)V"))
    {
        // java_string(), not NewStringUTF(): that one takes modified UTF-8,
        // and a topic with a character past U+FFFF (or a stray byte) in
        // standard UTF-8 aborts the process under CheckJNI (review 2026-11-05d).
        jstring const t = dil::android::java_string(env, topic);
        if (t)
        {
            env->CallStaticVoidMethod(c, m, t);
            env->DeleteLocalRef(t);
        }
    }
    failed(env);
    env->DeleteLocalRef(c);
}

void call_ctx(const char* name)
{
    JNIEnv* const env = dil::android::jni_thread();
    jobject const ctx = dil::android::context();
    jclass const  c   = env && ctx ? fcm(env) : nullptr;
    if (!c)
        return;
    if (jmethodID const m = env->GetStaticMethodID(c, name, "(Landroid/content/Context;)V"))
        env->CallStaticVoidMethod(c, m, ctx);
    failed(env);
    env->DeleteLocalRef(c);
}

void JNICALL native_arrived(JNIEnv*, jclass)
{
    // A process with an activity takes them on its frame thread; one with
    // none (the service woke it) leaves them kept for the next run.
    if (dil::android::activity())
        dil::post([] { take(); });
}

} // namespace

namespace android_natives {
bool register_natives(JNIEnv* env)
{
    jclass const cls = env->FindClass("dil/DilFcm");
    if (!cls)
    {
        env->ExceptionClear();
        return false;
    }
    static const JNINativeMethod kNatives[] = {
        { "nativeArrived", "()V", (void*)&native_arrived },
    };
    const bool ok = env->RegisterNatives(cls, kNatives, (jint)(sizeof kNatives / sizeof kNatives[0])) == 0;
    if (!ok)
        env->ExceptionClear();
    env->DeleteLocalRef(cls);
    return ok;
}
} // namespace android_natives

namespace backend {

bool available()
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? fcm(env) : nullptr;
    if (!c)
        return false;
    env->DeleteLocalRef(c);
    return true;
}

void start()
{
    if (!available())
    {
        LOGE("dil.DilFcm is not in the APK: build with dil_app(... PUSH PUSH_CONFIG <json>)");
        return;
    }
    dil::android::add_resume_hook(&take);
    call_ctx("requestToken");
    take();
}

void subscribe(const std::string& topic) { call_topic("subscribe", topic); }
void unsubscribe(const std::string& topic) { call_topic("unsubscribe", topic); }
void delete_token() { call_ctx("deleteToken"); }

} // namespace backend
} // namespace push
} // namespace dil
