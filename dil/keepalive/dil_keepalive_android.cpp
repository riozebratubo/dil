// dil::keepalive on Android: dil.DilKeepAlive, a foreground service in
// classes.dex (dil_app(... KEEP_ALIVE)). See dil_keepalive.h.
//
// The service calls back through nativeChanged(), registered from JNI_OnLoad
// (dil/app/dil_app_jni.cpp): the process may have been started for the service
// alone (after a reboot, or brought back by the system), so it attaches the
// headless context first, as a JobService's run does. The task runs on a thread
// of its own; a change that arrives while it runs makes it run once more after.

#include "dil/keepalive/dil_keepalive.h"

#include "dil/runtime/dil_log.h"
#include "dil/support/dil_android.h"
#include "dil/work/dil_work.h"

#include <jni.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace dil {
namespace keepalive {

namespace {

jclass klass(JNIEnv* env)
{
    jclass const c = dil::android::app_class(env, "dil.DilKeepAlive");
    static bool said = false;
    if (!c && !said)
    {
        said = true;
        dil::log_error("dil", "dil.DilKeepAlive is not in the APK: build with dil_app(... KEEP_ALIVE)");
    }
    return c;
}

// Real UTF-8, not modified UTF-8: an emoji in a title aborted a debuggable
// app (review 2026-11-01b).
jstring jstr(JNIEnv* env, const std::string& s) { return android::java_string(env, s); }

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

std::atomic<bool> g_busy{false};
std::atomic<bool> g_again{false};
std::mutex        g_m;
std::string       g_task, g_data;

void run_loop()
{
    for (;;)
    {
        g_again = false;
        std::string task, data;
        {
            std::lock_guard<std::mutex> hold(g_m);
            task = g_task;
            data = g_data;
        }
        if (!task.empty())
            dil::work::run(task, data);
        if (!g_again)
            break;
    }
    g_busy = false;
    // A change that came after the last check of g_again and before g_busy
    // went down would be lost: look once more.
    if (g_again && !g_busy.exchange(true))
        std::thread(&run_loop).detach();
}

void JNICALL native_changed(JNIEnv* env, jclass, jobject ctx, jstring jtask, jstring jdata)
{
    JavaVM* vm = nullptr;
    env->GetJavaVM(&vm);
    dil::android::attach_headless(vm, env, ctx);
    {
        std::lock_guard<std::mutex> hold(g_m);
        g_task = cstr(env, jtask);
        g_data = cstr(env, jdata);
    }
    g_again = true;
    if (!g_busy.exchange(true))
        std::thread(&run_loop).detach();
}

} // namespace

namespace android_natives {
// JNI_OnLoad's: false when DilKeepAlive is not in this APK.
bool register_natives(JNIEnv* env)
{
    jclass const cls = env->FindClass("dil/DilKeepAlive");
    if (!cls)
    {
        env->ExceptionClear();
        return false;
    }
    static const JNINativeMethod kNatives[] = {
        { "nativeChanged", "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)V", (void*)&native_changed },
    };
    const bool ok = env->RegisterNatives(cls, kNatives, 1) == 0;
    if (!ok)
        env->ExceptionClear();
    env->DeleteLocalRef(cls);
    return ok;
}
} // namespace android_natives

bool available()
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? klass(env) : nullptr;
    if (!c)
        return false;
    env->DeleteLocalRef(c);
    return true;
}

bool start(const Options& o)
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? klass(env) : nullptr;
    if (!c)
        return false;
    jmethodID const m = env->GetStaticMethodID(
        c, "start",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;"
        "[Ljava/lang/String;JZZ)Z");
    bool ok = false;
    if (m)
    {
        jclass const sc = env->FindClass("java/lang/String");
        jobjectArray us = env->NewObjectArray((jsize)o.watch_uris.size(), sc, nullptr);
        for (size_t i = 0; i < o.watch_uris.size(); ++i)
        {
            jstring const u = jstr(env, o.watch_uris[i]);
            env->SetObjectArrayElement(us, (jsize)i, u);
            env->DeleteLocalRef(u);
        }
        jstring const t = jstr(env, o.task), d = jstr(env, o.data), ti = jstr(env, o.title), tx = jstr(env, o.text);
        ok = env->CallStaticBooleanMethod(c, m, dil::android::context(), t, d, ti, tx, us, (jlong)o.delay_ms,
                                          (jboolean)o.restart_on_boot, (jboolean)o.watch_network) != 0;
        env->DeleteLocalRef(t);
        env->DeleteLocalRef(d);
        env->DeleteLocalRef(ti);
        env->DeleteLocalRef(tx);
        env->DeleteLocalRef(us);
        env->DeleteLocalRef(sc);
    }
    if (failed(env))
        ok = false;
    env->DeleteLocalRef(c);
    return ok;
}

void stop()
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? klass(env) : nullptr;
    if (!c)
        return;
    jmethodID const m = env->GetStaticMethodID(c, "stop", "(Landroid/content/Context;)V");
    if (m)
        env->CallStaticVoidMethod(c, m, dil::android::context());
    failed(env);
    env->DeleteLocalRef(c);
}

bool running()
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? klass(env) : nullptr;
    if (!c)
        return false;
    jmethodID const m  = env->GetStaticMethodID(c, "enabled", "(Landroid/content/Context;)Z");
    const bool      on = m && env->CallStaticBooleanMethod(c, m, dil::android::context()) != 0;
    failed(env);
    env->DeleteLocalRef(c);
    return on;
}

void set_text(const std::string& title, const std::string& text)
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? klass(env) : nullptr;
    if (!c)
        return;
    jmethodID const m = env->GetStaticMethodID(c, "setText", "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)V");
    if (m)
    {
        jstring const a = jstr(env, title), b = jstr(env, text);
        env->CallStaticVoidMethod(c, m, dil::android::context(), a, b);
        env->DeleteLocalRef(a);
        env->DeleteLocalRef(b);
    }
    failed(env);
    env->DeleteLocalRef(c);
}

namespace {

// A static method of dil.DilBackground taking the Context: boolean or String.
jclass background(JNIEnv* env) { return dil::android::app_class(env, "dil.DilBackground"); }

bool call_bool(const char* name, bool fallback)
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? background(env) : nullptr;
    if (!c)
        return fallback;
    jmethodID const m = env->GetStaticMethodID(c, name, "(Landroid/content/Context;)Z");
    bool            r = fallback;
    if (m)
        r = env->CallStaticBooleanMethod(c, m, dil::android::context()) != 0;
    if (failed(env))
        r = fallback;
    env->DeleteLocalRef(c);
    return r;
}

} // namespace

bool battery_exempt() { return call_bool("batteryExempt", true); }

bool request_battery_exemption() { return call_bool("requestBatteryExemption", false); }

bool open_vendor_screen() { return call_bool("openVendorScreen", false); }

std::string vendor_screen()
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? background(env) : nullptr;
    if (!c)
        return std::string();
    jmethodID const m = env->GetStaticMethodID(c, "vendorScreen", "(Landroid/content/Context;)Ljava/lang/String;");
    std::string     r;
    if (m)
    {
        jstring const s = (jstring)env->CallStaticObjectMethod(c, m, dil::android::context());
        if (!failed(env))
            r = cstr(env, s);
        if (s)
            env->DeleteLocalRef(s);
    }
    failed(env);
    env->DeleteLocalRef(c);
    return r;
}

} // namespace keepalive
} // namespace dil
