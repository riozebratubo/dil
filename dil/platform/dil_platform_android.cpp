// dil::platform on Android: dil/platform/dil_platform.h over dil::android.
//
// A thin layer on purpose. The JNI lives in dil/support/dil_android.cpp, where
// the rest of it is; this file only gives an app's C++ the name it would use on
// every other platform, so the calls do not need an #ifdef.

#include "dil/platform/dil_platform.h"
#include "dil/platform/dil_system_info.h"

#include <android/native_activity.h>
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/system_properties.h>
#include <sys/utsname.h>

#include "dil/support/dil_android.h"

namespace dil {
namespace platform {

namespace {

// A java.io.File's getAbsolutePath(), as a std::string. Null in, empty out --
// getExternalFilesDir() really can answer null, on a device with no external
// storage mounted.
std::string path_of_file(JNIEnv* env, jobject file)
{
    if (!env || !file)
        return std::string();

    jclass const    cls  = env->GetObjectClass(file);
    jmethodID const get  = env->GetMethodID(cls, "getAbsolutePath", "()Ljava/lang/String;");
    jstring const   jstr = get ? (jstring)env->CallObjectMethod(file, get) : nullptr;

    std::string out;
    if (jstr)
    {
        out = android::utf8_string(env, jstr);   // a path may hold an emoji
        env->DeleteLocalRef(jstr);
    }
    env->DeleteLocalRef(cls);
    return out;
}

// One Context method that answers a File: getCacheDir(), or
// getExternalFilesDir(null), which takes an argument and so is asked for by
// signature rather than by name alone.
std::string context_dir(JNIEnv* env, jobject activity, const char* name, const char* sig, bool takes_arg)
{
    if (!env || !activity)
        return std::string();

    jclass const    cls = env->GetObjectClass(activity);
    jmethodID const m   = env->GetMethodID(cls, name, sig);
    jobject         f   = nullptr;
    if (m)
        f = takes_arg ? env->CallObjectMethod(activity, m, (jstring) nullptr) : env->CallObjectMethod(activity, m);

    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        f = nullptr;
    }

    std::string out = path_of_file(env, f);
    if (f)
        env->DeleteLocalRef(f);
    env->DeleteLocalRef(cls);
    return out;
}

} // namespace

std::string files_dir()
{
    ANativeActivity* const a = android::activity();
    if (!a)
        return android::headless_dir(0);   // a background job's process, or empty
    return a->internalDataPath ? std::string(a->internalDataPath) : std::string();
}

std::string cache_dir()
{
    ANativeActivity* const a = android::activity();
    if (!a)
        return android::headless_dir(1);

    // getCacheDir() needs the JVM; internalDataPath's sibling is what it
    // answers in practice, and is the fallback when there is no env to ask.
    if (JNIEnv* const env = android::jni_thread())
    {
        const std::string cache = context_dir(env, a->clazz, "getCacheDir", "()Ljava/io/File;", false);
        if (!cache.empty())
            return cache;
    }
    const std::string files = files_dir();
    if (files.empty())
        return files;
    // ".../files" -> ".../cache", which is where Android puts it.
    const size_t slash = files.find_last_of('/');
    return slash == std::string::npos ? files + "/cache" : files.substr(0, slash) + "/cache";
}

std::string external_dir()
{
    ANativeActivity* const a = android::activity();
    if (!a)
    {
        const std::string ext = android::headless_dir(2);
        return ext.empty() ? android::headless_dir(0) : ext;
    }
    std::string out = a->externalDataPath ? std::string(a->externalDataPath) : std::string();
    if (out.empty())
        if (JNIEnv* const env = android::jni_thread())
            out = context_dir(env, a->clazz, "getExternalFilesDir", "(Ljava/lang/String;)Ljava/io/File;", true);
    return out.empty() ? files_dir() : out;
}

std::string app_id() { return android::package_id(); }

// An Android app is started by an intent, not with arguments.
std::vector<std::string> arguments() { return {}; }

// The manifest names the package; nothing on a phone overrides it.
void set_app_id(const std::string&) {}

std::string system_locale() { return android::locale(); }

void set_locale_hook(void (*hook)(const std::string& locale)) { android::set_locale_hook(hook); }

std::vector<std::string> system_locales() { return android::locales(); }

void add_locale_listener(void (*fn)()) { android::add_locale_listener(fn); }

// The configuration change tells the Android host; nothing calls this here.
void locale_changed() {}

bool share_file(const std::string& path_under_files_dir, const std::string& mime_type, const std::string& title)
{
    return android::share_file(path_under_files_dir, mime_type, title);
}

bool share_text(const std::string& text, const std::string& title)
{
    return android::share_items(text, {}, "text/plain", title);
}

bool share_files(const std::vector<std::string>& paths_under_files_dir, const std::string& mime_type,
                 const std::string& text, const std::string& title)
{
    return android::share_items(text, paths_under_files_dir, mime_type, title);
}

namespace {
void (*g_open_hook)(const std::string&) = nullptr;
} // namespace

// Android hands a file to the app as an intent, which no host code reads yet.
void set_open_file_hook(void (*hook)(const std::string& path)) { g_open_hook = hook; }
void deliver_open_file(const std::string& path)
{
    if (g_open_hook)
        g_open_hook(path);
}

void request_permissions(const std::vector<std::string>& names, std::function<void(bool all_granted)> done)
{
    android::request_permissions(names, std::move(done));
}

//-----------------------------------------------------------------------------
// Dil.platform.* -- the system's name, version, device (dil_screen.h)
//-----------------------------------------------------------------------------

namespace {

// A system property: what android.os.Build reads its fields from, so this
// needs no JNI and works in a headless worker as well.
std::string property(const char* name)
{
    char buf[PROP_VALUE_MAX] = {};
    const int n = __system_property_get(name, buf);
    return n > 0 ? std::string(buf, (size_t)n) : std::string();
}

void fill_system(SystemInfo& s)
{
    s.version      = property("ro.build.version.release");        // "14"
    s.api_level    = atoi(property("ro.build.version.sdk").c_str()); // 34
    s.model        = property("ro.product.model");                 // "Pixel 8"
    s.manufacturer = property("ro.product.manufacturer");          // "Google"
    s.name         = "Android" + (s.version.empty() ? std::string() : " " + s.version);
    // The device's processor: a 32-bit build on a 64-bit phone says armv8l.
    struct utsname u;
    if (uname(&u) == 0)
    {
        s.host_name   = u.nodename;   // "localhost"
        const char* m = u.machine;
        s.arch = strcmp(m, "aarch64") == 0 || strncmp(m, "armv8", 5) == 0 ? "arm64"
               : strncmp(m, "arm", 3) == 0 ? "arm" : strcmp(m, "x86_64") == 0 ? "x86_64"
               : (m[0] == 'i' && strcmp(m + 2, "86") == 0) ? "i386" : m;
    }
}

} // namespace

const SystemInfo& system_info()
{
    return system_info_from(&fill_system);
}

Power power()
{
    Power   p;
    JNIEnv* env = android::jni_thread();
    jobject ctx = android::context();
    if (!env || !ctx || env->PushLocalFrame(16) != 0)
        return p;
    // registerReceiver(null, filter) hands back the sticky broadcast itself.
    jclass    filter_cls = env->FindClass("android/content/IntentFilter");
    jmethodID filter_new = filter_cls ? env->GetMethodID(filter_cls, "<init>", "(Ljava/lang/String;)V") : nullptr;
    jobject   filter     = filter_new ? env->NewObject(filter_cls, filter_new,
                                                       env->NewStringUTF("android.intent.action.BATTERY_CHANGED"))
                                      : nullptr;
    jmethodID reg = filter ? env->GetMethodID(env->GetObjectClass(ctx), "registerReceiver",
                                              "(Landroid/content/BroadcastReceiver;Landroid/content/IntentFilter;)Landroid/content/Intent;")
                           : nullptr;
    jobject intent = reg ? env->CallObjectMethod(ctx, reg, (jobject) nullptr, filter) : nullptr;
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        intent = nullptr;
    }
    if (intent)
    {
        jmethodID get = env->GetMethodID(env->GetObjectClass(intent), "getIntExtra", "(Ljava/lang/String;I)I");
        auto      extra = [&](const char* name) { return env->CallIntMethod(intent, get, env->NewStringUTF(name), -1); };
        const int plugged = extra("plugged");   // BatteryManager.EXTRA_PLUGGED: 0 on battery
        const int level   = extra("level");
        const int scale   = extra("scale");
        if (!env->ExceptionCheck() && plugged >= 0)
        {
            p.known   = true;
            p.plugged = plugged > 0;
            p.level   = level >= 0 && scale > 0 ? level * 100 / scale : -1;
        }
        env->ExceptionClear();
    }
    env->PopLocalFrame(nullptr);
    return p;
}

} // namespace platform
} // namespace dil
