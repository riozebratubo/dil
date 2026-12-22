// dil::alarm on Android: DilAlarm.java, which
// dil_app(... ALARMS) put in classes.dex, through JNI; and the natives
// DilAlarmService calls, registered by JNI_OnLoad (dil/app/dil_app_jni.cpp)
// through register_natives() below.

#include "dil/alarm/dil_alarm_backend.h"

#include "dil/runtime/dil_log.h"
#include "dil/support/dil_android.h"
#include "dil/work/dil_work.h"

#include <jni.h>

#define LOGE(...) ::dil::log_error("dil.alarm", __VA_ARGS__)
#define LOGI(...) ::dil::log_info("dil.alarm", __VA_ARGS__)

namespace dil {
namespace alarm {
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

// DilAlarm and the env to call it with; both null when the APK has none.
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
            cls = dil::android::app_class(env, "dil.DilAlarm");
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

//-----------------------------------------------------------------------------
// The natives DilAlarmService calls
//-----------------------------------------------------------------------------

// The service's thread: the alarm fell due. Tells the frame thread, then runs
// the app's task until it is done -- dil::work::run() pumps the frame tasks
// when no host does, so the app's timers and posts work with no screen up.
jint JNICALL native_fire(JNIEnv* env, jclass, jobject ctx, jint id, jstring jpayload, jstring jtask)
{
    JavaVM* vm = nullptr;
    env->GetJavaVM(&vm);
    dil::android::attach_headless(vm, env, ctx);

    Fired f;
    f.id      = (int)id;
    f.payload = cstr(env, jpayload);
    deliver_fired(f);

    const std::string task = cstr(env, jtask);
    LOGI("alarm %d fell due: task '%s'", (int)id, task.c_str());
    const dil::work::Result r = dil::work::run(task, f.payload);
    LOGI("alarm %d: task '%s' over (%d)", (int)id, task.c_str(), (int)r);
    return r == dil::work::Result::Failure ? 2 : 0;
}

// A button on the notification, from the receiver (the main thread).
void JNICALL native_action(JNIEnv* env, jclass, jint id, jstring jaction, jstring jpayload)
{
    Acted a;
    a.id      = (int)id;
    a.action  = cstr(env, jaction);
    a.payload = cstr(env, jpayload);
    LOGI("alarm %d: action '%s'", (int)id, a.action.c_str());
    deliver_acted(a);
}

} // namespace

namespace android_natives {
// JNI_OnLoad's: false when DilAlarmService is not in this APK.
bool register_natives(JNIEnv* env)
{
    jclass const cls = env->FindClass("dil/DilAlarmService");
    if (!cls)
    {
        env->ExceptionClear();
        return false;
    }
    static const JNINativeMethod kNatives[] = {
        { "nativeFire", "(Landroid/content/Context;ILjava/lang/String;Ljava/lang/String;)I", (void*)&native_fire },
        { "nativeAction", "(ILjava/lang/String;Ljava/lang/String;)V", (void*)&native_action },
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
    static int known = -1;
    if (known < 0)
    {
        Java j;
        // Too early -- no JNI thread yet, or no context to look the class up
        // through (Java() leaves cls null then): ask again later rather than
        // deciding for good that the class is not in the APK.
        if (!j.env || !j.ctx)
            return false;
        known = j ? 1 : 0;
        if (!known)
            LOGE("dil.DilAlarm is not in the APK: build with dil_app(... ALARMS)");
    }
    return known == 1;
}

bool set(const Alarm& a)
{
    // Id 0 is the "none" of the receiver and the service (getIntExtra's
    // default): armed, it fell due and rang nothing, and its record stayed to
    // fire again at every boot. Refused, as the Windows backend refuses it.
    if (a.id == 0)
    {
        LOGE("set: an alarm needs an id other than 0");
        return false;
    }
    Java j;
    if (!j)
        return false;
    bool ok = false;
    if (jmethodID const m = j.method("set", "(Landroid/content/Context;ILjava/lang/String;Ljava/lang/String;"
                                            "Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;"
                                            "[Ljava/lang/String;J)Z"))
    {
        // The actions flattened: id, label, id, label ...
        jclass const       str_cls = j.env->FindClass("java/lang/String");
        jobjectArray const acts    = j.env->NewObjectArray((jsize)a.actions.size() * 2, str_cls, nullptr);
        for (size_t i = 0; i < a.actions.size(); ++i)
        {
            jstring const id = jstr(j.env, a.actions[i].id), label = jstr(j.env, a.actions[i].label);
            j.env->SetObjectArrayElement(acts, (jsize)(i * 2), id);
            j.env->SetObjectArrayElement(acts, (jsize)(i * 2 + 1), label);
            j.env->DeleteLocalRef(id);
            j.env->DeleteLocalRef(label);
        }
        jstring const t = jstr(j.env, a.title), b = jstr(j.env, a.body), p = jstr(j.env, a.payload),
                      k = jstr(j.env, a.task), ch = jstr(j.env, a.channel);
        ok = j.env->CallStaticBooleanMethod(j.cls, m, j.ctx, (jint)a.id, t, b, p, k, ch, acts,
                                            (jlong)a.at_unix_ms) != 0;
        j.env->DeleteLocalRef(t);
        j.env->DeleteLocalRef(b);
        j.env->DeleteLocalRef(p);
        j.env->DeleteLocalRef(k);
        j.env->DeleteLocalRef(ch);
        j.env->DeleteLocalRef(acts);
        j.env->DeleteLocalRef(str_cls);
    }
    if (failed(j.env))
        ok = false;
    if (ok)
        LOGI("set alarm %d at %lld (%s)", a.id, (long long)a.at_unix_ms, a.payload.c_str());
    return ok;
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

bool can_use_full_screen()
{
    Java j;
    if (!j)
        return true;
    bool on = true;
    if (jmethodID const m = j.method("canUseFullScreenIntent", "(Landroid/content/Context;)Z"))
        on = j.env->CallStaticBooleanMethod(j.cls, m, j.ctx) != 0;
    return !failed(j.env) && on;
}

void open_full_screen_settings()
{
    Java j;
    if (!j)
        return;
    if (jmethodID const m = j.method("openFullScreenIntentSettings", "(Landroid/content/Context;)V"))
        j.env->CallStaticVoidMethod(j.cls, m, j.ctx);
    failed(j.env);
}

// The context is the activity when there is one (dil::android::context());
// DilAlarm.setLockScreenMode() does nothing for any other context.
void show_over_lock_screen(bool on)
{
    Java j;
    if (!j)
        return;
    if (jmethodID const m = j.method("setLockScreenMode", "(Landroid/content/Context;Z)V"))
        j.env->CallStaticVoidMethod(j.cls, m, j.ctx, (jboolean)(on ? JNI_TRUE : JNI_FALSE));
    failed(j.env);
}

void dismiss_notification(int id)
{
    Java j;
    if (!j)
        return;
    if (jmethodID const m = j.method("dismissNotification", "(Landroid/content/Context;I)V"))
        j.env->CallStaticVoidMethod(j.cls, m, j.ctx, (jint)id);
    failed(j.env);
}

} // namespace backend
} // namespace alarm
} // namespace dil
