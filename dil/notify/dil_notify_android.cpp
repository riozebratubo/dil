// dil::notify on Android: DilNotify.java, which
// dil_app(... NOTIFICATIONS) put in classes.dex, through JNI. Any thread.

#include "dil/notify/dil_notify_backend.h"

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_log.h"
#include "dil/support/dil_android.h"

#include <jni.h>

#include <cstdlib>

#define LOGE(...) ::dil::log_error("dil.notify", __VA_ARGS__)

namespace dil {
namespace notify {
namespace backend {
namespace {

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

// DilNotify and the env to call it with; both null when the APK has none.
struct Java
{
    JNIEnv* env = nullptr;
    jclass  cls = nullptr;
    jobject ctx = nullptr;

    Java()
    {
        env = dil::android::jni_thread();
        ctx = dil::android::context();
        if (env && ctx)
            cls = dil::android::app_class(env, "dil.DilNotify");
    }
    ~Java()
    {
        if (cls)
            env->DeleteLocalRef(cls);
    }
    explicit operator bool() const { return cls != nullptr; }
    jmethodID method(const char* name, const char* sig) const
    {
        jmethodID const m = env->GetStaticMethodID(cls, name, sig);
        if (!m)
            failed(env);
        return m;
    }
};

// A tap the notification's trampoline queued, taken each time the activity
// comes to the front.
void take_taps()
{
    Java j;
    if (!j)
        return;
    jmethodID const m = j.method("takeTaps", "(Landroid/content/Context;)[Ljava/lang/String;");
    if (!m)
        return;
    jobjectArray const a = (jobjectArray)j.env->CallStaticObjectMethod(j.cls, m, j.ctx);
    if (failed(j.env) || !a)
        return;
    const jsize n = j.env->GetArrayLength(a);
    for (jsize i = 0; i + 2 < n; i += 3)
    {
        jstring const id = (jstring)j.env->GetObjectArrayElement(a, i);
        jstring const src = (jstring)j.env->GetObjectArrayElement(a, i + 1);
        jstring const pl = (jstring)j.env->GetObjectArrayElement(a, i + 2);
        Tap t;
        t.id      = atoi(cstr(j.env, id).c_str());
        t.source  = cstr(j.env, src);
        t.payload = cstr(j.env, pl);
        deliver_tap(t);
        j.env->DeleteLocalRef(id);
        j.env->DeleteLocalRef(src);
        j.env->DeleteLocalRef(pl);
    }
    j.env->DeleteLocalRef(a);
}

} // namespace

bool available()
{
    static int known = -1;   // -1 not yet asked; plain int, set on the frame thread
    if (known < 0)
    {
        Java j;
        if (!j.env)
            return false;   // too early: ask again later
        known = j ? 1 : 0;
        if (!known)
            LOGE("dil.DilNotify is not in the APK: build with dil_app(... NOTIFICATIONS)");
    }
    return known == 1;
}

void create_channel(const Channel& c)
{
    Java j;
    if (!j)
        return;
    if (jmethodID const m = j.method("createChannel",
                                     "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;I)V"))
    {
        jstring const id = jstr(j.env, c.id), n = jstr(j.env, c.name), d = jstr(j.env, c.description);
        j.env->CallStaticVoidMethod(j.cls, m, j.ctx, id, n, d, (jint)c.importance);
        j.env->DeleteLocalRef(id);
        j.env->DeleteLocalRef(n);
        j.env->DeleteLocalRef(d);
    }
    failed(j.env);
}

int show(const Notification& n)
{
    Java j;
    if (!j)
        return 0;
    int id = 0;
    if (jmethodID const m = j.method("show", "(Landroid/content/Context;ILjava/lang/String;Ljava/lang/String;"
                                             "Ljava/lang/String;Ljava/lang/String;IIZZ)I"))
    {
        jstring const ch = jstr(j.env, n.channel), t = jstr(j.env, n.title), b = jstr(j.env, n.body),
                      p = jstr(j.env, n.payload);
        id = j.env->CallStaticIntMethod(j.cls, m, j.ctx, (jint)n.id, ch, t, b, p, (jint)n.progress,
                                        (jint)n.progress_max, (jboolean)n.ongoing, (jboolean)n.silent);
        j.env->DeleteLocalRef(ch);
        j.env->DeleteLocalRef(t);
        j.env->DeleteLocalRef(b);
        j.env->DeleteLocalRef(p);
    }
    return failed(j.env) ? 0 : id;
}

int schedule(const Notification& n, int64_t at_unix_ms, int64_t repeat_ms)
{
    Java j;
    if (!j)
        return 0;
    int id = 0;
    if (jmethodID const m = j.method("schedule", "(Landroid/content/Context;ILjava/lang/String;Ljava/lang/String;"
                                                 "Ljava/lang/String;Ljava/lang/String;ZJJ)I"))
    {
        jstring const ch = jstr(j.env, n.channel), t = jstr(j.env, n.title), b = jstr(j.env, n.body),
                      p = jstr(j.env, n.payload);
        id = j.env->CallStaticIntMethod(j.cls, m, j.ctx, (jint)n.id, ch, t, b, p, (jboolean)n.silent,
                                        (jlong)at_unix_ms, (jlong)repeat_ms);
        j.env->DeleteLocalRef(ch);
        j.env->DeleteLocalRef(t);
        j.env->DeleteLocalRef(b);
        j.env->DeleteLocalRef(p);
    }
    return failed(j.env) ? 0 : id;
}

void cancel(int id)
{
    Java j;
    if (!j)
        return;
    if (jmethodID const m = j.method("cancel", "(Landroid/content/Context;I)V"))
        j.env->CallStaticVoidMethod(j.cls, m, j.ctx, (jint)id);
    failed(j.env);
}

void cancel_all()
{
    Java j;
    if (!j)
        return;
    if (jmethodID const m = j.method("cancelAll", "(Landroid/content/Context;)V"))
        j.env->CallStaticVoidMethod(j.cls, m, j.ctx);
    failed(j.env);
}

bool permitted()
{
    Java j;
    if (!j)
        return false;
    bool on = false;
    if (jmethodID const m = j.method("permitted", "(Landroid/content/Context;)Z"))
        on = j.env->CallStaticBooleanMethod(j.cls, m, j.ctx) != 0;
    return !failed(j.env) && on;
}

void request_permission(std::function<void(bool)> done)
{
    if (dil::android::sdk_version() < 33)
    {
        if (done)
            done(permitted());
        return;
    }
    dil::platform::request_permissions({ "android.permission.POST_NOTIFICATIONS" },
                                       [done](bool granted) {
                                           if (done)
                                               done(granted && permitted());
                                       });
}

bool can_schedule_exact()
{
    Java j;
    if (!j)
        return false;
    bool on = false;
    if (jmethodID const m = j.method("canScheduleExact", "(Landroid/content/Context;)Z"))
        on = j.env->CallStaticBooleanMethod(j.cls, m, j.ctx) != 0;
    return !failed(j.env) && on;
}

void open_exact_alarm_settings()
{
    Java j;
    if (!j)
        return;
    if (jmethodID const m = j.method("openExactAlarmSettings", "(Landroid/content/Context;)V"))
        j.env->CallStaticVoidMethod(j.cls, m, j.ctx);
    failed(j.env);
}

void start_taps()
{
    dil::android::add_resume_hook(&take_taps);
    take_taps();   // the one that started the app
}

} // namespace backend
} // namespace notify
} // namespace dil
