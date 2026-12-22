// dil::work on Android: JobScheduler and
// DownloadManager through DilWork.java, which dil_app(... BACKGROUND_WORK)
// put in classes.dex, and the two natives DilWorkService calls, registered by
// JNI_OnLoad (dil/app/dil_app_jni.cpp) through register_natives() below.

#include "dil/work/dil_work.h"
#include "dil/work/dil_work_backend.h"

#include "dil/runtime/dil_log.h"
#include "dil/support/dil_android.h"

#include <jni.h>

#include <map>
#include <mutex>

#define LOGE(...) ::dil::log_error("dil.work", __VA_ARGS__)
#define LOGI(...) ::dil::log_info("dil.work", __VA_ARGS__)

namespace dil {
namespace work {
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

// DilWork, out of classes.dex: a local reference, or null with a log line the
// first time (the app was built without BACKGROUND_WORK).
jclass dil_work(JNIEnv* env)
{
    jclass const c = dil::android::app_class(env, "dil.DilWork");
    static bool said = false;
    if (!c && !said)
    {
        said = true;
        LOGE("dil.DilWork is not in the APK: build with dil_app(... BACKGROUND_WORK)");
    }
    return c;
}

// The stop flags of the jobs running in this process, by job id.
std::mutex                    g_stops_lock;
// A multimap: a job id can be running twice at once (one stopped and started
// again before its run returned), and a plain map let the second overwrite the
// first's flag -- and the first's end erase the second's.
std::multimap<int, volatile bool*> g_stops;

jint JNICALL native_run(JNIEnv* env, jclass, jobject ctx, jint job_id, jstring jtask, jstring jdata)
{
    JavaVM* vm = nullptr;
    env->GetJavaVM(&vm);
    dil::android::attach_headless(vm, env, ctx);

    volatile bool stop = false;
    {
        std::lock_guard<std::mutex> hold(g_stops_lock);
        g_stops.emplace((int)job_id, &stop);
    }
    const Result r = run(cstr(env, jtask), cstr(env, jdata), &stop);
    {
        std::lock_guard<std::mutex> hold(g_stops_lock);
        const auto mine = g_stops.equal_range((int)job_id);
        for (auto it = mine.first; it != mine.second; ++it)
            if (it->second == &stop)
            {
                g_stops.erase(it);
                break;
            }
    }
    return r == Result::Retry ? 1 : r == Result::Failure ? 2 : 0;
}

void JNICALL native_stop(JNIEnv*, jclass, jint job_id)
{
    std::lock_guard<std::mutex> hold(g_stops_lock);
    const auto runs = g_stops.equal_range((int)job_id);
    for (auto it = runs.first; it != runs.second; ++it)
        *it->second = true;
}

} // namespace

namespace android_natives {
// JNI_OnLoad's: false when DilWorkService is not in this APK.
bool register_natives(JNIEnv* env)
{
    jclass const cls = env->FindClass("dil/DilWorkService");
    if (!cls)
    {
        env->ExceptionClear();
        return false;
    }
    static const JNINativeMethod kNatives[] = {
        { "nativeRun", "(Landroid/content/Context;ILjava/lang/String;Ljava/lang/String;)I", (void*)&native_run },
        { "nativeStop", "(I)V", (void*)&native_stop },
    };
    const bool ok = env->RegisterNatives(cls, kNatives, (jint)(sizeof kNatives / sizeof kNatives[0])) == 0;
    if (!ok)
        env->ExceptionClear();
    env->DeleteLocalRef(cls);
    return ok;
}
} // namespace android_natives

namespace backend {

const char* unavailable_reason()
{
    JNIEnv* const env = dil::android::jni_thread();
    if (!env)
        return "no Java VM yet";
    jclass const c = dil_work(env);
    if (!c)
        return "the APK has no dil.DilWork (dil_app(... BACKGROUND_WORK))";
    env->DeleteLocalRef(c);
    return "";
}

bool schedule(const Request& r, const std::string& tag)
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? dil_work(env) : nullptr;
    if (!c)
        return false;
    bool ok = false;
    if (!r.content_uris.empty())
    {
        jmethodID const mc = env->GetStaticMethodID(c, "scheduleOnContent",
            "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;ZJJZZZ)Z");
        if (mc)
        {
            jstring const t = jstr(env, tag), k = jstr(env, r.task), d = jstr(env, r.data);
            jclass const  sc = env->FindClass("java/lang/String");
            jobjectArray  us = env->NewObjectArray((jsize)r.content_uris.size(), sc, nullptr);
            for (size_t i = 0; i < r.content_uris.size(); ++i)
            {
                jstring const u = jstr(env, r.content_uris[i]);
                env->SetObjectArrayElement(us, (jsize)i, u);
                env->DeleteLocalRef(u);
            }
            ok = env->CallStaticBooleanMethod(c, mc, dil::android::context(), t, k, d, us,
                                              (jboolean)r.content_descendants, (jlong)r.content_delay_ms,
                                              (jlong)r.content_max_delay_ms, (jboolean)r.network,
                                              (jboolean)r.unmetered, (jboolean)r.charging) != 0;
            env->DeleteLocalRef(us);
            env->DeleteLocalRef(sc);
            env->DeleteLocalRef(t);
            env->DeleteLocalRef(k);
            env->DeleteLocalRef(d);
        }
        if (failed(env))
            ok = false;
        env->DeleteLocalRef(c);
        if (ok)
            LOGI("scheduled '%s' as '%s' on content changes", r.task.c_str(), tag.c_str());
        return ok;
    }
    jmethodID const m = env->GetStaticMethodID(c, "schedule",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;JJZZZZZ)Z");
    if (m)
    {
        jstring const t = jstr(env, tag), k = jstr(env, r.task), d = jstr(env, r.data);
        ok = env->CallStaticBooleanMethod(c, m, dil::android::context(), t, k, d, (jlong)r.delay_ms,
                                          (jlong)r.period_ms, (jboolean)r.network, (jboolean)r.unmetered,
                                          (jboolean)r.charging, (jboolean)r.idle, (jboolean)r.persisted) != 0;
        env->DeleteLocalRef(t);
        env->DeleteLocalRef(k);
        env->DeleteLocalRef(d);
    }
    if (failed(env))
        ok = false;
    env->DeleteLocalRef(c);
    if (ok)
        LOGI("scheduled '%s' as '%s'", r.task.c_str(), tag.c_str());
    return ok;
}

void cancel(const std::string& tag)
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? dil_work(env) : nullptr;
    if (!c)
        return;
    jmethodID const m = env->GetStaticMethodID(c, "cancel", "(Landroid/content/Context;Ljava/lang/String;)V");
    if (m)
    {
        jstring const t = jstr(env, tag);
        env->CallStaticVoidMethod(c, m, dil::android::context(), t);
        env->DeleteLocalRef(t);
    }
    failed(env);
    env->DeleteLocalRef(c);
}

bool scheduled(const std::string& tag)
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? dil_work(env) : nullptr;
    if (!c)
        return false;
    jmethodID const m = env->GetStaticMethodID(c, "pending", "(Landroid/content/Context;Ljava/lang/String;)Z");
    bool on = false;
    if (m)
    {
        jstring const t = jstr(env, tag);
        on = env->CallStaticBooleanMethod(c, m, dil::android::context(), t) != 0;
        env->DeleteLocalRef(t);
    }
    if (failed(env))
        on = false;
    env->DeleteLocalRef(c);
    return on;
}

int64_t system_download(const SystemDownload& d)
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? dil_work(env) : nullptr;
    if (!c)
        return 0;
    jmethodID const m = env->GetStaticMethodID(c, "systemDownload",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;ZZLjava/lang/String;)J");
    int64_t id = 0;
    if (m)
    {
        jclass const       scls = env->FindClass("java/lang/String");
        jobjectArray const hs   = env->NewObjectArray((jsize)(d.headers.size() * 2), scls, nullptr);
        for (size_t i = 0; i < d.headers.size(); ++i)
        {
            jstring const n = jstr(env, d.headers[i].first), v = jstr(env, d.headers[i].second);
            env->SetObjectArrayElement(hs, (jsize)(i * 2), n);
            env->SetObjectArrayElement(hs, (jsize)(i * 2 + 1), v);
            env->DeleteLocalRef(n);
            env->DeleteLocalRef(v);
        }
        jstring const u = jstr(env, d.url), p = jstr(env, d.path), t = jstr(env, d.title), k = jstr(env, d.on_done_task);
        id = (int64_t)env->CallStaticLongMethod(c, m, dil::android::context(), u, p, t, hs,
                                                (jboolean)d.unmetered_only, (jboolean)d.show_progress, k);
        env->DeleteLocalRef(u);
        env->DeleteLocalRef(p);
        env->DeleteLocalRef(t);
        env->DeleteLocalRef(k);
        env->DeleteLocalRef(hs);
        env->DeleteLocalRef(scls);
    }
    if (failed(env))
        id = 0;
    env->DeleteLocalRef(c);
    if (id >= kAppDownloadBase)
        id = 0;   // not ours to tell apart; never seen in practice (row ids)
    return id;
}

DownloadStatus system_status(int64_t id)
{
    DownloadStatus s;
    s.id              = id;
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? dil_work(env) : nullptr;
    if (!c)
        return s;
    // No JNI call may follow a pending exception: a lookup or call that threw
    // ends it here (failed() below clears it).
    jmethodID const m  = env->GetStaticMethodID(c, "systemStatus", "(Landroid/content/Context;J)[J");
    jmethodID const mp = m && !env->ExceptionCheck()
                             ? env->GetStaticMethodID(c, "systemPath", "(Landroid/content/Context;J)Ljava/lang/String;")
                             : nullptr;
    if (m && mp)
    {
        jlongArray const a = (jlongArray)env->CallStaticObjectMethod(c, m, dil::android::context(), (jlong)id);
        if (a && env->GetArrayLength(a) >= 4)
        {
            jlong v[4];
            env->GetLongArrayRegion(a, 0, 4, v);
            static const DownloadState kStates[] = { DownloadState::Unknown, DownloadState::Queued,
                                                     DownloadState::Running, DownloadState::Paused,
                                                     DownloadState::Done, DownloadState::Failed };
            s.state    = v[0] >= 0 && v[0] <= 5 ? kStates[v[0]] : DownloadState::Unknown;
            s.received = v[1];
            s.total    = v[2] > 0 ? v[2] : -1;
            if (s.state == DownloadState::Failed)
                s.error = "DownloadManager reason " + std::to_string((long long)v[3]);
        }
        if (a)
            env->DeleteLocalRef(a);
        if (env->ExceptionCheck())
        {
            failed(env);
            env->DeleteLocalRef(c);
            return s;
        }
        jstring const p = (jstring)env->CallStaticObjectMethod(c, mp, dil::android::context(), (jlong)id);
        s.path          = cstr(env, p);
        if (p)
            env->DeleteLocalRef(p);
    }
    failed(env);
    env->DeleteLocalRef(c);
    return s;
}

void system_cancel(int64_t id)
{
    JNIEnv* const env = dil::android::jni_thread();
    jclass const  c   = env ? dil_work(env) : nullptr;
    if (!c)
        return;
    jmethodID const m = env->GetStaticMethodID(c, "systemCancel", "(Landroid/content/Context;J)V");
    if (m)
        env->CallStaticVoidMethod(c, m, dil::android::context(), (jlong)id);
    failed(env);
    env->DeleteLocalRef(c);
}

} // namespace backend
} // namespace work
} // namespace dil
