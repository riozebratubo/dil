// DIL platform support: the activity-result bridge's native half (an app
// F5). See dil_android.h ("Activity results") and DilResultActivity.java.
//
// A request is a number, the callback waiting under it, and a start() of the
// Java activity. The activity answers through nativeResult(), on whatever
// thread it is on (the UI thread, or the worker that copied the file); the
// callback goes to the frame thread through dil::post().

#include "dil/support/dil_android.h"
#include "dil/runtime/dil_log.h"

#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_pick.h"

#include <android/log.h>
#include <jni.h>

#include <map>
#include <mutex>

#define DIL_RLOG(...) dil::log_error("dil", __VA_ARGS__)

namespace dil {
namespace android {
namespace {

enum Kind
{
    KindOpen    = 1,
    KindCreate  = 2,
    KindCapture = 3,
    KindTree    = 4,   // the "mimes" array carries the names to skip
    KindOpenMany = 5,  // ACTION_OPEN_DOCUMENT with EXTRA_ALLOW_MULTIPLE: paths and names one a line
};

struct Bridge
{
    std::mutex               lock;
    bool                     tried = false;
    jclass                   cls   = nullptr;   // a global reference
    jmethodID                start = nullptr;
    int                      next  = 1;
    std::map<int, DocDone>   waiting;
};

Bridge& bridge()
{
    static Bridge b;
    return b;
}

std::string utf8(JNIEnv* env, jstring s)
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

void JNICALL native_result(JNIEnv* env, jclass, jint id, jboolean ok, jstring path, jstring name,
                           jstring error)
{
    DocResult r;
    r.ok           = ok == JNI_TRUE;
    r.path         = utf8(env, path);
    r.display_name = utf8(env, name);
    r.error        = utf8(env, error);

    DocDone done;
    {
        Bridge&                     b = bridge();
        std::lock_guard<std::mutex> hold(b.lock);
        auto it = b.waiting.find((int)id);
        if (it == b.waiting.end())
            return;
        done = std::move(it->second);
        b.waiting.erase(it);
    }
    if (done)
        dil::post([done, r]() { done(r); });
}

// The class out of the APK's classes.dex (not DIL's embedded one): through the
// activity's own class loader. Once; false when the app did not link
// RESULT_ACTIVITY.
bool load(JNIEnv* env)
{
    Bridge& b = bridge();
    if (b.tried)
        return b.cls != nullptr;
    b.tried = true;

    ANativeActivity* const act = activity();
    if (!act)
        return false;
    jclass const    act_cls    = env->GetObjectClass(act->clazz);
    jmethodID const get_loader = env->GetMethodID(act_cls, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject const   loader     = env->CallObjectMethod(act->clazz, get_loader);
    env->DeleteLocalRef(act_cls);
    if (failed(env) || !loader)
        return false;
    jclass const    loader_cls = env->GetObjectClass(loader);
    jmethodID const load_class = env->GetMethodID(loader_cls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring const   name       = env->NewStringUTF("dil.DilResultActivity");
    jobject const   cls        = env->CallObjectMethod(loader, load_class, name);
    env->DeleteLocalRef(name);
    env->DeleteLocalRef(loader_cls);
    env->DeleteLocalRef(loader);
    if (failed(env) || !cls)
    {
        DIL_RLOG("activity results: no dil.DilResultActivity (link RESULT_ACTIVITY and declare it)");
        return false;
    }

    static const JNINativeMethod kNatives[] = {
        { "nativeResult", "(IZLjava/lang/String;Ljava/lang/String;Ljava/lang/String;)V", (void*)&native_result },
    };
    jclass const local = static_cast<jclass>(cls);
    if (env->RegisterNatives(local, kNatives, (jint)(sizeof kNatives / sizeof kNatives[0])) != 0 || failed(env))
    {
        DIL_RLOG("activity results: RegisterNatives failed");
        env->DeleteLocalRef(cls);
        return false;
    }
    jmethodID const start = env->GetStaticMethodID(local, "start",
        "(Landroid/app/Activity;IILjava/lang/String;Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;)V");
    jfieldID const ready = env->GetStaticFieldID(local, "sNativeReady", "Z");
    if (failed(env) || !start || !ready)
    {
        DIL_RLOG("activity results: DilResultActivity lacks start or sNativeReady");
        env->DeleteLocalRef(cls);
        return false;
    }
    // From here on a result has somewhere to go.
    env->SetStaticBooleanField(local, ready, JNI_TRUE);
    b.cls   = static_cast<jclass>(env->NewGlobalRef(cls));
    b.start = start;
    env->DeleteLocalRef(cls);
    return true;
}

bool begin(Kind kind, const std::string& path, const std::string& name, const std::vector<std::string>& mimes,
           const std::string& uri, DocDone done)
{
    JNIEnv* const          env = jni_thread();
    ANativeActivity* const act = activity();
    if (!env || !act || !load(env))
        return false;

    Bridge& b  = bridge();
    int     id = 0;
    {
        std::lock_guard<std::mutex> hold(b.lock);
        id = b.next++;
        b.waiting[id] = std::move(done);
    }

    jclass const       str_cls = env->FindClass("java/lang/String");
    jobjectArray const jmimes  = env->NewObjectArray((jsize)mimes.size(), str_cls, nullptr);
    for (size_t i = 0; i < mimes.size(); ++i)
    {
        // Real UTF-8, not modified: for a folder these are the file names to
        // skip, and NewStringUTF aborted a debuggable app (CheckJNI) on one
        // with an emoji in it.
        jstring const m = java_string(env, mimes[i]);
        env->SetObjectArrayElement(jmimes, (jsize)i, m);
        env->DeleteLocalRef(m);
    }
    // A file name the user typed may hold an emoji: real UTF-8, not modified.
    jstring const jpath = java_string(env, path);
    jstring const jname = java_string(env, name);
    jstring const juri  = java_string(env, uri);
    env->CallStaticVoidMethod(b.cls, b.start, act->clazz, (jint)id, (jint)kind, jpath, jname, jmimes, juri);
    const bool ok = !failed(env);
    env->DeleteLocalRef(juri);
    env->DeleteLocalRef(jname);
    env->DeleteLocalRef(jpath);
    env->DeleteLocalRef(jmimes);
    env->DeleteLocalRef(str_cls);
    if (!ok)
    {
        std::lock_guard<std::mutex> hold(b.lock);
        b.waiting.erase(id);
    }
    return ok;
}

platform::PickResult to_pick(const DocResult& r)
{
    platform::PickResult p;
    p.ok    = r.ok;
    p.path  = r.path;
    p.name  = r.display_name;
    p.error = r.error;
    return p;
}

bool hook_open(const platform::OpenRequest& q, platform::PickDone done)
{
    if (q.multiple)
        return open_documents(q.mime_types, [done](const DocResult& r) {
            // One path a line (a name the Java side made safe holds none).
            platform::PickResult p = to_pick(r);
            if (p.ok)
            {
                size_t from = 0;
                while (from <= r.path.size())
                {
                    const size_t nl = r.path.find('\n', from);
                    const std::string one = r.path.substr(from, nl == std::string::npos ? std::string::npos : nl - from);
                    if (!one.empty())
                        p.paths.push_back(one);
                    if (nl == std::string::npos)
                        break;
                    from = nl + 1;
                }
                p.ok   = !p.paths.empty();
                p.path = p.ok ? p.paths.front() : std::string();
                p.name = r.display_name.substr(0, r.display_name.find('\n'));
            }
            done(p);
        });
    return open_document(q.mime_types, q.dest_path,
                         [done](const DocResult& r) { done(to_pick(r)); });
}

bool hook_save(const platform::SaveRequest& q, platform::PickDone done)
{
    // Android's document creator hands back a document, never a path the
    // app could write itself (FileDialog's way): say so, as an answer.
    if (q.source_path.empty())
    {
        platform::PickResult r;
        r.error = "saving on Android needs FileDialog.sourceFile: there is no path to hand out";
        dil::post([done, r]() { done(r); });
        return true;
    }
    return create_document(q.suggested_name, q.mime_type.empty() ? "application/octet-stream" : q.mime_type,
                           q.source_path, [done](const DocResult& r) { done(to_pick(r)); });
}

bool hook_photo(const std::string& path, platform::PickDone done)
{
    return capture_photo(path, [done](const DocResult& r) { done(to_pick(r)); });
}

bool hook_folder(const platform::FolderRequest& q, platform::PickDone done)
{
    return open_document_tree(q.dest_dir, q.skip_names, [done](const DocResult& r) { done(to_pick(r)); });
}

} // namespace

void install_pick_hooks()
{
    platform::set_pick_hooks(&hook_open, &hook_save, &hook_photo);
    platform::set_folder_hook(&hook_folder);
}

bool open_document(const std::vector<std::string>& mime_types, const std::string& dest_path, DocDone done)
{
    return begin(KindOpen, dest_path, "", mime_types, "", std::move(done));
}

bool open_documents(const std::vector<std::string>& mime_types, DocDone done)
{
    return begin(KindOpenMany, "", "", mime_types, "", std::move(done));
}

bool create_document(const std::string& suggested_name, const std::string& mime_type,
                     const std::string& source_path, DocDone done)
{
    return begin(KindCreate, source_path, suggested_name, { mime_type }, "", std::move(done));
}

bool open_document_tree(const std::string& dest_dir, const std::vector<std::string>& skip_names, DocDone done)
{
    // Empty: the Java side picks a folder in the cache.
    return begin(KindTree, dest_dir, "", skip_names, "", std::move(done));
}

bool capture_photo(const std::string& path_under_files_dir, DocDone done)
{
    ANativeActivity* const act = activity();
    if (!act || !act->internalDataPath || path_under_files_dir.empty() ||
        path_under_files_dir.find("..") != std::string::npos)
        return false;
    const std::string uri = content_uri_for(path_under_files_dir);
    if (uri.empty())
        return false;
    std::string abs = act->internalDataPath;
    if (!abs.empty() && abs.back() != '/')
        abs += '/';
    abs += path_under_files_dir;
    return begin(KindCapture, abs, "", {}, uri, std::move(done));
}

} // namespace android
} // namespace dil
