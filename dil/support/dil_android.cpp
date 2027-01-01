#include "dil/support/dil_android.h"
#include "dil/runtime/dil_log.h"

#include "dil/runtime/dil_a11y.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_settings.h"
#include "dil/runtime/dil_screen.h"

#include <android/asset_manager.h>
#include <android/configuration.h>
#include <android/log.h>
#include <android/looper.h>
#include <android/window.h>
#include <ctype.h>
#include <dirent.h>
#include <algorithm>
#include <string>
#include <vector>
#include <fcntl.h>
#include <jni.h>
#include <pthread.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <time.h>
#include <chrono>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>
#include <vector>


#define DIL_LOGE(...) dil::log_error("dil", __VA_ARGS__)
#define DIL_LOGI(...) dil::log_info("dil", __VA_ARGS__)

namespace dil {
namespace android {
namespace {

struct State
{
    ANativeActivity* activity            = nullptr;
    JNIEnv*          env                 = nullptr;
    Insets           insets{};
    int              countdown           = 0;
    bool             overridden          = false;
    bool             immersive           = false;
    bool             hide_navigation     = false;   // dil::platform::set_hide_navigation()
    int              light_bars          = -1;      // set_light_system_bars(): -1 not said yet
    bool             keep_awake_wanted   = false;   // what the screen asked for
    bool             keep_awake_active   = false;   // what the window flag is actually set to
};

// Every member is constant-initialisable, so this needs no guard variable and
// no .init_array entry -- which matters under -fno-threadsafe-statics.
State g_state;

// The render thread is not the thread the JVM knows about, so it has to attach
// itself. Attaching twice from the same thread is harmless and returns the same
// env, so this does not need to coordinate with any JNI the app does elsewhere.
JNIEnv* jni()
{
    if (!g_state.activity)
        return nullptr;
    if (!g_state.env &&
        g_state.activity->vm->AttachCurrentThread(&g_state.env, nullptr) != JNI_OK)
    {
        DIL_LOGE("AttachCurrentThread failed");
        g_state.env = nullptr;
    }
    return g_state.env;
}

// The VM, kept apart from the activity: a worker thread that is still
// attaching or detaching itself while the activity goes away needs it, and
// detach() clears the activity. The VM itself lives as long as the process.
JavaVM* g_vm = nullptr;

// The key exists only so that its destructor runs: a thread that ends while
// attached to the VM aborts the process, so every thread jni_thread()
// attached has to detach itself on the way out. pthread_key_create's
// destructor is the one hook that fires for a std::thread ending, and unlike a
// thread_local with a non-trivial destructor it needs no __cxa_thread_atexit
// and no guard variable.
pthread_key_t  g_attach_key;
pthread_once_t g_attach_once = PTHREAD_ONCE_INIT;

void detach_this_thread(void*)
{
    if (g_vm)
        g_vm->DetachCurrentThread();
}

void make_attach_key() { pthread_key_create(&g_attach_key, &detach_this_thread); }

// What dil::clipboard and dil::url call into. Defined with the
// clipboard's own JNI, further down.
bool clipboard_read_hook(std::string& out);
void clipboard_write_hook(const char* text);
bool open_url_hook(const char* url);

// What dil::platform calls into. Defined with immersive/keep-awake, just
// below -- these two need nothing forward of that point, but the mapping from
// dil::platform's plain bool to this file's own set_immersive()/
// set_keep_awake() is one line each, easiest kept beside attach().
void platform_set_full_screen_hook(bool on);
void platform_set_keep_awake_hook(bool on);
void platform_set_edge_to_edge_hook(bool on);
void platform_set_hide_navigation_hook(bool on);
void post_ui();
void install_ui_callbacks(ANativeActivity* activity);
// An Automatic drag going out: defined with the input method
// bridge, whose dex carries it.
bool drag_out_hook(const dil::DragOut& out);

// Runtime permission requests: defined with has_permission(), further down.
// The first is the main thread's half (the send), the second the frame
// thread's (the answer, read back as the app comes and goes).
void send_pending_permissions(JNIEnv* env);
void permissions_on_lifecycle(bool active, bool became_active);
bool platform_has_permission_hook(const char* name);
void platform_request_permissions_hook(const std::string* names, int count);

} // namespace

// The IME bridge's editor, forgotten by attach(): defined with the bridge.
void ime_forget_target();

namespace {
// Held with a reference of its own (ALooper_acquire): wake() is called from
// worker threads -- the network's reachability poll among them -- at any time,
// and a looper borrowed with ALooper_forThread() alone dies with the thread
// that drew for an activity torn down before the next one attached. Waking
// that one aborted the process ("Could not write wake signal to fd -1",
// found in A7). A held looper whose thread is gone still takes the write.
ALooper*          g_looper = nullptr;
std::mutex        g_looper_lock;   // wake() against attach() swapping it
std::atomic<bool> g_woken{ false };

// Until when (CLOCK_MONOTONIC ms) poll() re-reads the insets every frame and
// keeps frames coming: the bars slide in or out a while after the flags that
// asked for it, and hiding the navigation bar alone (no FULLSCREEN, the window
// already edge to edge) resizes nothing, so no APP_CMD says the insets moved.
// Without it an idle screen kept the navigation bar's band empty until
// something else drew 30 frames (a scroll).
std::atomic<int64_t> g_insets_settle_until{ 0 };

int64_t monotonic_ms()
{
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// Where the app carries DIL's dex, the decor view says when its insets change
// (DilInputView.watchInsets(), started by start_insets_watch() the first time
// the bars are changed) and the settle window above is not needed: 0 not tried
// yet, 1 listening, -1 not available (no dex), so the window it is.
int               g_insets_watch = 0;
std::atomic<bool> g_insets_dirty{ false };   // the listener spoke; read them next frame
} // namespace

// Defined with the input method bridge, whose dex and class it uses.
bool start_insets_watch();

void wake()
{
    g_woken.store(true, std::memory_order_release);
    std::lock_guard<std::mutex> hold(g_looper_lock);
    if (g_looper)
        ALooper_wake(g_looper);
}

// DilInputView.nativeInsets(), on the UI thread.
void insets_changed()
{
    g_insets_dirty.store(true, std::memory_order_release);
    wake();
}

bool take_wake() { return g_woken.exchange(false, std::memory_order_acq_rel); }

void attach(ANativeActivity* activity)
{
    g_state.activity  = activity;
    g_state.countdown = 0;   // query on the next poll()
    // A JNIEnv belongs to one thread. A new activity in a process that
    // already ran one draws on a new thread, which attaches itself on its
    // first jni(); the old thread's env is dead once that thread ends.
    g_state.env       = nullptr;
    // And the editor the input method last served was the old screen's.
    ime_forget_target();
    g_vm              = activity ? activity->vm : nullptr;

    // The looper of the thread that draws, which wake() pokes
    // from whatever thread finished something the next frame should take.
    {
        ALooper* now = ALooper_forThread();
        if (now)
            ALooper_acquire(now);
        std::lock_guard<std::mutex> hold(g_looper_lock);
        if (g_looper)
            ALooper_release(g_looper);
        g_looper = now;
    }
    dil::set_wake_hook(&wake);
    dil::set_drag_out_host(&drag_out_hook);

    // Clipboard.text, Clipboard.setText() and
    // Dil.openUrlExternally() reach the system through these; the density,
    // font scale and dark mode are read now so the first frame has them.
    dil::clipboard::set_hooks(&clipboard_read_hook, &clipboard_write_hook);
    dil::url::set_open_hook(&open_url_hook);
    dil::platform::set_hooks(&platform_set_full_screen_hook, &platform_set_keep_awake_hook);
    dil::platform::set_edge_to_edge_hook(&platform_set_edge_to_edge_hook);
    dil::platform::set_hide_navigation_hook(&platform_set_hide_navigation_hook);
    dil::platform::set_vibrate_hook(&vibrate);
    dil::platform::set_vibrate_pattern_hooks(&vibrate_pattern, &stop_vibration);
    dil::platform::set_permission_hooks(&platform_has_permission_hook,
                                        &platform_request_permissions_hook);
    // Pickers and the camera (dil_pick.h), through DilResultActivity when the
    // app linked it; without it each call answers false.
    install_pick_hooks();
    // The window-level requests (immersive, cutout) are made on the main
    // thread: the first main-thread callback this activity gets sets that up,
    // and applies whatever was asked for so far -- a new activity included.
    install_ui_callbacks(activity);
    config_changed();
}

void detach()
{
    g_state.activity = nullptr;
    g_state.env      = nullptr;
}

ANativeActivity* activity() { return g_state.activity; }

namespace {
// attach_headless()'s: set once, under the lock, and only read after.
std::mutex  g_headless_lock;
// A global reference, published last (release) by attach_headless(), once the
// SDK level, directories and package name are in: context() and jni_thread()
// read it with no lock, and a thread that saw it earlier read them empty.
std::atomic<jobject> g_headless_context{ nullptr };
int         g_headless_sdk     = 0;
std::string g_headless_dirs[3];             // files, cache, external
std::string g_headless_package;

void (*g_resume_hooks[8])() = {};

// A Context's File-returning method, as an absolute path.
std::string context_file(JNIEnv* env, jobject ctx, const char* name, const char* sig, bool takes_arg)
{
    jclass const    cls = env->GetObjectClass(ctx);
    jmethodID const m   = env->GetMethodID(cls, name, sig);
    jobject const   f   = !m ? nullptr : takes_arg ? env->CallObjectMethod(ctx, m, (jstring) nullptr)
                                                   : env->CallObjectMethod(ctx, m);
    env->DeleteLocalRef(cls);
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        return {};
    }
    if (!f)
        return {};
    jclass const    fcls = env->GetObjectClass(f);
    jmethodID const abs  = env->GetMethodID(fcls, "getAbsolutePath", "()Ljava/lang/String;");
    jstring const   s    = (jstring)env->CallObjectMethod(f, abs);
    std::string     out;
    if (s && !env->ExceptionCheck())
    {
        out = android::utf8_string(env, s);   // a path may hold an emoji
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    if (s) env->DeleteLocalRef(s);
    env->DeleteLocalRef(fcls);
    env->DeleteLocalRef(f);
    return out;
}
} // namespace

void attach_headless(JavaVM* vm, JNIEnv* env, jobject ctx)
{
    if (!vm || !env || !ctx)
        return;
    std::lock_guard<std::mutex> hold(g_headless_lock);
    if (!g_vm)
        g_vm = vm;
    if (g_headless_context.load(std::memory_order_acquire))
        return;
    jobject const global = env->NewGlobalRef(ctx);

    jclass const    ver = env->FindClass("android/os/Build$VERSION");
    jfieldID const  sdk = ver ? env->GetStaticFieldID(ver, "SDK_INT", "I") : nullptr;
    g_headless_sdk      = sdk ? env->GetStaticIntField(ver, sdk) : 0;
    if (ver) env->DeleteLocalRef(ver);
    if (env->ExceptionCheck()) env->ExceptionClear();

    g_headless_dirs[0] = context_file(env, ctx, "getFilesDir", "()Ljava/io/File;", false);
    g_headless_dirs[1] = context_file(env, ctx, "getCacheDir", "()Ljava/io/File;", false);
    g_headless_dirs[2] = context_file(env, ctx, "getExternalFilesDir", "(Ljava/lang/String;)Ljava/io/File;", true);

    jclass const    cls = env->GetObjectClass(ctx);
    jmethodID const pkg = env->GetMethodID(cls, "getPackageName", "()Ljava/lang/String;");
    jstring const   js  = pkg ? (jstring)env->CallObjectMethod(ctx, pkg) : nullptr;
    if (js && !env->ExceptionCheck())
    {
        const char* c      = env->GetStringUTFChars(js, nullptr);
        g_headless_package = c ? c : "";
        env->ReleaseStringUTFChars(js, c);
        env->DeleteLocalRef(js);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    g_headless_context.store(global, std::memory_order_release);
    DIL_LOGI("headless: attached (sdk %d, %s)", g_headless_sdk, g_headless_package.c_str());
}

jobject context()
{
    if (g_state.activity)
        return g_state.activity->clazz;
    return g_headless_context.load(std::memory_order_acquire);
}

int sdk_version()
{
    if (g_state.activity)
        return g_state.activity->sdkVersion;
    return g_headless_sdk;
}

std::string headless_dir(int which)
{
    if (which < 0 || which > 2)
        return {};
    std::lock_guard<std::mutex> hold(g_headless_lock);
    return g_headless_dirs[which];
}

static jclass app_class_lookup(JNIEnv* env, jobject ctx, const char* dotted_name, bool* absent);

jclass app_class(JNIEnv* env, const char* dotted_name)
{
    jobject const ctx = context();
    if (!env || !ctx || !dotted_name)
        return nullptr;

    // Looked up once per name (a class of the APK does not change while the
    // process lives): the notify, alarm, push and work helpers each asked the
    // class loader again on every call. A class the loader does not have is
    // remembered too, as null -- it threw ClassNotFoundException each time.
    static std::mutex                                  s_lock;
    static std::vector<std::pair<std::string, jclass>> s_known;
    {
        std::lock_guard<std::mutex> hold(s_lock);
        for (const auto& k : s_known)
            if (k.first == dotted_name)
                return k.second ? (jclass)env->NewLocalRef(k.second) : nullptr;
    }
    bool           absent = false;
    jclass const   found  = app_class_lookup(env, ctx, dotted_name, &absent);
    if (found || absent)
    {
        jclass const keep = found ? (jclass)env->NewGlobalRef(found) : nullptr;
        std::lock_guard<std::mutex> hold(s_lock);
        bool have = false;
        for (const auto& k : s_known)
            have = have || k.first == dotted_name;
        if (!have)
            s_known.emplace_back(dotted_name, keep);
        else if (keep)
            env->DeleteGlobalRef(keep);
    }
    return found;
}

// The class loader's answer. `*absent` is set when it said there is no such
// class (so that is worth remembering), not when it could not be asked.
static jclass app_class_lookup(JNIEnv* env, jobject ctx, const char* dotted_name, bool* absent)
{
    jclass const    ccls   = env->GetObjectClass(ctx);
    jmethodID const getcl  = env->GetMethodID(ccls, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject const   loader = getcl ? env->CallObjectMethod(ctx, getcl) : nullptr;
    env->DeleteLocalRef(ccls);
    if (!loader || env->ExceptionCheck())
    {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    jclass const    lcls = env->GetObjectClass(loader);
    jmethodID const load = env->GetMethodID(lcls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring const   name = env->NewStringUTF(dotted_name);
    jclass const    out  = (jclass)env->CallObjectMethod(loader, load, name);
    env->DeleteLocalRef(name);
    env->DeleteLocalRef(lcls);
    env->DeleteLocalRef(loader);
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        *absent = true;   // ClassNotFoundException
        return nullptr;
    }
    return out;
}

void add_resume_hook(void (*hook)())
{
    for (auto& h : g_resume_hooks)
    {
        if (h == hook)
            return;
        if (!h)
        {
            h = hook;
            return;
        }
    }
    DIL_LOGE("add_resume_hook: no room for another hook");
}

JNIEnv* jni_thread()
{
    JavaVM* const vm = g_vm;
    if (!vm || (!g_state.activity && !g_headless_context.load(std::memory_order_acquire)))
        return nullptr;

    JNIEnv* env = nullptr;
    if (vm->GetEnv((void**)&env, JNI_VERSION_1_6) == JNI_OK && env)
        return env;   // already attached: the frame thread, or one asking twice

    if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK)
    {
        DIL_LOGE("AttachCurrentThread failed on a worker thread");
        return nullptr;
    }

    // Remember that this thread owes a DetachCurrentThread. The value is only
    // ever tested against null; what matters is that the key's destructor runs
    // when the thread ends.
    pthread_once(&g_attach_once, &make_attach_key);
    pthread_setspecific(g_attach_key, (void*)1);
    return env;
}

Insets insets()
{
    return g_state.insets;
}

namespace {
std::atomic<int> g_keyboard{ 0 };
} // namespace

void set_keyboard(int px)
{
    if (px < 0)
        px = 0;
    if (g_keyboard.exchange(px, std::memory_order_acq_rel) != px)
        wake();   // the next frame lays out in what is left
}

int keyboard()
{
    return g_keyboard.load(std::memory_order_acquire);
}

void set_insets(int left, int top, int right, int bottom)
{
    g_state.insets     = { left, top, right, bottom };
    g_state.overridden = true;
}

// Ask the platform where the system bars are.
//
// The window is edge-to-edge: ANativeWindow is the whole display, and the
// surface DIL draws into is just the window, so without this a layout runs
// underneath the navigation bar and the camera cutout.
//
// There is no NDK entry point for insets, so this is JNI against framework
// classes -- which is still no Java source and still no classes.dex.
//
//   decorView.getRootWindowInsets()
//       API 30+  .getInsets(systemBars() | displayCutout())  -> Insets
//       older    .getSystemWindowInsetLeft() and friends
void refresh_insets()
{
    JNIEnv* env = jni();
    if (!env)
        return;

    jobject   activity   = g_state.activity->clazz;
    jclass    act_cls    = env->GetObjectClass(activity);
    jmethodID get_window = env->GetMethodID(act_cls, "getWindow", "()Landroid/view/Window;");
    jobject   window     = get_window ? env->CallObjectMethod(activity, get_window) : nullptr;
    env->DeleteLocalRef(act_cls);
    if (!window)
    {
        if (env->ExceptionCheck())
            env->ExceptionClear();   // no JNI call may follow a pending one
        return;
    }

    jclass    win_cls   = env->GetObjectClass(window);
    jmethodID get_decor = env->GetMethodID(win_cls, "getDecorView", "()Landroid/view/View;");
    jobject   decor     = get_decor ? env->CallObjectMethod(window, get_decor) : nullptr;
    env->DeleteLocalRef(win_cls);
    env->DeleteLocalRef(window);
    if (!decor)
    {
        if (env->ExceptionCheck())
            env->ExceptionClear();
        return;
    }

    jclass    view_cls = env->GetObjectClass(decor);
    jmethodID get_riw  = env->GetMethodID(view_cls, "getRootWindowInsets",
                                          "()Landroid/view/WindowInsets;");
    jobject   wi       = get_riw ? env->CallObjectMethod(decor, get_riw) : nullptr;
    env->DeleteLocalRef(view_cls);
    env->DeleteLocalRef(decor);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    if (!wi)
        return;   // the decor view is not attached yet; poll() will try again

    jclass wi_cls = env->GetObjectClass(wi);
    int    l = 0, t = 0, r = 0, b = 0;
    bool   got = false;

    // API 30+. systemBars() covers the status and navigation bars but NOT the
    // display cutout, and on an edge-to-edge window a punch-hole camera will
    // happily sit on top of content. Ask for both.
    if (jclass type_cls = env->FindClass("android/view/WindowInsets$Type"))
    {
        jmethodID system_bars = env->GetStaticMethodID(type_cls, "systemBars", "()I");
        jmethodID cutout      = env->GetStaticMethodID(type_cls, "displayCutout", "()I");
        jmethodID get_insets  = env->GetMethodID(wi_cls, "getInsets",
                                                 "(I)Landroid/graphics/Insets;");
        if (system_bars && get_insets)
        {
            jint mask = env->CallStaticIntMethod(type_cls, system_bars);
            if (cutout)
                mask |= env->CallStaticIntMethod(type_cls, cutout);

            if (jobject ins = env->CallObjectMethod(wi, get_insets, mask))
            {
                jclass ins_cls = env->GetObjectClass(ins);
                l = env->GetIntField(ins, env->GetFieldID(ins_cls, "left",   "I"));
                t = env->GetIntField(ins, env->GetFieldID(ins_cls, "top",    "I"));
                r = env->GetIntField(ins, env->GetFieldID(ins_cls, "right",  "I"));
                b = env->GetIntField(ins, env->GetFieldID(ins_cls, "bottom", "I"));
                got = true;
                env->DeleteLocalRef(ins_cls);
                env->DeleteLocalRef(ins);
            }
        }
        env->DeleteLocalRef(type_cls);
    }
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();   // pre-30: WindowInsets$Type does not exist
        got = false;
    }

    if (!got)
    {
        const struct { const char* name; int* out; } legacy[] = {
            { "getSystemWindowInsetLeft",   &l },
            { "getSystemWindowInsetTop",    &t },
            { "getSystemWindowInsetRight",  &r },
            { "getSystemWindowInsetBottom", &b },
        };
        for (const auto& e : legacy)
            if (jmethodID m = env->GetMethodID(wi_cls, e.name, "()I"))
                *e.out = env->CallIntMethod(wi, m);

        if (env->ExceptionCheck())
        {
            env->ExceptionClear();
            l = t = r = b = 0;
        }
    }

    env->DeleteLocalRef(wi_cls);
    env->DeleteLocalRef(wi);

    if (l != g_state.insets.left || t != g_state.insets.top ||
        r != g_state.insets.right || b != g_state.insets.bottom)
    {
        DIL_LOGI("insets l=%d t=%d r=%d b=%d", l, t, r, b);
        g_state.insets = { l, t, r, b };
        wake();   // the next frame lays out in the new safe area
    }
}

//-----------------------------------------------------------------------------
// Immersive fullscreen and keep-awake
//-----------------------------------------------------------------------------

namespace {

// View.SYSTEM_UI_FLAG_*, the combination Android's own "immersive full-screen
// mode" guide recommends: LAYOUT_STABLE | LAYOUT_HIDE_NAVIGATION |
// LAYOUT_FULLSCREEN | HIDE_NAVIGATION | FULLSCREEN | IMMERSIVE_STICKY.
constexpr jint kImmersiveFlags = 0x00000100 | 0x00000200 | 0x00000400 |
                                  0x00000002 | 0x00000004 | 0x00001000;

// Plain SYSTEM_UI_FLAG_VISIBLE (0): not the LAYOUT_STABLE-only flag some
// samples leave behind, since that would still report the old, bars-hidden
// insets for a frame after the bars are actually back.
constexpr jint kVisibleFlags = 0;

// The navigation bar alone (dil::platform::set_hide_navigation): the immersive
// set without FULLSCREEN and LAYOUT_FULLSCREEN, so the status bar stays.
constexpr jint kHideNavigationFlags = 0x00000100 | 0x00000200 | 0x00000002 | 0x00001000;

// SYSTEM_UI_FLAG_LIGHT_STATUS_BAR (API 23) and _LIGHT_NAVIGATION_BAR (API 26):
// dark icons, for a light app. Part of every setSystemUiVisibility() call, which
// replaces the whole set; from API 30 the insets controller says it instead.
jint light_bar_flags()
{
    if (g_state.light_bars != 1)
        return 0;
    const int sdk = g_state.activity ? g_state.activity->sdkVersion : 0;
    return (sdk >= 23 ? 0x00002000 : 0) | (sdk >= 26 ? 0x00000010 : 0);
}

void apply_system_ui_visibility(JNIEnv* env, jint flags, bool changed)
{
    if (!env || !g_state.activity)
        return;
    flags |= light_bar_flags();

    jobject   activity = g_state.activity->clazz;
    jclass    act_cls  = env->GetObjectClass(activity);
    jmethodID get_win  = env->GetMethodID(act_cls, "getWindow", "()Landroid/view/Window;");
    jobject   window   = get_win ? env->CallObjectMethod(activity, get_win) : nullptr;
    env->DeleteLocalRef(act_cls);
    if (!window || env->ExceptionCheck())
    {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }

    jclass    win_cls   = env->GetObjectClass(window);
    jmethodID get_decor = env->GetMethodID(win_cls, "getDecorView", "()Landroid/view/View;");
    jobject   decor     = get_decor ? env->CallObjectMethod(window, get_decor) : nullptr;
    env->DeleteLocalRef(win_cls);
    env->DeleteLocalRef(window);
    if (!decor || env->ExceptionCheck())
    {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }

    jclass    view_cls = env->GetObjectClass(decor);
    jmethodID set_vis  = env->GetMethodID(view_cls, "setSystemUiVisibility", "(I)V");
    if (set_vis)
        env->CallVoidMethod(decor, set_vis, flags);
    // Leaving full screen, the window kept the old flags -- the bars stayed hidden -- until
    // something else laid it out (Android 14, rdil R10): the pass is asked for.
    if (changed && !env->ExceptionCheck())
        if (jmethodID const apply = env->GetMethodID(view_cls, "requestApplyInsets", "()V"))
            env->CallVoidMethod(decor, apply);
    env->DeleteLocalRef(view_cls);
    env->DeleteLocalRef(decor);
    if (env->ExceptionCheck())
    {
        // Said once, not every poll: a refusal here is otherwise invisible.
        static bool said = false;
        if (!said)
        {
            said = true;
            DIL_LOGE("setSystemUiVisibility(0x%x) threw:", (unsigned)flags);
            env->ExceptionDescribe();
        }
        env->ExceptionClear();
    }
}

} // namespace

void set_immersive(bool on)
{
    g_state.immersive = on;
    post_ui();
}

bool immersive() { return g_state.immersive; }

void set_light_system_bars(bool light)
{
    const int want = light ? 1 : 0;
    if (g_state.light_bars == want)
        return;
    g_state.light_bars = want;
    post_ui();
}

namespace {

// API 30 and later: WindowInsetsController.setSystemBarsAppearance(), as is done by
// the insets controller's colour hints
// do it. Once an app has said it here, the old LIGHT_* flags no longer count.
void apply_bar_appearance(JNIEnv* env, bool light)
{
    if (!env || !g_state.activity || g_state.activity->sdkVersion < 30)
        return;

    jobject   activity = g_state.activity->clazz;
    jclass    act_cls  = env->GetObjectClass(activity);
    jmethodID get_win  = env->GetMethodID(act_cls, "getWindow", "()Landroid/view/Window;");
    jobject   window   = get_win ? env->CallObjectMethod(activity, get_win) : nullptr;
    env->DeleteLocalRef(act_cls);
    if (!window || env->ExceptionCheck())
    {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }

    jclass    win_cls  = env->GetObjectClass(window);
    jmethodID get_ctl  = env->GetMethodID(win_cls, "getInsetsController",
                                          "()Landroid/view/WindowInsetsController;");
    jobject   ctl      = get_ctl ? env->CallObjectMethod(window, get_ctl) : nullptr;
    env->DeleteLocalRef(win_cls);
    env->DeleteLocalRef(window);
    if (ctl && !env->ExceptionCheck())
    {
        // APPEARANCE_LIGHT_STATUS_BARS (8) | APPEARANCE_LIGHT_NAVIGATION_BARS (16)
        constexpr jint mask = 0x8 | 0x10;
        jclass    ctl_cls = env->GetObjectClass(ctl);
        jmethodID set_app = env->GetMethodID(ctl_cls, "setSystemBarsAppearance", "(II)V");
        if (set_app)
            env->CallVoidMethod(ctl, set_app, light ? mask : 0, mask);
        env->DeleteLocalRef(ctl_cls);
    }
    if (env->ExceptionCheck())
    {
        DIL_LOGE("setSystemBarsAppearance could not be set:");
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
    if (ctl) env->DeleteLocalRef(ctl);
}

} // namespace

namespace {

// Edge to edge (dil::platform::set_edge_to_edge): lets the window draw into a
// camera cutout on the short edges -- WindowManager.LayoutParams.
// layoutInDisplayCutoutMode = SHORT_EDGES (1), API 28 and later; DEFAULT (0)
// when turned off. Below 28 there is no such field and nothing to do: the
// window already reaches the top of a display without a cutout.
void apply_cutout_mode(JNIEnv* env, bool edge_to_edge)
{
    if (!env || !g_state.activity)
        return;

    jobject   activity = g_state.activity->clazz;
    jclass    act_cls  = env->GetObjectClass(activity);
    jmethodID get_win  = env->GetMethodID(act_cls, "getWindow", "()Landroid/view/Window;");
    jobject   window   = get_win ? env->CallObjectMethod(activity, get_win) : nullptr;
    env->DeleteLocalRef(act_cls);
    if (!window || env->ExceptionCheck())
    {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }

    jclass    win_cls  = env->GetObjectClass(window);
    jmethodID get_attr = env->GetMethodID(win_cls, "getAttributes",
                                          "()Landroid/view/WindowManager$LayoutParams;");
    jmethodID set_attr = env->GetMethodID(win_cls, "setAttributes",
                                          "(Landroid/view/WindowManager$LayoutParams;)V");
    jobject   attrs    = get_attr ? env->CallObjectMethod(window, get_attr) : nullptr;
    if (attrs && !env->ExceptionCheck())
    {
        jclass   lp_cls = env->GetObjectClass(attrs);
        jfieldID mode   = env->GetFieldID(lp_cls, "layoutInDisplayCutoutMode", "I");
        if (mode && !env->ExceptionCheck())
        {
            const jint want = edge_to_edge ? 1 : 0;
            if (env->GetIntField(attrs, mode) != want)
            {
                env->SetIntField(attrs, mode, want);
                if (set_attr)
                    env->CallVoidMethod(window, set_attr, attrs);
            }
        }
        env->DeleteLocalRef(lp_cls);
    }
    if (env->ExceptionCheck())
    {
        DIL_LOGE("layoutInDisplayCutoutMode could not be set:");
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
    if (attrs) env->DeleteLocalRef(attrs);
    env->DeleteLocalRef(win_cls);
    env->DeleteLocalRef(window);
}

// WindowManager.LayoutParams.flags of the activity's window, 0 when it cannot
// be read.
jint window_flags(JNIEnv* env)
{
    if (!env || !g_state.activity)
        return 0;
    jint      flags    = 0;
    jobject   activity = g_state.activity->clazz;
    jclass    act_cls  = env->GetObjectClass(activity);
    jmethodID get_win  = env->GetMethodID(act_cls, "getWindow", "()Landroid/view/Window;");
    jobject   window   = get_win ? env->CallObjectMethod(activity, get_win) : nullptr;
    env->DeleteLocalRef(act_cls);
    if (window && !env->ExceptionCheck())
    {
        jclass    win_cls  = env->GetObjectClass(window);
        jmethodID get_attr = env->GetMethodID(win_cls, "getAttributes",
                                              "()Landroid/view/WindowManager$LayoutParams;");
        jobject   attrs    = get_attr ? env->CallObjectMethod(window, get_attr) : nullptr;
        if (attrs && !env->ExceptionCheck())
        {
            jclass   lp_cls = env->GetObjectClass(attrs);
            jfieldID f      = env->GetFieldID(lp_cls, "flags", "I");
            if (f && !env->ExceptionCheck())
                flags = env->GetIntField(attrs, f);
            env->DeleteLocalRef(lp_cls);
        }
        if (attrs) env->DeleteLocalRef(attrs);
        env->DeleteLocalRef(win_cls);
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    if (window) env->DeleteLocalRef(window);
    return flags;
}

void platform_set_edge_to_edge_hook(bool) { post_ui(); }

void platform_set_hide_navigation_hook(bool on)
{
    g_state.hide_navigation = on;
    post_ui();
}

//-----------------------------------------------------------------------------
// The main thread
//-----------------------------------------------------------------------------
//
// View.setSystemUiVisibility() and Window.setAttributes() check that they are
// called on the thread that made the view hierarchy -- the activity's main
// thread -- and throw CalledFromWrongThreadException otherwise. DIL runs on
// native_app_glue's own thread, so called from there they failed, silently
// until A7 logged it; the one that seemed to work was early enough to land
// before the window existed. That is why immersive fullscreen "did nothing"
// on the phone.
//
// No Java is needed to get onto the main thread: NativeActivity calls its
// callbacks there. The first of them after attach() puts a pipe on that
// thread's ALooper; post_ui() writes a byte to it from anywhere, and the
// looper runs apply_ui_state() on the main thread with the main thread's own
// JNIEnv (ANativeActivity::env). What it applies is the current wish, not a
// queue of them, so any number of posts collapse into one.

int      g_ui_pipe[2]      = { -1, -1 };
ALooper* g_ui_looper       = nullptr;
int      g_ui_applied_full = -1;   // what setSystemUiVisibility last got: -1 nothing yet
int      g_ui_applied_edge = -1;
int      g_ui_applied_light = -1;

void apply_ui_state()
{
    ANativeActivity* a = g_state.activity;
    if (!a || !a->env)
        return;
    JNIEnv* env = a->env;

    // The bars' icons dark over a light app, light over a dark one. A new wish
    // re-sends the visibility flags too, which carry it below API 30.
    const int light = g_state.light_bars;
    const bool light_changed = light >= 0 && light != g_ui_applied_light;
    if (light_changed)
    {
        apply_bar_appearance(env, light == 1);
        g_ui_applied_light = light;
    }

    // The bars: every time while any are hidden (the system brings them back
    // after its own UI -- a share sheet, a swipe from the edge), and once on
    // the way out. 2 is both hidden, 1 the navigation bar alone.
    const int full = g_state.immersive ? 2 : g_state.hide_navigation ? 1 : 0;
    if (g_ui_applied_full != full)
    {
        // The navigation bar alone hidden promises the status bar, but an
        // activity theme of Theme.NoTitleBar.Fullscreen -- samples/blank's,
        // so most apps' -- sets FLAG_FULLSCREEN on the window, which hides it
        // whatever the visibility flags say. Lifted while in that mode, and
        // put back on the way out, so the theme's own choice holds otherwise.
        static bool lifted = false;
        if (full == 1 && !lifted && (window_flags(env) & AWINDOW_FLAG_FULLSCREEN))
        {
            ANativeActivity_setWindowFlags(a, 0, AWINDOW_FLAG_FULLSCREEN);
            lifted = true;
        }
        else if (full != 1 && lifted)
        {
            ANativeActivity_setWindowFlags(a, AWINDOW_FLAG_FULLSCREEN, 0);
            lifted = false;
        }
    }
    if (full || g_ui_applied_full != full || light_changed)
    {
        apply_system_ui_visibility(env, full == 2 ? kImmersiveFlags
                                      : full == 1 ? kHideNavigationFlags : kVisibleFlags,
                                   g_ui_applied_full != full);
        if (g_ui_applied_full != full)
        {
            g_insets_settle_until.store(monotonic_ms() + 1000, std::memory_order_relaxed);
            wake();
        }
        g_ui_applied_full = full;
    }

    const int edge = dil::platform::edge_to_edge() ? 1 : 0;
    if (g_ui_applied_edge != edge)
    {
        apply_cutout_mode(env, edge != 0);
        g_ui_applied_edge = edge;
    }

    send_pending_permissions(env);
}

int ui_pipe_readable(int fd, int, void*)
{
    char buf[64];
    while (read(fd, buf, sizeof buf) > 0) {}
    apply_ui_state();
    return 1;   // keep listening
}

// On the main thread: the pipe, once per process (the main thread and its
// looper outlive any one activity), then what has been asked for so far.
void on_main_thread()
{
    if (!g_ui_looper)
    {
        if (pipe(g_ui_pipe) != 0)
            return;
        fcntl(g_ui_pipe[0], F_SETFL, O_NONBLOCK);
        fcntl(g_ui_pipe[1], F_SETFL, O_NONBLOCK);
        g_ui_looper = ALooper_forThread();
        if (!g_ui_looper)
            return;
        ALooper_acquire(g_ui_looper);
        ALooper_addFd(g_ui_looper, g_ui_pipe[0], ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT,
                      &ui_pipe_readable, nullptr);
    }
    apply_ui_state();
}

// NativeActivity's callbacks, as native_app_glue set them, run after ours.
void (*g_glue_on_resume)(ANativeActivity*)                    = nullptr;
void (*g_glue_on_focus)(ANativeActivity*, int)                = nullptr;
void (*g_glue_on_window_created)(ANativeActivity*, ANativeWindow*) = nullptr;

void ui_on_resume(ANativeActivity* a)
{
    on_main_thread();
    if (g_glue_on_resume) g_glue_on_resume(a);
}

void ui_on_focus(ANativeActivity* a, int focused)
{
    on_main_thread();
    if (g_glue_on_focus) g_glue_on_focus(a, focused);
}

void ui_on_window_created(ANativeActivity* a, ANativeWindow* w)
{
    on_main_thread();
    if (g_glue_on_window_created) g_glue_on_window_created(a, w);
}

void install_ui_callbacks(ANativeActivity* activity)
{
    // A new activity starts with nothing applied to its window.
    g_ui_applied_full = -1;
    g_ui_applied_edge = -1;
    g_ui_applied_light = -1;   // from API 30 the icons' colour is the window's own
    if (!activity || !activity->callbacks)
        return;
    ANativeActivityCallbacks* cb = activity->callbacks;
    if (cb->onResume != &ui_on_resume)
    {
        g_glue_on_resume = cb->onResume;
        cb->onResume     = &ui_on_resume;
    }
    if (cb->onWindowFocusChanged != &ui_on_focus)
    {
        g_glue_on_focus          = cb->onWindowFocusChanged;
        cb->onWindowFocusChanged = &ui_on_focus;
    }
    if (cb->onNativeWindowCreated != &ui_on_window_created)
    {
        g_glue_on_window_created  = cb->onNativeWindowCreated;
        cb->onNativeWindowCreated = &ui_on_window_created;
    }
    post_ui();   // the looper is there already when an activity comes again
}

void post_ui()
{
    if (g_ui_pipe[1] >= 0)
    {
        const char one = 1;
        (void)!write(g_ui_pipe[1], &one, 1);
    }
}

} // namespace

namespace {

// AWINDOW_FLAG_KEEP_SCREEN_ON on the activity's own window. A pure NDK call
// (native_activity.h), unlike a JNI-based window.addFlags() route to
// the same flag -- no UI-thread dispatch needed, callable from any thread.
void apply_keep_awake(bool on)
{
    if (!g_state.activity)
        return;
    if (on)
        ANativeActivity_setWindowFlags(g_state.activity, AWINDOW_FLAG_KEEP_SCREEN_ON, 0);
    else
        ANativeActivity_setWindowFlags(g_state.activity, 0, AWINDOW_FLAG_KEEP_SCREEN_ON);
}

// wanted && foreground -- the same gate ScreenWakeLock applies
// (appIsOnScreen()) -- so a screen that asked for this and then gets
// backgrounded can never keep the display from sleeping.
void reapply_keep_awake()
{
    const bool wanted = g_state.keep_awake_wanted && app::active();
    if (wanted == g_state.keep_awake_active)
        return;
    apply_keep_awake(wanted);
    g_state.keep_awake_active = wanted;
}

} // namespace

void set_keep_awake(bool on)
{
    g_state.keep_awake_wanted = on;
    reapply_keep_awake();
}

bool keep_awake() { return g_state.keep_awake_active; }

// dil::platform's own hooks (set with attach()): what `visibility:
// Window.FullScreen` and `Platform.setKeepAwake()` (dilc's builtin table)
// actually reach.
namespace { void platform_set_full_screen_hook(bool on) { set_immersive(on); }
             void platform_set_keep_awake_hook(bool on) { set_keep_awake(on); } }

static void config_refresh(bool full);

void poll(int every_frames)
{
    // The decor view's listener said the insets moved.
    if (g_insets_dirty.exchange(false, std::memory_order_acq_rel) && !g_state.overridden)
        refresh_insets();

    // A bar change in flight (apply_ui_state). With DIL's dex in the app the
    // listener reports it, so start that once and drop the window; without
    // it, every frame and another frame after this one, until it has had time
    // to land.
    if (!g_state.overridden &&
        monotonic_ms() < g_insets_settle_until.load(std::memory_order_relaxed))
    {
        if (g_insets_watch == 0)
            g_insets_watch = start_insets_watch() ? 1 : -1;
        if (g_insets_watch > 0)
        {
            g_insets_settle_until.store(0, std::memory_order_relaxed);
        }
        else
        {
            refresh_insets();
            wake();
            return;
        }
    }

    if (--g_state.countdown > 0)
        return;
    g_state.countdown = every_frames > 0 ? every_frames : 1;

    if (g_state.immersive || g_state.hide_navigation)
        post_ui();   // Android restores the bars on its own

    if (g_state.overridden)
        return;
    refresh_insets();
    config_refresh(false);
}

//-----------------------------------------------------------------------------
// The platform, as a .dil reads it
//-----------------------------------------------------------------------------

namespace {

// What the configuration last said. Constant-initialisable, like g_state.
struct Config
{
    int   density_dpi = 160;
    float font_scale  = 1.0f;
    bool  dark        = false;
    bool  reduce_motion = false;   // "Remove animations": the animator scale at 0
};
Config g_config;

// The device's language, "pt_BR" or "de", and who wants to hear it moved.
std::string g_locale;
void (*g_locale_hook)(const std::string&) = nullptr;

// AConfiguration's language and country, read fresh from the asset manager
// (the activity's current configuration), as "ll" or "ll_CC".
std::vector<std::string> g_locale_list;
void (*g_locale_listeners[8])() = {};
int  g_locale_listener_count     = 0;

// Configuration.getLocales().toLanguageTags() (API 24): "pt-BR,en-US".
std::vector<std::string> read_locale_list(JNIEnv* env, jobject context)
{
    std::vector<std::string> out;
    if (!env || !context)
        return out;
    auto clear = [&] {
        if (env->ExceptionCheck())
            env->ExceptionClear();
    };
    jclass ctx_cls = env->GetObjectClass(context);
    jmethodID get_res = env->GetMethodID(ctx_cls, "getResources", "()Landroid/content/res/Resources;");
    jobject res = get_res ? env->CallObjectMethod(context, get_res) : nullptr;
    clear();
    env->DeleteLocalRef(ctx_cls);
    if (!res)
        return out;
    jclass res_cls = env->GetObjectClass(res);
    jmethodID get_cfg = env->GetMethodID(res_cls, "getConfiguration", "()Landroid/content/res/Configuration;");
    jobject cfg = get_cfg ? env->CallObjectMethod(res, get_cfg) : nullptr;
    clear();
    env->DeleteLocalRef(res_cls);
    env->DeleteLocalRef(res);
    if (!cfg)
        return out;
    jclass cfg_cls = env->GetObjectClass(cfg);
    jmethodID get_locales = env->GetMethodID(cfg_cls, "getLocales", "()Landroid/os/LocaleList;");
    clear();
    jobject list = get_locales ? env->CallObjectMethod(cfg, get_locales) : nullptr;
    clear();
    env->DeleteLocalRef(cfg_cls);
    env->DeleteLocalRef(cfg);
    if (!list)
        return out;
    jclass list_cls = env->GetObjectClass(list);
    jmethodID to_tags = env->GetMethodID(list_cls, "toLanguageTags", "()Ljava/lang/String;");
    jstring tags = to_tags ? (jstring)env->CallObjectMethod(list, to_tags) : nullptr;
    clear();
    env->DeleteLocalRef(list_cls);
    env->DeleteLocalRef(list);
    if (!tags)
        return out;
    const char* c = env->GetStringUTFChars(tags, nullptr);
    std::string all = c ? c : "";
    if (c)
        env->ReleaseStringUTFChars(tags, c);
    env->DeleteLocalRef(tags);
    size_t at = 0;
    while (at < all.size())
    {
        size_t comma = all.find(',', at);
        if (comma == std::string::npos)
            comma = all.size();
        if (comma > at)
            out.push_back(all.substr(at, comma - at));
        at = comma + 1;
    }
    return out;
}

std::string read_locale()
{
    if (!g_state.activity || !g_state.activity->assetManager)
        return {};
    AConfiguration* cfg = AConfiguration_new();
    if (!cfg)
        return {};
    AConfiguration_fromAssetManager(cfg, g_state.activity->assetManager);
    char lang[2]    = { 0, 0 };
    char country[2] = { 0, 0 };
    AConfiguration_getLanguage(cfg, lang);
    AConfiguration_getCountry(cfg, country);
    AConfiguration_delete(cfg);
    if (!lang[0])
        return {};
    std::string code(lang, lang[1] ? 2 : 1);
    if (country[0])
    {
        code += '_';
        code.append(country, country[1] ? 2 : 1);
    }
    return code;
}

} // namespace

float scale()
{
    return (float)g_config.density_dpi / 160.0f;
}

namespace {

// Material You: the colours the system made from the wallpaper, read from the
// framework's own colour resources -- android.R.color.system_accent1_600 and
// kin from Android 12 (API 31), and the roles themselves, system_primary_light
// and the rest, from Android 14 (API 34). By name through getIdentifier(), so
// a resource a version lacks reads as 0 rather than as a wrong number. Only
// for a program that asked (dil::screen::want_dynamic_colors()); anything that
// goes wrong leaves "none".
// Resource ids by name, looked up once: getIdentifier() searches the
// framework's string pool by name -- for the ~150 colours several
// milliseconds -- and an id does not change while the process lives. 0 is
// kept too (a resource this Android lacks).
std::mutex                 g_color_ids_lock;
std::map<std::string, int> g_color_ids;

void read_dynamic_colors(JNIEnv* env, jobject activity)
{
    dil::screen::DynamicColors dc;
    if (g_state.activity->sdkVersion < 31)
    {
        dil::screen::set_dynamic_colors(dc);
        return;
    }

    jclass    act_cls = env->GetObjectClass(activity);
    jmethodID get_res = env->GetMethodID(act_cls, "getResources", "()Landroid/content/res/Resources;");
    jobject   res     = get_res ? env->CallObjectMethod(activity, get_res) : nullptr;
    env->DeleteLocalRef(act_cls);
    if (!res || env->ExceptionCheck())
    {
        env->ExceptionClear();
        return;
    }
    jclass    res_cls = env->GetObjectClass(res);
    jmethodID get_id  = env->GetMethodID(res_cls, "getIdentifier",
                                         "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)I");
    jmethodID get_col = env->GetMethodID(res_cls, "getColor", "(ILandroid/content/res/Resources$Theme;)I");
    env->DeleteLocalRef(res_cls);
    if (!get_id || !get_col || env->ExceptionCheck())
    {
        env->ExceptionClear();
        env->DeleteLocalRef(res);
        return;
    }

    jstring const type = env->NewStringUTF("color");
    jstring const pkg  = env->NewStringUTF("android");
    bool failed = false;
    // 0 when there is no such resource; the colour, alpha forced opaque, else.
    const auto read_color = [&](const char* name) -> uint32_t {
        if (failed)
            return 0;
        jint id = 0;
        {
            std::lock_guard<std::mutex> hold(g_color_ids_lock);
            const auto                  known = g_color_ids.find(name);
            if (known != g_color_ids.end())
                id = known->second;
            else
            {
                jstring const n = env->NewStringUTF(name);
                id              = env->CallIntMethod(res, get_id, n, type, pkg);
                env->DeleteLocalRef(n);
                if (env->ExceptionCheck())
                {
                    env->ExceptionClear();
                    failed = true;
                    return 0;
                }
                g_color_ids[name] = id;
            }
        }
        if (id == 0)
            return 0;
        const jint argb = env->CallIntMethod(res, get_col, id, (jobject)nullptr);
        if (env->ExceptionCheck())
        {
            env->ExceptionClear();
            return 0;
        }
        return (uint32_t)argb | 0xFF000000u;
    };

    static const char* const kPalettes[5] = { "accent1", "accent2", "accent3", "neutral1", "neutral2" };
    static const int kSteps[13] = { 0, 10, 50, 100, 200, 300, 400, 500, 600, 700, 800, 900, 1000 };
    char name[96];
    for (int p = 0; p < 5; ++p)
        for (int s = 0; s < 13; ++s)
        {
            snprintf(name, sizeof name, "system_%s_%d", kPalettes[p], kSteps[s]);
            dc.palettes[p][s] = read_color(name);
        }

    if (g_state.activity->sdkVersion >= 34)
    {
        static const char* const kRoles[dil::color::kRoleCount] = {
#define DIL_ANDROID_ROLE_NAME_(n) #n,
            DIL_COLOR_ROLES(DIL_ANDROID_ROLE_NAME_)
#undef DIL_ANDROID_ROLE_NAME_
        };
        for (int r = 0; r < dil::color::kRoleCount; ++r)
        {
            // primary_palette_key_color is system_palette_key_color_primary_*.
            std::string role = kRoles[r];
            const size_t key = role.find("_palette_key_color");
            if (key != std::string::npos)
                role = "palette_key_color_" + role.substr(0, key);

            snprintf(name, sizeof name, "system_%s_light", role.c_str());
            dc.light[r] = read_color(name);
            snprintf(name, sizeof name, "system_%s_dark", role.c_str());
            dc.dark[r] = read_color(name);
            if (!dc.light[r] && !dc.dark[r])
            {
                // The fixed roles are the same in both: system_primary_fixed.
                snprintf(name, sizeof name, "system_%s", role.c_str());
                dc.light[r] = dc.dark[r] = read_color(name);
            }
        }
    }

    env->DeleteLocalRef(type);
    env->DeleteLocalRef(pkg);
    env->DeleteLocalRef(res);
    if (failed)
        return;

    const uint32_t was = dil::screen::dynamic_colors().serial;
    dil::screen::set_dynamic_colors(dc);
    if (dil::screen::dynamic_colors().serial != was)
        DIL_LOGI("configuration: dynamic colours %08x (primary %08x light, %08x dark)",
                 (unsigned)dc.palettes[0][8], (unsigned)dc.light[(int)dil::color::Role::primary],
                 (unsigned)dc.dark[(int)dil::color::Role::primary]);
}

// system_accent1_500 (the wallpaper's main colour), through its cached id; 0
// before the first full read or where there is none.
uint32_t dynamic_color_probe(JNIEnv* env, jobject activity)
{
    jint id = 0;
    {
        std::lock_guard<std::mutex> hold(g_color_ids_lock);
        const auto                  known = g_color_ids.find("system_accent1_500");
        if (known == g_color_ids.end() || known->second == 0)
            return 0;
        id = known->second;
    }
    jclass    act_cls = env->GetObjectClass(activity);
    jmethodID get_res = env->GetMethodID(act_cls, "getResources", "()Landroid/content/res/Resources;");
    jobject   res     = get_res ? env->CallObjectMethod(activity, get_res) : nullptr;
    env->DeleteLocalRef(act_cls);
    uint32_t argb = 0;
    if (res && !env->ExceptionCheck())
    {
        jclass    res_cls = env->GetObjectClass(res);
        jmethodID get_col = env->GetMethodID(res_cls, "getColor", "(ILandroid/content/res/Resources$Theme;)I");
        env->DeleteLocalRef(res_cls);
        if (get_col)
            argb = (uint32_t)env->CallIntMethod(res, get_col, id, (jobject)nullptr);
    }
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        argb = 0;
    }
    if (res)
        env->DeleteLocalRef(res);
    return argb;
}

} // namespace

// activity.getResources().getConfiguration(): densityDpi, fontScale and the
// night bits of uiMode, three plain fields of one object.
// The displays there are: DisplayManager.getDisplays(), each
// a screen in dp of its own density; the activity's is where every window of
// the app is.
int g_display_index = 0;

int display_of_window(const dil::WindowState*) { return g_display_index; }

// JNI for read_displays(), which runs before this file's own helpers are declared.
bool display_failed(JNIEnv* env)
{
    if (!env->ExceptionCheck())
        return false;
    env->ExceptionClear();
    return true;
}

std::string display_text(JNIEnv* env, jstring s)
{
    std::string out = android::utf8_string(env, s);
    return out;
}

void read_displays(JNIEnv* env)
{
    jobject const   activity = g_state.activity->clazz;
    jclass const    act_cls  = env->GetObjectClass(activity);
    jmethodID const service  = env->GetMethodID(act_cls, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
    jstring const   what     = env->NewStringUTF("display");
    jobject const   dm       = service ? env->CallObjectMethod(activity, service, what) : nullptr;
    env->DeleteLocalRef(what);
    if (!dm || display_failed(env))
    {
        env->DeleteLocalRef(act_cls);
        return;
    }
    // The display the activity is on: Activity.getDisplay() from API 30, else the built-in.
    int on_id = 0;
    jclass const    disp_cls = env->FindClass("android/view/Display");
    jmethodID const get_id   = env->GetMethodID(disp_cls, "getDisplayId", "()I");
    if (g_state.activity->sdkVersion >= 30)
    {
        jmethodID const get_display = env->GetMethodID(act_cls, "getDisplay", "()Landroid/view/Display;");
        jobject const   d = get_display ? env->CallObjectMethod(activity, get_display) : nullptr;
        if (d && !display_failed(env))
            on_id = env->CallIntMethod(d, get_id);
        if (d)
            env->DeleteLocalRef(d);
        display_failed(env);
    }
    jclass const       dm_cls  = env->GetObjectClass(dm);
    jmethodID const    get_all = env->GetMethodID(dm_cls, "getDisplays", "()[Landroid/view/Display;");
    jobjectArray const all     = get_all ? (jobjectArray)env->CallObjectMethod(dm, get_all) : nullptr;
    jmethodID const    get_name    = env->GetMethodID(disp_cls, "getName", "()Ljava/lang/String;");
    jmethodID const    get_metrics = env->GetMethodID(disp_cls, "getRealMetrics", "(Landroid/util/DisplayMetrics;)V");
    jmethodID const    get_info    = g_state.activity->sdkVersion >= 31
        ? env->GetMethodID(disp_cls, "getDeviceProductInfo", "()Landroid/hardware/display/DeviceProductInfo;")
        : nullptr;
    display_failed(env);
    jclass const    met_cls  = env->FindClass("android/util/DisplayMetrics");
    jmethodID const met_ctor = env->GetMethodID(met_cls, "<init>", "()V");
    jfieldID const  f_w      = env->GetFieldID(met_cls, "widthPixels", "I");
    jfieldID const  f_h      = env->GetFieldID(met_cls, "heightPixels", "I");
    jfieldID const  f_dens   = env->GetFieldID(met_cls, "density", "F");
    jfieldID const  f_xdpi   = env->GetFieldID(met_cls, "xdpi", "F");
    std::vector<dil::screen::Info> list;
    int index = 0;
    const jsize n = all && !display_failed(env) ? env->GetArrayLength(all) : 0;
    for (jsize i = 0; i < n; ++i)
    {
        jobject const d = env->GetObjectArrayElement(all, i);
        if (!d)
            continue;
        dil::screen::Info s;
        if (jstring const nm = (jstring)env->CallObjectMethod(d, get_name))
        {
            s.name = display_text(env, nm);
            env->DeleteLocalRef(nm);
        }
        jobject const m = env->NewObject(met_cls, met_ctor);
        if (m && !display_failed(env))
        {
            env->CallVoidMethod(d, get_metrics, m);
            if (!display_failed(env))
            {
                const float dens = env->GetFloatField(m, f_dens) > 0.0f ? env->GetFloatField(m, f_dens) : 1.0f;
                s.width              = (float)env->GetIntField(m, f_w) / dens;
                s.height             = (float)env->GetIntField(m, f_h) / dens;
                s.avail_width        = s.width;
                s.avail_height       = s.height;
                s.device_pixel_ratio = dens;
                s.pixel_density      = env->GetFloatField(m, f_xdpi) / 25.4f;
            }
            env->DeleteLocalRef(m);
        }
        if (get_info)
            if (jobject const info = env->CallObjectMethod(d, get_info))
            {
                jclass const info_cls = env->GetObjectClass(info);
                auto text = [&](const char* method) {
                    std::string out;
                    jmethodID const mid = env->GetMethodID(info_cls, method, "()Ljava/lang/String;");
                    if (jstring const t = mid ? (jstring)env->CallObjectMethod(info, mid) : nullptr)
                    {
                        out = display_text(env, t);
                        env->DeleteLocalRef(t);
                    }
                    display_failed(env);
                    return out;
                };
                s.manufacturer = text("getManufacturerPnpId");
                s.model        = text("getName");
                env->DeleteLocalRef(info_cls);
                env->DeleteLocalRef(info);
            }
        display_failed(env);
        if (env->CallIntMethod(d, get_id) == on_id)
            index = (int)list.size();
        display_failed(env);
        list.push_back(s);
        env->DeleteLocalRef(d);
    }
    if (all)
        env->DeleteLocalRef(all);
    env->DeleteLocalRef(met_cls);
    env->DeleteLocalRef(dm_cls);
    env->DeleteLocalRef(disp_cls);
    env->DeleteLocalRef(dm);
    env->DeleteLocalRef(act_cls);
    if (list.empty())
        return;
    static bool hooked = false;
    if (!hooked)
    {
        hooked = true;
        dil::screen::set_window_screen_hooks(&display_of_window, nullptr);
    }
    if (index != g_display_index)
    {
        g_display_index = index;
        dil::screen::window_screen_changed();
    }
    dil::screen::set_screens(list);
}

// `full` re-reads everything; without it the displays, the language list and the
// 12/24-hour setting -- about sixty JNI calls and a handful of Java objects --
// are read only when the configuration moved, or every kFullEveryMs: poll()
// comes here twice a second, and none of them changes that often. Neither the
// display list (a monitor plugged in) nor the 24-hour switch is part of the
// Configuration, so the timer is what catches those.
// Settings > Accessibility > Remove animations (or the developer options'
// animator duration scale at "off"): Settings.Global's animator_duration_scale
// is 0. Not in the Configuration, so it is read with the displays, every few
// seconds and on a configuration change.
static bool read_reduce_motion(JNIEnv* env)
{
    jobject   activity = g_state.activity->clazz;
    jclass    act_cls  = env->GetObjectClass(activity);
    jmethodID get_cr   = env->GetMethodID(act_cls, "getContentResolver", "()Landroid/content/ContentResolver;");
    jobject   cr       = get_cr ? env->CallObjectMethod(activity, get_cr) : nullptr;
    env->DeleteLocalRef(act_cls);
    bool   off    = false;
    jclass global = env->ExceptionCheck() ? nullptr : env->FindClass("android/provider/Settings$Global");
    if (cr && global && !env->ExceptionCheck())
    {
        jmethodID get = env->GetStaticMethodID(global, "getFloat",
                                               "(Landroid/content/ContentResolver;Ljava/lang/String;F)F");
        jstring   key = get ? env->NewStringUTF("animator_duration_scale") : nullptr;
        if (get && key)
            off = env->CallStaticFloatMethod(global, get, cr, key, 1.0f) == 0.0f;
        if (key)
            env->DeleteLocalRef(key);
    }
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        off = false;
    }
    if (global)
        env->DeleteLocalRef(global);
    if (cr)
        env->DeleteLocalRef(cr);
    return off;
}

static void config_refresh(bool full)
{
    JNIEnv* env = jni();
    if (!env)
        return;

    jobject   activity = g_state.activity->clazz;
    jclass    act_cls  = env->GetObjectClass(activity);
    jmethodID get_res  = env->GetMethodID(act_cls, "getResources", "()Landroid/content/res/Resources;");
    jobject   res      = get_res ? env->CallObjectMethod(activity, get_res) : nullptr;
    env->DeleteLocalRef(act_cls);
    if (!res || env->ExceptionCheck())
    {
        env->ExceptionClear();
        return;
    }
    jclass    res_cls = env->GetObjectClass(res);
    jmethodID get_cfg = env->GetMethodID(res_cls, "getConfiguration",
                                         "()Landroid/content/res/Configuration;");
    jobject   cfg     = get_cfg ? env->CallObjectMethod(res, get_cfg) : nullptr;
    env->DeleteLocalRef(res_cls);
    env->DeleteLocalRef(res);
    if (!cfg || env->ExceptionCheck())
    {
        env->ExceptionClear();
        return;
    }

    jclass   cfg_cls = env->GetObjectClass(cfg);
    jfieldID f_scale = env->GetFieldID(cfg_cls, "fontScale", "F");
    jfieldID f_ui    = env->GetFieldID(cfg_cls, "uiMode", "I");
    jfieldID f_dpi   = env->GetFieldID(cfg_cls, "densityDpi", "I");
    jfieldID f_orient = env->GetFieldID(cfg_cls, "orientation", "I");
    jfieldID f_wdp   = env->GetFieldID(cfg_cls, "screenWidthDp", "I");
    jfieldID f_hdp   = env->GetFieldID(cfg_cls, "screenHeightDp", "I");
    Config c = g_config;
    if (f_scale) c.font_scale = env->GetFloatField(cfg, f_scale);
    if (f_ui)    c.dark = (env->GetIntField(cfg, f_ui) & 0x30) == 0x20;   // UI_MODE_NIGHT_MASK, _YES
    if (f_dpi)   c.density_dpi = env->GetIntField(cfg, f_dpi);
    // What else a configuration change moves that the three above do not: the
    // window's size and turn, which is when the displays and language are read.
    static int64_t g_sig = -1;
    int64_t sig = 0;
    if (f_orient) sig = sig * 31 + env->GetIntField(cfg, f_orient);
    if (f_wdp)    sig = sig * 31 + env->GetIntField(cfg, f_wdp);
    if (f_hdp)    sig = sig * 31 + env->GetIntField(cfg, f_hdp);
    env->DeleteLocalRef(cfg_cls);
    env->DeleteLocalRef(cfg);
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        return;
    }

    if (c.density_dpi < 80 || c.density_dpi > 1280)
        c.density_dpi = g_config.density_dpi;   // nothing believable: keep the last
    if (c.font_scale <= 0.0f)
        c.font_scale = 1.0f;

    if (c.density_dpi != g_config.density_dpi || c.font_scale != g_config.font_scale ||
        c.dark != g_config.dark)
        DIL_LOGI("configuration: %d dpi, font scale %.2f, %s", c.density_dpi,
                 (double)c.font_scale, c.dark ? "dark" : "light");
    constexpr int64_t kFullEveryMs = 5000;
    static int64_t    next_full    = 0;
    const int64_t     now_ms       = monotonic_ms();
    if (c.density_dpi != g_config.density_dpi || c.font_scale != g_config.font_scale || c.dark != g_config.dark ||
        sig != g_sig || now_ms >= next_full)
        full = true;
    if (full)
    {
        g_sig     = sig;
        next_full = now_ms + kFullEveryMs;
        c.reduce_motion = read_reduce_motion(env);
    }
    g_config = c;
    if (full)
        read_displays(env);

    // Material You's colours: read again only when they may have moved -- the
    // first time, dark mode switched, or the wallpaper's (one colour that
    // follows it, read through its cached id, tells). poll() calls this twice
    // a second while anything animates; reading all of them each time was a
    // dropped frame each time.
    if (dil::screen::dynamic_colors_wanted())
    {
        static bool     read  = false;
        static bool     dark  = false;
        static uint32_t probe = 0;
        const uint32_t  now   = dynamic_color_probe(env, activity);
        if (!read || dark != c.dark || now != probe)
        {
            read_dynamic_colors(env, activity);
            read  = true;
            dark  = c.dark;
            probe = now;
        }
    }

    // The language, which with `locale` in the manifest's configChanges
    // changes under a live activity rather than restarting it.
    const std::string now = read_locale();
    if (!now.empty() && now != g_locale)
    {
        const bool first = g_locale.empty();
        g_locale = now;
        DIL_LOGI("configuration: locale %s", now.c_str());
        if (!first && g_locale_hook)
            g_locale_hook(now);
    }
    // The whole list: a reorder that keeps the first one is a
    // change too, for whoever follows it (dil::i18n).
    if (full)
    {
        const std::vector<std::string> list = read_locale_list(env, activity);
        if (!list.empty() && list != g_locale_list)
        {
            const bool first = g_locale_list.empty();
            g_locale_list    = list;
            if (!first)
                for (int i = 0; i < g_locale_listener_count; ++i)
                    g_locale_listeners[i]();
        }
    }

    // The 12/24-hour setting, for Dil.locale().timeFormat() and Dil.formatTime():
    // android.text.format.DateFormat.is24HourFormat(context), which follows the
    // user's switch and falls back to the locale's habit.
    jclass const fmt_cls = full ? env->FindClass("android/text/format/DateFormat") : nullptr;
    if (env->ExceptionCheck())
        env->ExceptionClear();
    if (fmt_cls)
    {
        jmethodID const is24 = env->GetStaticMethodID(fmt_cls, "is24HourFormat",
                                                      "(Landroid/content/Context;)Z");
        if (is24 && !env->ExceptionCheck())
        {
            const jboolean on = env->CallStaticBooleanMethod(fmt_cls, is24, activity);
            if (!env->ExceptionCheck())
                dil::platform::set_system_24_hour(on ? 1 : 0);
        }
        if (env->ExceptionCheck())
            env->ExceptionClear();
        env->DeleteLocalRef(fmt_cls);
    }
}

void config_changed() { config_refresh(true); }

std::string locale()
{
    if (g_locale.empty())
        g_locale = read_locale();
    return g_locale;
}

void set_locale_hook(void (*hook)(const std::string& locale))
{
    g_locale_hook = hook;
}

std::vector<std::string> locales()
{
    if (g_locale_list.empty())
        g_locale_list = read_locale_list(jni_thread(), context());
    if (g_locale_list.empty() && !locale().empty())
    {
        std::string one = locale();
        for (char& c : one)
            if (c == '_')
                c = '-';
        return { one };
    }
    return g_locale_list;
}

void add_locale_listener(void (*fn)())
{
    for (int i = 0; i < g_locale_listener_count; ++i)
        if (g_locale_listeners[i] == fn)
            return;
    if (g_locale_listener_count < 8)
        g_locale_listeners[g_locale_listener_count++] = fn;
}

void push_screen()
{
    const float s    = scale();
    const Rect  full = dil::display();
    dil::screen::set_size(full.w / s, full.h / s);
    dil::screen::set_insets((float)g_state.insets.left / s, (float)g_state.insets.top / s,
                            (float)g_state.insets.right / s, (float)g_state.insets.bottom / s);
    dil::screen::set_keyboard((float)keyboard() / s);
    // Dots per millimetre from the logical density: Android's densityDpi is a
    // bucket (420, 440, 480 ...) rather than the panel's measured xdpi, which
    // is the number layouts are written against anyway.
    dil::screen::set_density(s, (float)g_config.density_dpi / 25.4f);
    dil::screen::set_font_scale(g_config.font_scale);
    dil::screen::set_dark(g_config.dark);
    dil::screen::set_reduce_motion(g_config.reduce_motion);
}

void set_lifecycle(app::State s)
{
    const app::State was = app::state();
    app::set_state(s);
    if (s == app::State::Active && was != app::State::Active)
        dil::clipboard::poll();   // another app may have copied something meanwhile
    if (s != app::State::Active)
        dil::settings::flush();   // Android may kill the process from here on
    permissions_on_lifecycle(s == app::State::Active, s == app::State::Active && was != app::State::Active);
    reapply_keep_awake();         // leaving the foreground always drops the flag
    if (s == app::State::Active && was != app::State::Active)
        for (auto h : g_resume_hooks)
            if (h)
                h();
}

bool open_settings(const char* file)
{
    if (!g_state.activity || !g_state.activity->internalDataPath)
        return false;
    std::string path = g_state.activity->internalDataPath;
    path += '/';
    path += file;
    dil::settings::open(path);
    DIL_LOGI("settings: %s (%s)", path.c_str(), dil::settings::loaded() ? "loaded" : "new");
    return true;
}

namespace {

PointerDevice device_of(const AInputEvent* e, size_t i)
{
    switch (AMotionEvent_getToolType(e, i))
    {
    case AMOTION_EVENT_TOOL_TYPE_MOUSE:  return PointerDevice::Mouse;
    case AMOTION_EVENT_TOOL_TYPE_STYLUS:
    case AMOTION_EVENT_TOOL_TYPE_ERASER: return PointerDevice::Stylus;
    default:                             return PointerDevice::Touch;
    }
}

// The button a mouse press or release is about; a finger is the left one.
uint8_t button_of(const AInputEvent* e)
{
    const int32_t b = AMotionEvent_getButtonState(e);
    if (b & AMOTION_EVENT_BUTTON_SECONDARY) return kRightButton;
    if (b & AMOTION_EVENT_BUTTON_TERTIARY)  return kMiddleButton;
    return kLeftButton;
}

} // namespace

void forward_motion(const AInputEvent* e, bool (*accept_press)(float x, float y))
{
    if (AInputEvent_getType(e) != AINPUT_EVENT_TYPE_MOTION)
        return;

    const int32_t action = AMotionEvent_getAction(e);
    const int32_t masked = action & AMOTION_EVENT_ACTION_MASK;
    const size_t  index  = (size_t)((action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >>
                                    AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
    const double  t      = (double)AMotionEvent_getEventTime(e) / 1.0e9;

    switch (masked)
    {
    case AMOTION_EVENT_ACTION_DOWN:
    case AMOTION_EVENT_ACTION_POINTER_DOWN:
    {
        const size_t i = masked == AMOTION_EVENT_ACTION_DOWN ? 0 : index;
        const float  x = AMotionEvent_getX(e, i);
        const float  y = AMotionEvent_getY(e, i);
        if (accept_press && !accept_press(x, y))
            return;
        input::press(AMotionEvent_getPointerId(e, i), x, y, t, device_of(e, i), button_of(e),
                     AMotionEvent_getPressure(e, i));
        return;
    }

    case AMOTION_EVENT_ACTION_MOVE:
        // Only where each pointer is now: the history batched with it would
        // only sharpen a velocity the latest samples already give.
        for (size_t i = 0; i < AMotionEvent_getPointerCount(e); ++i)
            input::move(AMotionEvent_getPointerId(e, i), AMotionEvent_getX(e, i),
                        AMotionEvent_getY(e, i), t, device_of(e, i),
                        AMotionEvent_getPressure(e, i));
        return;

    case AMOTION_EVENT_ACTION_UP:
    case AMOTION_EVENT_ACTION_POINTER_UP:
    {
        const size_t i = masked == AMOTION_EVENT_ACTION_UP ? 0 : index;
        input::release(AMotionEvent_getPointerId(e, i), AMotionEvent_getX(e, i),
                       AMotionEvent_getY(e, i), t, device_of(e, i), button_of(e));
        return;
    }

    case AMOTION_EVENT_ACTION_CANCEL:
        input::cancel(t);
        return;

    case AMOTION_EVENT_ACTION_SCROLL:
        // Android's axes already point DIL's way: vertical positive away from
        // the user, horizontal positive to the right.
        input::wheel(AMotionEvent_getX(e, 0), AMotionEvent_getY(e, 0),
                     AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_HSCROLL, 0),
                     AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_VSCROLL, 0), t);
        return;

    default:
        return;   // hover arrives with HoverHandler
    }
}

namespace {

// A key event held until a frame has routed it.
struct HeldKey
{
    AInputQueue* queue;
    AInputEvent* event;
    uint32_t     serial;
};

std::vector<HeldKey>& held()
{
    static std::vector<HeldKey> v;
    return v;
}

// DIL's number for an Android key; 0 for a key DIL
// has no name for, which stays the system's. `keypad` is set for the number
// pad's keys.
int dil_key(int32_t kc, bool& keypad)
{
    keypad = false;
    if (kc >= AKEYCODE_A && kc <= AKEYCODE_Z)   return 'A' + (kc - AKEYCODE_A);
    if (kc >= AKEYCODE_0 && kc <= AKEYCODE_9)   return '0' + (kc - AKEYCODE_0);
    if (kc >= AKEYCODE_F1 && kc <= AKEYCODE_F12) return keys::Key_F1 + (kc - AKEYCODE_F1);
    if (kc >= AKEYCODE_NUMPAD_0 && kc <= AKEYCODE_NUMPAD_9)
    {
        keypad = true;
        return '0' + (kc - AKEYCODE_NUMPAD_0);
    }
    switch (kc)
    {
    case AKEYCODE_SOFT_LEFT:     return keys::Key_Left;
    case AKEYCODE_SOFT_RIGHT:    return keys::Key_Right;
    case AKEYCODE_BACK:          return keys::Key_Back;
    case AKEYCODE_CALL:          return keys::Key_Call;
    case AKEYCODE_ENDCALL:       return keys::Key_Hangup;
    case AKEYCODE_STAR:          return '*';
    case AKEYCODE_POUND:         return '#';
    case AKEYCODE_DPAD_UP:       return keys::Key_Up;
    case AKEYCODE_DPAD_DOWN:     return keys::Key_Down;
    case AKEYCODE_DPAD_LEFT:     return keys::Key_Left;
    case AKEYCODE_DPAD_RIGHT:    return keys::Key_Right;
    case AKEYCODE_DPAD_CENTER:   return keys::Key_Enter;
    case AKEYCODE_VOLUME_UP:     return keys::Key_VolumeUp;
    case AKEYCODE_VOLUME_DOWN:   return keys::Key_VolumeDown;
    case AKEYCODE_VOLUME_MUTE:   return keys::Key_VolumeMute;
    case AKEYCODE_COMMA:         return ',';
    case AKEYCODE_PERIOD:        return '.';
    case AKEYCODE_ALT_LEFT:
    case AKEYCODE_ALT_RIGHT:     return keys::Key_Alt;
    case AKEYCODE_SHIFT_LEFT:
    case AKEYCODE_SHIFT_RIGHT:   return keys::Key_Shift;
    case AKEYCODE_TAB:           return keys::Key_Tab;
    case AKEYCODE_SPACE:         return keys::Key_Space;
    case AKEYCODE_SYM:           return keys::Key_Meta;
    case AKEYCODE_ENTER:         return keys::Key_Return;
    case AKEYCODE_DEL:           return keys::Key_Backspace;
    case AKEYCODE_GRAVE:         return '`';
    case AKEYCODE_MINUS:         return '-';
    case AKEYCODE_EQUALS:        return '=';
    case AKEYCODE_LEFT_BRACKET:  return '[';
    case AKEYCODE_RIGHT_BRACKET: return ']';
    case AKEYCODE_BACKSLASH:     return '\\';
    case AKEYCODE_SEMICOLON:     return ';';
    case AKEYCODE_APOSTROPHE:    return '\'';
    case AKEYCODE_SLASH:         return '/';
    case AKEYCODE_AT:            return '@';
    case AKEYCODE_PLUS:          return '+';
    case AKEYCODE_MENU:          return keys::Key_Menu;
    case AKEYCODE_PAGE_UP:       return keys::Key_PageUp;
    case AKEYCODE_PAGE_DOWN:     return keys::Key_PageDown;
    case AKEYCODE_ESCAPE:        return keys::Key_Escape;
    case AKEYCODE_FORWARD_DEL:   return keys::Key_Delete;
    case AKEYCODE_CTRL_LEFT:
    case AKEYCODE_CTRL_RIGHT:    return keys::Key_Control;
    case AKEYCODE_CAPS_LOCK:     return keys::Key_CapsLock;
    case AKEYCODE_META_LEFT:
    case AKEYCODE_META_RIGHT:    return keys::Key_Meta;
    case AKEYCODE_SYSRQ:         return keys::Key_Print;
    case AKEYCODE_BREAK:         return keys::Key_Pause;
    case AKEYCODE_MOVE_HOME:     return keys::Key_Home;
    case AKEYCODE_MOVE_END:      return keys::Key_End;
    case AKEYCODE_INSERT:        return keys::Key_Insert;
    case AKEYCODE_FORWARD:       return keys::Key_Forward;
    case AKEYCODE_NUM_LOCK:      return keys::Key_NumLock;
    case AKEYCODE_NUMPAD_DIVIDE:   keypad = true; return '/';
    case AKEYCODE_NUMPAD_MULTIPLY: keypad = true; return '*';
    case AKEYCODE_NUMPAD_SUBTRACT: keypad = true; return '-';
    case AKEYCODE_NUMPAD_ADD:      keypad = true; return '+';
    case AKEYCODE_NUMPAD_DOT:      keypad = true; return '.';
    case AKEYCODE_NUMPAD_ENTER:    keypad = true; return keys::Key_Enter;
    default:                     return 0;
    }
}

// What a key types, as a US keyboard types it -- all NativeActivity's raw key
// events allow without the input method bridge -- and the control
// characters given to Return, Tab, Backspace, Escape and Delete. Nothing with
// Ctrl, Alt or Meta held.
void text_of(int32_t kc, int32_t meta, char out[8])
{
    out[0] = 0;
    if (meta & (AMETA_CTRL_ON | AMETA_ALT_ON | AMETA_META_ON))
        return;
    const bool shift = (meta & AMETA_SHIFT_ON) != 0;
    const bool caps  = (meta & AMETA_CAPS_LOCK_ON) != 0;
    char       c     = 0;
    if (kc >= AKEYCODE_A && kc <= AKEYCODE_Z)
    {
        c = (char)((shift != caps ? 'A' : 'a') + (kc - AKEYCODE_A));
    }
    else if (kc >= AKEYCODE_0 && kc <= AKEYCODE_9)
    {
        static const char kShifted[] = ")!@#$%^&*(";
        c = shift ? kShifted[kc - AKEYCODE_0] : (char)('0' + (kc - AKEYCODE_0));
    }
    else if (kc >= AKEYCODE_NUMPAD_0 && kc <= AKEYCODE_NUMPAD_9)
    {
        c = (char)('0' + (kc - AKEYCODE_NUMPAD_0));
    }
    else
    {
        switch (kc)
        {
        case AKEYCODE_SPACE:         c = ' ';                  break;
        case AKEYCODE_COMMA:         c = shift ? '<' : ',';    break;
        case AKEYCODE_PERIOD:        c = shift ? '>' : '.';    break;
        case AKEYCODE_MINUS:         c = shift ? '_' : '-';    break;
        case AKEYCODE_EQUALS:        c = shift ? '+' : '=';    break;
        case AKEYCODE_LEFT_BRACKET:  c = shift ? '{' : '[';    break;
        case AKEYCODE_RIGHT_BRACKET: c = shift ? '}' : ']';    break;
        case AKEYCODE_BACKSLASH:     c = shift ? '|' : '\\';   break;
        case AKEYCODE_SEMICOLON:     c = shift ? ':' : ';';    break;
        case AKEYCODE_APOSTROPHE:    c = shift ? '"' : '\'';   break;
        case AKEYCODE_SLASH:         c = shift ? '?' : '/';    break;
        case AKEYCODE_GRAVE:         c = shift ? '~' : '`';    break;
        case AKEYCODE_AT:            c = '@';                  break;
        case AKEYCODE_POUND:         c = '#';                  break;
        case AKEYCODE_STAR:          c = '*';                  break;
        case AKEYCODE_PLUS:          c = '+';                  break;
        case AKEYCODE_NUMPAD_DIVIDE:   c = '/';                break;
        case AKEYCODE_NUMPAD_MULTIPLY: c = '*';                break;
        case AKEYCODE_NUMPAD_SUBTRACT: c = '-';                break;
        case AKEYCODE_NUMPAD_ADD:      c = '+';                break;
        case AKEYCODE_NUMPAD_DOT:      c = '.';                break;
        case AKEYCODE_ENTER:
        case AKEYCODE_NUMPAD_ENTER:  c = '\r';                 break;
        case AKEYCODE_TAB:           c = '\t';                 break;
        case AKEYCODE_DEL:           c = '\b';                 break;
        case AKEYCODE_ESCAPE:        c = 0x1b;                 break;
        case AKEYCODE_FORWARD_DEL:   c = 0x7f;                 break;
        default:                                               break;
        }
    }
    out[0] = c;
    out[1] = 0;
}

// What a hardware keyboard types, as its own layout says (review 2026-11-04):
// KeyCharacterMap.get() for the device the key came from, so an AZERTY or ABNT2
// keyboard's letters, its AltGr characters and its dead keys (´ then e is é)
// type what is printed on them; text_of()'s US table typed none of them. The
// control characters stay text_of()'s; text_of() also
// answers when the map cannot be had. Plain globals, no function statics
// (-fno-threadsafe-statics): only the frame thread reads keys.
jclass    g_kcm_cls  = nullptr;
jmethodID g_kcm_load = nullptr, g_kcm_get = nullptr, g_kcm_dead = nullptr;
bool      g_kcm_tried = false;
jobject   g_kcm_map   = nullptr;   // the last device's map (a global ref)
int32_t   g_kcm_dev   = 0;
uint32_t  g_dead      = 0;         // an accent waiting for its letter

constexpr int32_t kCombiningAccent = (int32_t)0x80000000, kCombiningMask = 0x7FFFFFFF;

int put_utf8(uint32_t c, char* out)
{
    if (c < 0x80) { out[0] = (char)c; return 1; }
    if (c < 0x800) { out[0] = (char)(0xC0 | (c >> 6)); out[1] = (char)(0x80 | (c & 0x3F)); return 2; }
    if (c < 0x10000)
    {
        out[0] = (char)(0xE0 | (c >> 12));
        out[1] = (char)(0x80 | ((c >> 6) & 0x3F));
        out[2] = (char)(0x80 | (c & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (c >> 18));
    out[1] = (char)(0x80 | ((c >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((c >> 6) & 0x3F));
    out[3] = (char)(0x80 | (c & 0x3F));
    return 4;
}

bool kcm_clear(JNIEnv* env)
{
    if (!env->ExceptionCheck())
        return false;
    env->ExceptionClear();
    return true;
}

jobject kcm_for(JNIEnv* env, int32_t dev)
{
    if (!g_kcm_tried)
    {
        g_kcm_tried = true;
        jclass const c = env->FindClass("android/view/KeyCharacterMap");
        if (kcm_clear(env) || !c)
            return nullptr;
        g_kcm_cls  = (jclass)env->NewGlobalRef(c);
        env->DeleteLocalRef(c);
        g_kcm_load = env->GetStaticMethodID(g_kcm_cls, "load", "(I)Landroid/view/KeyCharacterMap;");
        g_kcm_get  = env->GetMethodID(g_kcm_cls, "get", "(II)I");
        g_kcm_dead = env->GetStaticMethodID(g_kcm_cls, "getDeadChar", "(II)I");
        if (kcm_clear(env) || !g_kcm_load || !g_kcm_get || !g_kcm_dead)
            g_kcm_cls = nullptr;
    }
    if (!g_kcm_cls)
        return nullptr;
    if (g_kcm_map && g_kcm_dev == dev)
        return g_kcm_map;
    jobject const m = env->CallStaticObjectMethod(g_kcm_cls, g_kcm_load, (jint)dev);
    if (kcm_clear(env) || !m)   // UnavailableException: a device already gone
        return nullptr;
    if (g_kcm_map)
        env->DeleteGlobalRef(g_kcm_map);
    g_kcm_map = env->NewGlobalRef(m);
    g_kcm_dev = dev;
    env->DeleteLocalRef(m);
    return g_kcm_map;
}

// The text a key down types, as the keyboard's own map has it. False when the
// map could not be asked: text_of() answers instead.
bool layout_text(AInputEvent* e, int32_t kc, int32_t meta, bool down, char out[16])
{
    out[0] = 0;
    switch (kc)   // control characters, whatever the layout
    {
    case AKEYCODE_ENTER: case AKEYCODE_NUMPAD_ENTER: case AKEYCODE_TAB:
    case AKEYCODE_DEL: case AKEYCODE_ESCAPE: case AKEYCODE_FORWARD_DEL:
        g_dead = 0;
        return false;
    default:
        break;
    }
    JNIEnv* const env = android::jni();
    if (!env)
        return false;
    jobject const map = kcm_for(env, AInputEvent_getDeviceId(e));
    if (!map)
        return false;
    // Ctrl and Meta type nothing; Alt alone neither -- AltGr (right Alt) is how many layouts type
    // their third character on a key.
    if ((meta & (AMETA_CTRL_ON | AMETA_META_ON)) || ((meta & AMETA_ALT_LEFT_ON) && !(meta & AMETA_ALT_RIGHT_ON)))
        return true;
    const jint got = env->CallIntMethod(map, g_kcm_get, (jint)kc, (jint)meta);
    if (kcm_clear(env))
        return false;
    if (got == 0)   // a key that types nothing (Shift): a waiting accent stays
        return true;
    if (got & kCombiningAccent)
    {
        if (down)
            g_dead = (uint32_t)(got & kCombiningMask);
        return true;
    }
    uint32_t c = (uint32_t)got;
    int      n = 0;
    if (down && g_dead)
    {
        const jint both = env->CallStaticIntMethod(g_kcm_cls, g_kcm_dead, (jint)g_dead, (jint)c);
        if (!kcm_clear(env) && both)
            c = (uint32_t)both;
        else
            n += put_utf8(g_dead, out);   // no letter takes it: the accent, then the key's own
        g_dead = 0;
    }
    if (c >= 0x20 && c != 0x7F)
        n += put_utf8(c, out + n);
    out[n] = 0;
    return true;
}

} // namespace

bool hold_key(AInputQueue* queue, AInputEvent* e)
{
    if (!queue || AInputEvent_getType(e) != AINPUT_EVENT_TYPE_KEY)
        return false;
    const int32_t action = AKeyEvent_getAction(e);
    if (action != AKEY_EVENT_ACTION_DOWN && action != AKEY_EVENT_ACTION_UP)
        return false;

    bool          keypad = false;
    const int32_t kc     = AKeyEvent_getKeyCode(e);
    int           key    = dil_key(kc, keypad);
    if (!key)
        return false;

    const int32_t meta = AKeyEvent_getMetaState(e);
    int           mods = keypad ? keys::KeypadModifier : 0;
    if (meta & AMETA_SHIFT_ON) mods |= keys::ShiftModifier;
    if (meta & AMETA_CTRL_ON)  mods |= keys::ControlModifier;
    if (meta & AMETA_ALT_ON)   mods |= keys::AltModifier;
    if (meta & AMETA_META_ON)  mods |= keys::MetaModifier;

    // Shift+Tab is Backtab, as the desktop's keyboards give it.
    if (key == keys::Key_Tab && (mods & keys::ShiftModifier))
        key = keys::Key_Backtab;

    const bool down = action == AKEY_EVENT_ACTION_DOWN;
    char       text[16];
    if (!layout_text(e, kc, meta, down, text))
        text_of(kc, meta, text);
    const double   t      = (double)AKeyEvent_getEventTime(e) / 1.0e9;
    const uint32_t serial = input::key(down, key, mods, text[0] ? text : nullptr,
                                       down && AKeyEvent_getRepeatCount(e) > 0, t);
    held().push_back({ queue, e, serial });
    return true;
}

void finish_keys()
{
    // Every key held was pushed before the frame began, so the frame routed
    // all of them; one it has no result for is handed back.
    const std::vector<input::KeyResult>& results = input::key_results();
    for (const HeldKey& h : held())
    {
        bool accepted = false;
        for (const input::KeyResult& r : results)
            if (r.serial == h.serial)
            {
                accepted = r.accepted;
                break;
            }
        AInputQueue_finishEvent(h.queue, h.event, accepted ? 1 : 0);
    }
    held().clear();
}

void release_keys(bool handled)
{
    for (const HeldKey& h : held())
        AInputQueue_finishEvent(h.queue, h.event, handled ? 1 : 0);
    held().clear();
}

Rect safe_area()
{
    const Rect full = dil::display();

    // The keyboard reaches up from the display's edge, over the navigation bar
    // it sits on: whichever covers more is what is not there to draw in.
    const int bottom = g_state.insets.bottom > keyboard() ? g_state.insets.bottom : keyboard();

    // Edge to edge (ApplicationWindow { edgeToEdge: true }): the whole display,
    // the screen padding itself by Screen.safe*; only a keyboard is kept out,
    // since nothing underneath it can be seen or touched.
    if (dil::platform::edge_to_edge())
    {
        const float h = full.h - (float)keyboard();
        return h > 0.0f ? Rect{ full.x, full.y, full.w, h } : full;
    }

    const float w = full.w - (float)g_state.insets.left - (float)g_state.insets.right;
    const float h = full.h - (float)g_state.insets.top  - (float)bottom;
    if (w <= 0.0f || h <= 0.0f)
        return full;

    return Rect{ full.x + (float)g_state.insets.left,
                 full.y + (float)g_state.insets.top,
                 w, h };
}

//-----------------------------------------------------------------------------
// System fonts
//-----------------------------------------------------------------------------
//
// Android keeps its faces in /system/fonts under a naming convention rather
// than in a registry an app can query without Java: Roboto-Regular.ttf,
// Roboto-BoldItalic.ttf, NotoSerif-Bold.ttf, and so on. So a family DIL has not
// been given is looked for by that convention, once per (family, weight,
// slant) -- the answer, a miss included, is remembered by the font system.
//
// This is platform glue rather than policy: dil/render knows nothing about
// where a phone keeps its fonts, and should not.

namespace {

struct WeightName
{
    int         weight;
    const char* name;
};

// The names Android's files use, nearest first for each weight.
const WeightName kWeightNames[] = {
    { 100, "Thin" },      { 200, "ExtraLight" }, { 300, "Light" },
    { 400, "Regular" },   { 500, "Medium" },     { 600, "SemiBold" },
    { 700, "Bold" },      { 800, "ExtraBold" },  { 900, "Black" },
};

// What a screen means by the generic families, as Android ships them.
const char* concrete_family(const char* family)
{
    if (strcmp(family, "sans-serif") == 0 || strcmp(family, "sans") == 0)
        return "Roboto";
    if (strcmp(family, "serif") == 0)
        return "NotoSerif";
    if (strcmp(family, "monospace") == 0 || strcmp(family, "mono") == 0)
        return "RobotoMono";
    if (strcmp(family, "sans-serif-condensed") == 0)
        return "RobotoCondensed";
    return family;
}

const char* weight_name(int weight)
{
    const WeightName* best = &kWeightNames[3];   // Regular
    int dist = 1 << 20;
    for (const WeightName& w : kWeightNames)
    {
        const int d = w.weight > weight ? w.weight - weight : weight - w.weight;
        if (d < dist)
        {
            dist = d;
            best = &w;
        }
    }
    return best->name;
}

bool file_there(const char* path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

dil::font::Face* try_path(const char* path)
{
    return file_there(path) ? dil::font::load_file(path) : nullptr;
}

dil::font::Face* resolve_system_face(const char* family, int weight, bool italic)
{
    if (!family || !*family)
        return nullptr;

    const char* const fam = concrete_family(family);
    const char* const wn  = weight_name(weight);
    const char* const it  = italic ? "Italic" : "";
    char path[320];

    // The weight and slant that were asked for.
    snprintf(path, sizeof(path), "/system/fonts/%s-%s%s.ttf", fam, wn, it);
    if (dil::font::Face* f = try_path(path))
        return f;

    // Italic files are named Roboto-Italic.ttf rather than Roboto-RegularItalic.ttf.
    if (italic && strcmp(wn, "Regular") == 0)
    {
        snprintf(path, sizeof(path), "/system/fonts/%s-Italic.ttf", fam);
        if (dil::font::Face* f = try_path(path))
            return f;
    }

    // The weight without the slant, then the family's plain face, then the file
    // named after the family alone -- which is how a few vendors ship one.
    snprintf(path, sizeof(path), "/system/fonts/%s-%s.ttf", fam, wn);
    if (dil::font::Face* f = try_path(path))
        return f;
    snprintf(path, sizeof(path), "/system/fonts/%s-Regular.ttf", fam);
    if (dil::font::Face* f = try_path(path))
        return f;
    snprintf(path, sizeof(path), "/system/fonts/%s.ttf", fam);
    return try_path(path);
}

// The names of the files in /system/fonts, read once.
const std::vector<std::string>& system_font_files()
{
    static std::vector<std::string> files = [] {
        std::vector<std::string> v;
        if (DIR* d = opendir("/system/fonts"))
        {
            while (dirent* e = readdir(d))
            {
                const size_t len = strlen(e->d_name);
                if (len > 4 && (strcmp(e->d_name + len - 4, ".ttf") == 0 || strcmp(e->d_name + len - 4, ".otf") == 0 ||
                                strcmp(e->d_name + len - 4, ".ttc") == 0))
                    v.emplace_back(e->d_name);
            }
            closedir(d);
        }
        std::sort(v.begin(), v.end());
        return v;
    }();
    return files;
}

// Which of the phone's faces carry a script, by the names Android's Noto files have, best first. A
// vendor that names them otherwise loses nothing it had: the character is drawn as a box, as it was.
struct ScriptFaces
{
    char32_t    lo, hi;
    const char* names[4];
};

const ScriptFaces kScriptFaces[] = {
    { 0x0530, 0x058F, { "NotoSansArmenian", nullptr } },
    { 0x0590, 0x05FF, { "NotoSansHebrew", "NotoSerifHebrew", nullptr } },
    { 0x0600, 0x06FF, { "NotoNaskhArabic", "NotoSansArabic", "NotoKufiArabic", nullptr } },
    { 0x0700, 0x074F, { "NotoSansSyriac", "NotoSansArabic", nullptr } },
    { 0x0750, 0x077F, { "NotoNaskhArabic", "NotoSansArabic", nullptr } },
    { 0x0780, 0x07BF, { "NotoSansThaana", nullptr } },
    { 0x07C0, 0x07FF, { "NotoSansNKo", nullptr } },
    { 0x08A0, 0x08FF, { "NotoNaskhArabic", "NotoSansArabic", nullptr } },
    { 0x0900, 0x097F, { "NotoSansDevanagari", nullptr } },
    { 0x0980, 0x09FF, { "NotoSansBengali", nullptr } },
    { 0x0A00, 0x0A7F, { "NotoSansGurmukhi", nullptr } },
    { 0x0A80, 0x0AFF, { "NotoSansGujarati", nullptr } },
    { 0x0B00, 0x0B7F, { "NotoSansOriya", nullptr } },
    { 0x0B80, 0x0BFF, { "NotoSansTamil", nullptr } },
    { 0x0C00, 0x0C7F, { "NotoSansTelugu", nullptr } },
    { 0x0C80, 0x0CFF, { "NotoSansKannada", nullptr } },
    { 0x0D00, 0x0D7F, { "NotoSansMalayalam", nullptr } },
    { 0x0D80, 0x0DFF, { "NotoSansSinhala", nullptr } },
    { 0x0E00, 0x0E7F, { "NotoSansThai", nullptr } },
    { 0x0E80, 0x0EFF, { "NotoSansLao", nullptr } },
    { 0x0F00, 0x0FFF, { "NotoSerifTibetan", "NotoSansTibetan", nullptr } },
    { 0x1000, 0x109F, { "NotoSansMyanmar", nullptr } },
    { 0x10A0, 0x10FF, { "NotoSansGeorgian", nullptr } },
    { 0x1200, 0x139F, { "NotoSansEthiopic", nullptr } },
    { 0x1780, 0x17FF, { "NotoSansKhmer", nullptr } },
    { 0xFB1D, 0xFB4F, { "NotoSansHebrew", nullptr } },
    { 0xFB50, 0xFDFF, { "NotoNaskhArabic", "NotoSansArabic", nullptr } },
    { 0xFE70, 0xFEFF, { "NotoNaskhArabic", "NotoSansArabic", nullptr } },
    { 0x1100, 0x11FF, { "NotoSansCJK", "NotoSerifCJK", nullptr } },
    { 0x2E80, 0x9FFF, { "NotoSansCJK", "NotoSerifCJK", nullptr } },
    { 0xAC00, 0xD7AF, { "NotoSansCJK", "NotoSerifCJK", nullptr } },
    { 0xF900, 0xFAFF, { "NotoSansCJK", "NotoSerifCJK", nullptr } },
    { 0xFF00, 0xFFEF, { "NotoSansCJK", "NotoSerifCJK", nullptr } },
    { 0x20000, 0x2FFFF, { "NotoSansCJK", "NotoSerifCJK", nullptr } },
    { 0x1F000, 0x1FAFF, { "NotoColorEmoji", "NotoSansSymbols2", nullptr } },
    { 0x2190, 0x2BFF, { "NotoSansSymbols", "NotoSansSymbols2", "NotoColorEmoji", nullptr } },
    { 0x0300, 0x036F, { "NotoSans-", "Roboto-", nullptr } },
};

// A face with a glyph for `cp`, from the files /system/fonts has for its script.
// Files past this are not opened just to look for a glyph in the second pass:
// load_file() reads a whole file and keeps it for good, and the CJK collections
// are ~20 MB each -- one unassigned code point in their range loaded every
// weight of every one. A face the first (Regular) pass wants is loaded however big.
constexpr off_t kSecondPassMaxBytes = 4 * 1024 * 1024;

// Code points no phone face has, so asking again (a text drawn every frame with
// one in it) does not walk the table and the files again.
std::mutex             g_no_face_lock;
std::vector<char32_t>  g_no_face;
constexpr size_t       kNoFaceMax = 512;

dil::font::Face* fallback_face(char32_t cp)
{
    {
        std::lock_guard<std::mutex> hold(g_no_face_lock);
        for (char32_t m : g_no_face)
            if (m == cp)
                return nullptr;
    }
    const std::vector<std::string>& files = system_font_files();
    for (const ScriptFaces& sf : kScriptFaces)
    {
        if (cp < sf.lo || cp > sf.hi)
            continue;
        for (const char* const* name = sf.names; *name; ++name)
        {
            const size_t n = strlen(*name);
            // Regular first, then whatever else carries the name.
            for (int pass = 0; pass < 2; ++pass)
                for (const std::string& f : files)
                {
                    if (f.compare(0, n, *name) != 0 || (pass == 0 && f.find("Regular") == std::string::npos))
                        continue;
                    char path[320];
                    snprintf(path, sizeof(path), "/system/fonts/%s", f.c_str());
                    if (pass == 1)
                    {
                        struct stat st;
                        if (stat(path, &st) != 0 || st.st_size > kSecondPassMaxBytes)
                            continue;
                    }
                    if (dil::font::Face* face = dil::font::load_file(path))
                        if (dil::font::has_glyph(face, cp))
                            return face;
                }
        }
    }
    std::lock_guard<std::mutex> hold(g_no_face_lock);
    if (g_no_face.size() < kNoFaceMax)
        g_no_face.push_back(cp);
    return nullptr;
}

} // namespace

bool use_system_fonts(float default_px)
{
    // A face for the character no loaded face has: the scripts Roboto lacks, emoji, CJK.
    dil::font::set_fallback_loader(&fallback_face);

    // The face everything falls back to. The names a phone is known to use,
    // newest first; then whatever .ttf the vendor happened to ship.
    static const char* const kCandidates[] = {
        "/system/fonts/Roboto-Regular.ttf",
        "/system/fonts/NotoSans-Regular.ttf",
        "/system/fonts/DroidSans.ttf",
    };
    dil::font::Face* def = dil::font::load_first(kCandidates, 3);
    if (!def)
    {
        if (DIR* d = opendir("/system/fonts"))
        {
            char path[320];
            while (dirent* e = readdir(d))
            {
                const size_t len = strlen(e->d_name);
                if (len < 5 || strcmp(e->d_name + len - 4, ".ttf") != 0)
                    continue;
                snprintf(path, sizeof(path), "/system/fonts/%s", e->d_name);
                def = dil::font::load_file(path);
                if (def)
                    break;
            }
            closedir(d);
        }
    }

    dil::font::set_default(def, default_px);
    dil::font::set_default_family("sans-serif");
    dil::font::set_resolver(&resolve_system_face);
    if (def)
        dil::font::register_face("sans-serif", dil::font::WeightNormal, false, def);
    return def != nullptr;
}

} // namespace android

//-----------------------------------------------------------------------------
// Assets
//-----------------------------------------------------------------------------
//
// Where an Image's pixels come from when its source was not known at build
// time. `path` is what the .dil wrote, relative to the .dil's own directory;
// the build copied the file into the APK under that same path, so the two
// spellings are the same string.
//
// Declared in dil/runtime/dil.h and called only from dil_image.cpp, so an app
// with no Image in it drops this with the rest.
bool read_asset(const char* path, std::vector<uint8_t>& out)
{
    out.clear();
    if (!android::g_state.activity)
    {
        DIL_LOGE("read_asset(%s) before dil::android::attach()", path);
        return false;
    }

    AAssetManager* assets = android::g_state.activity->assetManager;
    AAsset* asset = assets ? AAssetManager_open(assets, path, AASSET_MODE_BUFFER) : nullptr;
    if (!asset)
        return false;

    const off_t size = AAsset_getLength(asset);
    if (size > 0)
    {
        out.resize((size_t)size);
        const int read = AAsset_read(asset, out.data(), (size_t)size);
        if (read != (int)size)
            out.clear();
    }
    AAsset_close(asset);
    return !out.empty();
}

// The entry itself, never closed: AAsset_getBuffer() of a stored (uncompressed)
// entry is the APK mapped in place, which is how build.ps1 packs a font, so a
// bundled font costs no copy and no inflating. A deflated entry still works --
// the asset inflates it into a buffer of its own, which lives as long.
bool map_asset(const char* path, const void** data, size_t* size)
{
    *data = nullptr;
    *size = 0;
    if (!android::g_state.activity)
    {
        DIL_LOGE("map_asset(%s) before dil::android::attach()", path);
        return false;
    }
    AAssetManager* assets = android::g_state.activity->assetManager;
    AAsset* asset = assets ? AAssetManager_open(assets, path, AASSET_MODE_BUFFER) : nullptr;
    if (!asset)
        return false;
    const void* buf = AAsset_getBuffer(asset);
    const off_t len = AAsset_getLength(asset);
    if (!buf || len <= 0)
    {
        AAsset_close(asset);
        return false;
    }
    *data = buf;
    *size = (size_t)len;
    return true;
}

//-----------------------------------------------------------------------------
// Clipboard
//-----------------------------------------------------------------------------

namespace {

jobject clipboard_manager(JNIEnv* env)
{
    jobject const   activity = android::g_state.activity->clazz;
    jclass const    act_cls  = env->GetObjectClass(activity);
    jmethodID const service  = env->GetMethodID(act_cls, "getSystemService",
                                                "(Ljava/lang/String;)Ljava/lang/Object;");
    jstring const   name     = env->NewStringUTF("clipboard");
    jobject const   cm       = env->CallObjectMethod(activity, service, name);
    env->DeleteLocalRef(name);
    env->DeleteLocalRef(act_cls);
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        return nullptr;
    }
    return cm;
}

} // namespace

jstring android::java_string(JNIEnv* env, const std::string& s)
{
    jbyteArray const bytes = env->NewByteArray((jsize)s.size());
    env->SetByteArrayRegion(bytes, 0, (jsize)s.size(), (const jbyte*)s.data());
    jclass const    str_cls = env->FindClass("java/lang/String");
    jmethodID const ctor    = env->GetMethodID(str_cls, "<init>", "([BLjava/lang/String;)V");
    jstring const   utf8    = env->NewStringUTF("UTF-8");
    jstring const   out     = (jstring)env->NewObject(str_cls, ctor, bytes, utf8);
    env->DeleteLocalRef(utf8);
    env->DeleteLocalRef(str_cls);
    env->DeleteLocalRef(bytes);
    return out;
}

std::string android::utf8_string(JNIEnv* env, jstring s)
{
    std::string out;
    if (!s)
        return out;
    jclass const     str_cls = env->GetObjectClass(s);
    jmethodID const  bytes_m = env->GetMethodID(str_cls, "getBytes", "(Ljava/lang/String;)[B");
    jstring const    utf8    = env->NewStringUTF("UTF-8");
    jbyteArray const bytes   = (jbyteArray)env->CallObjectMethod(s, bytes_m, utf8);
    if (bytes)
    {
        const jsize n = env->GetArrayLength(bytes);
        out.resize((size_t)n);
        if (n > 0)
            env->GetByteArrayRegion(bytes, 0, n, (jbyte*)&out[0]);
        env->DeleteLocalRef(bytes);
    }
    env->DeleteLocalRef(utf8);
    env->DeleteLocalRef(str_cls);
    return out;
}

using android::java_string;
using android::utf8_string;

std::string clipboard_text()
{
    JNIEnv* const env = android::jni();
    if (!env)
        return std::string();
    jobject const cm = clipboard_manager(env);
    if (!cm)
        return std::string();

    std::string     out;
    jclass const    cm_cls   = env->GetObjectClass(cm);
    jmethodID const get_clip = env->GetMethodID(cm_cls, "getPrimaryClip", "()Landroid/content/ClipData;");
    jobject const   clip     = env->CallObjectMethod(cm, get_clip);
    if (clip && !env->ExceptionCheck())
    {
        jclass const    clip_cls = env->GetObjectClass(clip);
        jmethodID const count    = env->GetMethodID(clip_cls, "getItemCount", "()I");
        if (env->CallIntMethod(clip, count) > 0)
        {
            jmethodID const item_at = env->GetMethodID(clip_cls, "getItemAt",
                                                       "(I)Landroid/content/ClipData$Item;");
            jobject const   item    = env->CallObjectMethod(clip, item_at, 0);
            if (item)
            {
                jclass const    item_cls = env->GetObjectClass(item);
                jmethodID const coerce   = env->GetMethodID(item_cls, "coerceToText",
                                               "(Landroid/content/Context;)Ljava/lang/CharSequence;");
                jobject const   chars    = env->CallObjectMethod(item, coerce,
                                                                 android::g_state.activity->clazz);
                if (chars)
                {
                    jclass const    cs_cls = env->GetObjectClass(chars);
                    jmethodID const to_str = env->GetMethodID(cs_cls, "toString", "()Ljava/lang/String;");
                    jstring const   str    = (jstring)env->CallObjectMethod(chars, to_str);
                    out = utf8_string(env, str);
                    if (str)
                        env->DeleteLocalRef(str);
                    env->DeleteLocalRef(cs_cls);
                    env->DeleteLocalRef(chars);
                }
                env->DeleteLocalRef(item_cls);
                env->DeleteLocalRef(item);
            }
        }
        env->DeleteLocalRef(clip_cls);
    }
    if (clip)
        env->DeleteLocalRef(clip);
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        out.clear();
    }
    env->DeleteLocalRef(cm_cls);
    env->DeleteLocalRef(cm);
    return out;
}

void set_clipboard_text(const std::string& text)
{
    JNIEnv* const env = android::jni();
    if (!env)
        return;
    jobject const cm = clipboard_manager(env);
    if (!cm)
        return;

    jclass const    clip_cls = env->FindClass("android/content/ClipData");
    jmethodID const plain    = env->GetStaticMethodID(clip_cls, "newPlainText",
        "(Ljava/lang/CharSequence;Ljava/lang/CharSequence;)Landroid/content/ClipData;");
    jstring const   label    = env->NewStringUTF("text");
    jstring const   value    = java_string(env, text);
    jobject const   clip     = env->CallStaticObjectMethod(clip_cls, plain, label, value);
    if (clip && !env->ExceptionCheck())
    {
        jclass const    cm_cls = env->GetObjectClass(cm);
        jmethodID const set    = env->GetMethodID(cm_cls, "setPrimaryClip", "(Landroid/content/ClipData;)V");
        env->CallVoidMethod(cm, set, clip);
        env->DeleteLocalRef(cm_cls);
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    if (clip)
        env->DeleteLocalRef(clip);
    env->DeleteLocalRef(value);
    env->DeleteLocalRef(label);
    env->DeleteLocalRef(clip_cls);
    env->DeleteLocalRef(cm);
}

namespace android {
namespace {

bool clipboard_read_hook(std::string& out)
{
    if (!jni())
        return false;
    out = clipboard_text();
    return true;
}

void clipboard_write_hook(const char* text)
{
    set_clipboard_text(text);
}

// new Intent(Intent.ACTION_VIEW, Uri.parse(url)), started from the activity:
// the browser for http(s), the dialer for tel:, the mail app for mailto:. A
// URL nothing handles throws ActivityNotFoundException, which is false here.
bool open_url_hook(const char* url)
{
    JNIEnv* const env = jni();
    if (!env)
        return false;

    jclass const    uri_cls = env->FindClass("android/net/Uri");
    jmethodID const parse   = uri_cls ? env->GetStaticMethodID(uri_cls, "parse",
                                            "(Ljava/lang/String;)Landroid/net/Uri;") : nullptr;
    jstring const   str     = java_string(env, url);
    jobject const   uri     = parse ? env->CallStaticObjectMethod(uri_cls, parse, str) : nullptr;

    bool ok = false;
    jclass const intent_cls = env->FindClass("android/content/Intent");
    if (uri && intent_cls && !env->ExceptionCheck())
    {
        jmethodID const ctor  = env->GetMethodID(intent_cls, "<init>",
                                                 "(Ljava/lang/String;Landroid/net/Uri;)V");
        jmethodID const flags = env->GetMethodID(intent_cls, "addFlags", "(I)Landroid/content/Intent;");
        jstring const   view  = env->NewStringUTF("android.intent.action.VIEW");
        jobject const   it    = env->NewObject(intent_cls, ctor, view, uri);
        if (it && !env->ExceptionCheck())
        {
            jobject const same = env->CallObjectMethod(it, flags, (jint)0x10000000);   // NEW_TASK
            if (same)
                env->DeleteLocalRef(same);
            jobject const   activity = g_state.activity->clazz;
            jclass const    act_cls  = env->GetObjectClass(activity);
            jmethodID const start    = env->GetMethodID(act_cls, "startActivity",
                                                        "(Landroid/content/Intent;)V");
            env->CallVoidMethod(activity, start, it);
            ok = !env->ExceptionCheck();
            env->DeleteLocalRef(act_cls);
        }
        if (it)
            env->DeleteLocalRef(it);
        env->DeleteLocalRef(view);
    }
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        ok = false;
    }
    if (!ok)
        DIL_LOGE("openUrlExternally(%s): nothing opened it", url);
    if (intent_cls) env->DeleteLocalRef(intent_cls);
    if (uri)        env->DeleteLocalRef(uri);
    if (str)        env->DeleteLocalRef(str);
    if (uri_cls)    env->DeleteLocalRef(uri_cls);
    return ok;
}

} // namespace
} // namespace android

//-----------------------------------------------------------------------------
// Intents and the FileProvider
//-----------------------------------------------------------------------------
//
// content_uri_for() is the one call every function below spends JNI on before
// doing anything else, and doubles as "is this app even set up for it" (empty
// back means no activity, or getPackageName() failed).

namespace android {
namespace {

// RFC 3986 unreserved characters pass through; everything else, including a
// leftover '/' inside one path segment (a filename with spaces or accents,
// say) is percent-encoded. This buys plain string concatenation instead of a
// JNI round trip through Uri.Builder -- the '/' that joins segments is added
// by the caller, never by this function, so it is safe to leave alone here.
std::string percent_encode(const std::string& s)
{
    static const char* const hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s)
    {
        if (c == '/' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
            out += (char)c;
        else
        {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0xF];
        }
    }
    return out;
}

std::string package_name(JNIEnv* env)
{
    jobject const   activity = g_state.activity->clazz;
    jclass const    act_cls  = env->GetObjectClass(activity);
    jmethodID const get_pkg  = env->GetMethodID(act_cls, "getPackageName", "()Ljava/lang/String;");
    jstring const   jpkg     = get_pkg ? (jstring)env->CallObjectMethod(activity, get_pkg) : nullptr;
    env->DeleteLocalRef(act_cls);
    if (!jpkg || env->ExceptionCheck())
    {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return {};
    }
    std::string pkg = utf8_string(env, jpkg);
    env->DeleteLocalRef(jpkg);
    return pkg;
}

// Uri.parse(uri_string), the one JNI call a content:// URI needs once its
// text is already built.
jobject make_uri(JNIEnv* env, const std::string& uri_string)
{
    jclass const    uri_cls = env->FindClass("android/net/Uri");
    jmethodID const parse   = uri_cls ? env->GetStaticMethodID(uri_cls, "parse",
                                            "(Ljava/lang/String;)Landroid/net/Uri;") : nullptr;
    jstring const   str     = java_string(env, uri_string);
    jobject const   uri     = parse ? env->CallStaticObjectMethod(uri_cls, parse, str) : nullptr;
    env->DeleteLocalRef(str);
    if (uri_cls) env->DeleteLocalRef(uri_cls);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    return uri;
}

} // namespace

std::string content_uri_for(const std::string& path_under_files_dir)
{
    // jni_thread(), not jni(): the cached env belongs to the frame thread, and
    // the rich clipboard (which calls this) is written for any thread. The same
    // env on the frame thread.
    JNIEnv* const env = jni_thread();
    if (!env || !g_state.activity)
        return {};
    const std::string pkg = package_name(env);
    if (pkg.empty())
        return {};
    return "content://" + pkg + ".dilfileprovider/" + percent_encode(path_under_files_dir);
}

std::string package_id()
{
    if (!g_state.activity)
    {
        std::lock_guard<std::mutex> hold(g_headless_lock);
        return g_headless_package;   // empty in a process with neither
    }
    JNIEnv* const env = jni_thread();
    if (!env)
        return {};
    return package_name(env);
}

bool share_file(const std::string& path_under_files_dir, const std::string& mime_type,
                 const std::string& chooser_title)
{
    JNIEnv* const env = jni();
    if (!env || !g_state.activity)
        return false;

    const std::string content_uri = content_uri_for(path_under_files_dir);
    if (content_uri.empty())
        return false;
    jobject const uri = make_uri(env, content_uri);
    if (!uri)
        return false;

    jclass const intent_cls = env->FindClass("android/content/Intent");
    bool         ok         = false;
    if (intent_cls)
    {
        jmethodID const ctor = env->GetMethodID(intent_cls, "<init>", "()V");
        jobject const   send = ctor ? env->NewObject(intent_cls, ctor) : nullptr;
        if (send && !env->ExceptionCheck())
        {
            jmethodID const set_action = env->GetMethodID(intent_cls, "setAction",
                "(Ljava/lang/String;)Landroid/content/Intent;");
            jmethodID const put_extra = env->GetMethodID(intent_cls, "putExtra",
                "(Ljava/lang/String;Landroid/os/Parcelable;)Landroid/content/Intent;");
            jmethodID const set_type = env->GetMethodID(intent_cls, "setType",
                "(Ljava/lang/String;)Landroid/content/Intent;");
            jmethodID const add_flags = env->GetMethodID(intent_cls, "addFlags",
                "(I)Landroid/content/Intent;");
            auto drop = [&](jobject o) { if (o) env->DeleteLocalRef(o); };

            jstring const action = env->NewStringUTF("android.intent.action.SEND");
            jstring const stream = env->NewStringUTF("android.intent.extra.STREAM");
            jstring const type   = java_string(env, mime_type);
            drop(env->CallObjectMethod(send, set_action, action));
            drop(env->CallObjectMethod(send, put_extra, stream, uri));
            drop(env->CallObjectMethod(send, set_type, type));
            drop(env->CallObjectMethod(send, add_flags, (jint)0x00000001));   // GRANT_READ_URI_PERMISSION
            env->DeleteLocalRef(action);
            env->DeleteLocalRef(stream);
            env->DeleteLocalRef(type);

            jmethodID const create_chooser = env->GetStaticMethodID(intent_cls, "createChooser",
                "(Landroid/content/Intent;Ljava/lang/CharSequence;)Landroid/content/Intent;");
            jstring const title   = chooser_title.empty() ? nullptr : java_string(env, chooser_title);
            jobject const chooser = create_chooser
                ? env->CallStaticObjectMethod(intent_cls, create_chooser, send, title) : nullptr;
            if (title) env->DeleteLocalRef(title);

            if (chooser && !env->ExceptionCheck())
            {
                jobject const   activity = g_state.activity->clazz;
                jclass const    act_cls  = env->GetObjectClass(activity);
                jmethodID const start    = env->GetMethodID(act_cls, "startActivity",
                    "(Landroid/content/Intent;)V");
                env->CallVoidMethod(activity, start, chooser);
                ok = !env->ExceptionCheck();
                env->DeleteLocalRef(act_cls);
            }
            if (chooser) env->DeleteLocalRef(chooser);
        }
        if (send) env->DeleteLocalRef(send);
    }
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        ok = false;
    }
    if (!ok)
        DIL_LOGE("share_file(%s): nothing opened it", path_under_files_dir.c_str());
    if (intent_cls) env->DeleteLocalRef(intent_cls);
    env->DeleteLocalRef(uri);
    return ok;
}

bool share_items(const std::string& text, const std::vector<std::string>& paths_under_files_dir,
                 const std::string& mime_type, const std::string& chooser_title)
{
    JNIEnv* const env = jni();
    if (!env || !g_state.activity || (text.empty() && paths_under_files_dir.empty()))
        return false;

    std::vector<jobject> uris;
    auto drop_uris = [&] {
        for (jobject u : uris)
            env->DeleteLocalRef(u);
    };
    for (const std::string& p : paths_under_files_dir)
    {
        const std::string content_uri = content_uri_for(p);
        jobject const     uri         = content_uri.empty() ? nullptr : make_uri(env, content_uri);
        if (!uri)
        {
            drop_uris();
            return false;
        }
        uris.push_back(uri);
    }

    jclass const intent_cls = env->FindClass("android/content/Intent");
    jclass const list_cls   = env->FindClass("java/util/ArrayList");
    bool         ok         = false;
    if (intent_cls && list_cls)
    {
        jmethodID const ctor = env->GetMethodID(intent_cls, "<init>", "()V");
        jobject const   send = ctor ? env->NewObject(intent_cls, ctor) : nullptr;
        if (send && !env->ExceptionCheck())
        {
            jmethodID const set_action = env->GetMethodID(intent_cls, "setAction",
                "(Ljava/lang/String;)Landroid/content/Intent;");
            jmethodID const put_parcel = env->GetMethodID(intent_cls, "putExtra",
                "(Ljava/lang/String;Landroid/os/Parcelable;)Landroid/content/Intent;");
            jmethodID const put_string = env->GetMethodID(intent_cls, "putExtra",
                "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;");
            jmethodID const put_list = env->GetMethodID(intent_cls, "putParcelableArrayListExtra",
                "(Ljava/lang/String;Ljava/util/ArrayList;)Landroid/content/Intent;");
            jmethodID const set_type = env->GetMethodID(intent_cls, "setType",
                "(Ljava/lang/String;)Landroid/content/Intent;");
            jmethodID const add_flags = env->GetMethodID(intent_cls, "addFlags",
                "(I)Landroid/content/Intent;");
            auto drop = [&](jobject o) { if (o) env->DeleteLocalRef(o); };

            jstring const action = env->NewStringUTF(uris.size() > 1 ? "android.intent.action.SEND_MULTIPLE"
                                                                     : "android.intent.action.SEND");
            drop(env->CallObjectMethod(send, set_action, action));
            env->DeleteLocalRef(action);

            if (!text.empty())
            {
                jstring const key   = env->NewStringUTF("android.intent.extra.TEXT");
                jstring const value = java_string(env, text);
                drop(env->CallObjectMethod(send, put_string, key, value));
                env->DeleteLocalRef(key);
                if (value) env->DeleteLocalRef(value);
            }

            jstring const stream = env->NewStringUTF("android.intent.extra.STREAM");
            if (uris.size() == 1)
                drop(env->CallObjectMethod(send, put_parcel, stream, uris[0]));
            else if (uris.size() > 1)
            {
                jmethodID const list_ctor = env->GetMethodID(list_cls, "<init>", "()V");
                jmethodID const list_add  = env->GetMethodID(list_cls, "add", "(Ljava/lang/Object;)Z");
                jobject const   list      = env->NewObject(list_cls, list_ctor);
                if (list && !env->ExceptionCheck())
                {
                    for (jobject u : uris)
                        env->CallBooleanMethod(list, list_add, u);
                    drop(env->CallObjectMethod(send, put_list, stream, list));
                }
                drop(list);
            }
            env->DeleteLocalRef(stream);

            jstring const type = java_string(env, uris.empty() ? std::string("text/plain") : mime_type);
            drop(env->CallObjectMethod(send, set_type, type));
            if (type) env->DeleteLocalRef(type);
            if (!uris.empty())
                drop(env->CallObjectMethod(send, add_flags, (jint)0x00000001));   // GRANT_READ_URI_PERMISSION

            // startActivity moves EXTRA_STREAM into the chooser's ClipData (with
            // the grant), for one stream and for a list alike.
            jmethodID const create_chooser = env->GetStaticMethodID(intent_cls, "createChooser",
                "(Landroid/content/Intent;Ljava/lang/CharSequence;)Landroid/content/Intent;");
            jstring const title   = chooser_title.empty() ? nullptr : java_string(env, chooser_title);
            jobject const chooser = create_chooser && !env->ExceptionCheck()
                ? env->CallStaticObjectMethod(intent_cls, create_chooser, send, title) : nullptr;
            if (title) env->DeleteLocalRef(title);

            if (chooser && !env->ExceptionCheck())
            {
                jobject const   activity = g_state.activity->clazz;
                jclass const    act_cls  = env->GetObjectClass(activity);
                jmethodID const start    = env->GetMethodID(act_cls, "startActivity",
                    "(Landroid/content/Intent;)V");
                env->CallVoidMethod(activity, start, chooser);
                ok = !env->ExceptionCheck();
                env->DeleteLocalRef(act_cls);
            }
            if (chooser) env->DeleteLocalRef(chooser);
        }
        if (send) env->DeleteLocalRef(send);
    }
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        ok = false;
    }
    if (!ok)
        DIL_LOGE("share_items(%d chars, %d files): nothing opened it", (int)text.size(),
                 (int)paths_under_files_dir.size());
    if (intent_cls) env->DeleteLocalRef(intent_cls);
    if (list_cls) env->DeleteLocalRef(list_cls);
    drop_uris();
    return ok;
}

std::vector<AppHandler> query_handlers(const std::string& mime_type)
{
    std::vector<AppHandler> out;
    JNIEnv* const env = jni();
    if (!env || !g_state.activity)
        return out;

    jclass const intent_cls = env->FindClass("android/content/Intent");
    if (!intent_cls)
        return out;
    jmethodID const ctor     = env->GetMethodID(intent_cls, "<init>", "(Ljava/lang/String;)V");
    jmethodID const set_type = env->GetMethodID(intent_cls, "setType",
        "(Ljava/lang/String;)Landroid/content/Intent;");
    jstring const   action   = env->NewStringUTF("android.intent.action.VIEW");
    jobject const   probe    = ctor ? env->NewObject(intent_cls, ctor, action) : nullptr;
    env->DeleteLocalRef(action);
    if (!probe || !set_type)
    {
        if (probe) env->DeleteLocalRef(probe);
        env->DeleteLocalRef(intent_cls);
        return out;
    }
    jstring const type  = java_string(env, mime_type);
    jobject const typed = env->CallObjectMethod(probe, set_type, type);
    if (typed) env->DeleteLocalRef(typed);
    env->DeleteLocalRef(type);
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        env->DeleteLocalRef(probe);
        env->DeleteLocalRef(intent_cls);
        return out;
    }

    jobject const   activity = g_state.activity->clazz;
    jclass const    act_cls  = env->GetObjectClass(activity);
    jmethodID const get_pm   = env->GetMethodID(act_cls, "getPackageManager",
        "()Landroid/content/pm/PackageManager;");
    jobject const   pm       = get_pm ? env->CallObjectMethod(activity, get_pm) : nullptr;
    env->DeleteLocalRef(act_cls);
    if (!pm)
    {
        env->DeleteLocalRef(probe);
        env->DeleteLocalRef(intent_cls);
        return out;
    }

    jclass const    pm_cls = env->GetObjectClass(pm);
    jmethodID const query  = env->GetMethodID(pm_cls, "queryIntentActivities",
        "(Landroid/content/Intent;I)Ljava/util/List;");
    jobject const   list   = query ? env->CallObjectMethod(pm, query, probe, (jint)0) : nullptr;
    env->DeleteLocalRef(pm_cls);
    if (!list || env->ExceptionCheck())
    {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(pm);
        env->DeleteLocalRef(probe);
        env->DeleteLocalRef(intent_cls);
        return out;
    }

    jclass const    list_cls = env->GetObjectClass(list);
    jmethodID const size_m   = env->GetMethodID(list_cls, "size", "()I");
    jmethodID const get_m    = env->GetMethodID(list_cls, "get", "(I)Ljava/lang/Object;");
    const jint      n        = size_m ? env->CallIntMethod(list, size_m) : 0;

    jclass const   ri_cls      = env->FindClass("android/content/pm/ResolveInfo");
    jfieldID const f_activity  = ri_cls ? env->GetFieldID(ri_cls, "activityInfo",
        "Landroid/content/pm/ActivityInfo;") : nullptr;
    jmethodID const load_label = ri_cls ? env->GetMethodID(ri_cls, "loadLabel",
        "(Landroid/content/pm/PackageManager;)Ljava/lang/CharSequence;") : nullptr;
    jclass const   ai_cls = env->FindClass("android/content/pm/ActivityInfo");
    jfieldID const f_pkg  = ai_cls ? env->GetFieldID(ai_cls, "packageName", "Ljava/lang/String;") : nullptr;
    jfieldID const f_name = ai_cls ? env->GetFieldID(ai_cls, "name", "Ljava/lang/String;") : nullptr;

    for (jint i = 0; get_m && i < n; ++i)
    {
        jobject const ri = env->CallObjectMethod(list, get_m, i);
        if (!ri || env->ExceptionCheck())
        {
            if (ri) env->DeleteLocalRef(ri);
            if (env->ExceptionCheck()) env->ExceptionClear();
            continue;
        }

        AppHandler h;
        if (f_activity)
        {
            if (jobject const ai = env->GetObjectField(ri, f_activity))
            {
                if (f_pkg)
                    if (jstring const jpkg = (jstring)env->GetObjectField(ai, f_pkg))
                    { h.package = utf8_string(env, jpkg); env->DeleteLocalRef(jpkg); }
                if (f_name)
                    if (jstring const jname = (jstring)env->GetObjectField(ai, f_name))
                    { h.activity = utf8_string(env, jname); env->DeleteLocalRef(jname); }
                env->DeleteLocalRef(ai);
            }
        }
        if (load_label)
        {
            jobject const label_cs = env->CallObjectMethod(ri, load_label, pm);
            if (label_cs && !env->ExceptionCheck())
            {
                jclass const    cs_cls = env->GetObjectClass(label_cs);
                jmethodID const to_str = env->GetMethodID(cs_cls, "toString", "()Ljava/lang/String;");
                if (jstring const jlabel = to_str ? (jstring)env->CallObjectMethod(label_cs, to_str) : nullptr)
                { h.label = utf8_string(env, jlabel); env->DeleteLocalRef(jlabel); }
                env->DeleteLocalRef(cs_cls);
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (label_cs) env->DeleteLocalRef(label_cs);
        }
        if (h.label.empty())
            h.label = h.package;
        if (!h.package.empty())
            out.push_back(std::move(h));
        env->DeleteLocalRef(ri);
    }

    if (ai_cls) env->DeleteLocalRef(ai_cls);
    if (ri_cls) env->DeleteLocalRef(ri_cls);
    env->DeleteLocalRef(list_cls);
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(pm);
    env->DeleteLocalRef(probe);
    env->DeleteLocalRef(intent_cls);
    return out;
}

std::string handler_label(const std::string& package, const std::string& activity_name)
{
    JNIEnv* const env = jni();
    if (!env || !g_state.activity || package.empty())
        return package;

    jobject const   activity = g_state.activity->clazz;
    jclass const    act_cls  = env->GetObjectClass(activity);
    jmethodID const get_pm   = env->GetMethodID(act_cls, "getPackageManager",
        "()Landroid/content/pm/PackageManager;");
    jobject const   pm       = get_pm ? env->CallObjectMethod(activity, get_pm) : nullptr;
    env->DeleteLocalRef(act_cls);
    if (!pm)
        return package;

    std::string  label  = package;
    jclass const cn_cls = env->FindClass("android/content/ComponentName");
    if (cn_cls && !activity_name.empty())
    {
        jmethodID const ctor = env->GetMethodID(cn_cls, "<init>", "(Ljava/lang/String;Ljava/lang/String;)V");
        jstring const   jpkg = java_string(env, package);
        jstring const   jact = java_string(env, activity_name);
        jobject const   cn   = ctor ? env->NewObject(cn_cls, ctor, jpkg, jact) : nullptr;
        env->DeleteLocalRef(jpkg);
        env->DeleteLocalRef(jact);

        if (cn && !env->ExceptionCheck())
        {
            jclass const    pm_cls = env->GetObjectClass(pm);
            jmethodID const get_ai = env->GetMethodID(pm_cls, "getActivityInfo",
                "(Landroid/content/ComponentName;I)Landroid/content/pm/ActivityInfo;");
            jobject const   ai = get_ai ? env->CallObjectMethod(pm, get_ai, cn, (jint)0) : nullptr;
            env->DeleteLocalRef(pm_cls);
            if (ai && !env->ExceptionCheck())
            {
                jclass const    ai_cls     = env->GetObjectClass(ai);
                jmethodID const load_label = env->GetMethodID(ai_cls, "loadLabel",
                    "(Landroid/content/pm/PackageManager;)Ljava/lang/CharSequence;");
                jobject const label_cs = load_label ? env->CallObjectMethod(ai, load_label, pm) : nullptr;
                env->DeleteLocalRef(ai_cls);
                if (label_cs && !env->ExceptionCheck())
                {
                    jclass const    cs_cls = env->GetObjectClass(label_cs);
                    jmethodID const to_str = env->GetMethodID(cs_cls, "toString", "()Ljava/lang/String;");
                    if (jstring const jlabel = to_str ? (jstring)env->CallObjectMethod(label_cs, to_str) : nullptr)
                    { label = utf8_string(env, jlabel); env->DeleteLocalRef(jlabel); }
                    env->DeleteLocalRef(cs_cls);
                }
                if (label_cs) env->DeleteLocalRef(label_cs);
            }
            if (ai) env->DeleteLocalRef(ai);
        }
        if (env->ExceptionCheck())
            env->ExceptionClear();   // that app was uninstalled: keep the package-name fallback
        if (cn) env->DeleteLocalRef(cn);
    }
    if (cn_cls) env->DeleteLocalRef(cn_cls);
    env->DeleteLocalRef(pm);
    return label;
}

bool open_file(const std::string& path_under_files_dir, const std::string& mime_type,
               const std::string& package, const std::string& activity_name)
{
    JNIEnv* const env = jni();
    if (!env || !g_state.activity)
        return false;

    const std::string content_uri = content_uri_for(path_under_files_dir);
    if (content_uri.empty())
        return false;
    jobject const uri = make_uri(env, content_uri);
    if (!uri)
        return false;

    const bool explicit_target = !package.empty() && !activity_name.empty();

    jclass const intent_cls = env->FindClass("android/content/Intent");
    bool         ok         = false;
    if (intent_cls)
    {
        jmethodID const ctor = env->GetMethodID(intent_cls, "<init>", "()V");
        jobject const   send = ctor ? env->NewObject(intent_cls, ctor) : nullptr;
        if (send && !env->ExceptionCheck())
        {
            jmethodID const set_action = env->GetMethodID(intent_cls, "setAction",
                "(Ljava/lang/String;)Landroid/content/Intent;");
            jmethodID const set_data_and_type = env->GetMethodID(intent_cls, "setDataAndType",
                "(Landroid/net/Uri;Ljava/lang/String;)Landroid/content/Intent;");
            jmethodID const add_flags = env->GetMethodID(intent_cls, "addFlags",
                "(I)Landroid/content/Intent;");
            jmethodID const set_component = env->GetMethodID(intent_cls, "setComponent",
                "(Landroid/content/ComponentName;)Landroid/content/Intent;");
            auto drop = [&](jobject o) { if (o) env->DeleteLocalRef(o); };

            jstring const action = env->NewStringUTF("android.intent.action.VIEW");
            jstring const type   = java_string(env, mime_type);
            drop(env->CallObjectMethod(send, set_action, action));
            drop(env->CallObjectMethod(send, set_data_and_type, uri, type));
            drop(env->CallObjectMethod(send, add_flags, (jint)0x10000001));   // GRANT_READ_URI_PERMISSION | NEW_TASK
            env->DeleteLocalRef(action);
            env->DeleteLocalRef(type);

            if (explicit_target)
            {
                jclass const    cn_cls  = env->FindClass("android/content/ComponentName");
                jmethodID const cn_ctor = cn_cls ? env->GetMethodID(cn_cls, "<init>",
                    "(Ljava/lang/String;Ljava/lang/String;)V") : nullptr;
                jstring const   jpkg = java_string(env, package);
                jstring const   jact = java_string(env, activity_name);
                jobject const   cn   = cn_ctor ? env->NewObject(cn_cls, cn_ctor, jpkg, jact) : nullptr;
                env->DeleteLocalRef(jpkg);
                env->DeleteLocalRef(jact);
                if (cn && set_component)
                    drop(env->CallObjectMethod(send, set_component, cn));
                if (cn)     env->DeleteLocalRef(cn);
                if (cn_cls) env->DeleteLocalRef(cn_cls);
            }

            jobject to_start = send;
            jobject chooser  = nullptr;
            if (!explicit_target)
            {
                jmethodID const create_chooser = env->GetStaticMethodID(intent_cls, "createChooser",
                    "(Landroid/content/Intent;Ljava/lang/CharSequence;)Landroid/content/Intent;");
                chooser  = create_chooser
                    ? env->CallStaticObjectMethod(intent_cls, create_chooser, send, nullptr) : nullptr;
                to_start = chooser ? chooser : send;
            }

            if (to_start && !env->ExceptionCheck())
            {
                jobject const   activity = g_state.activity->clazz;
                jclass const    act_cls  = env->GetObjectClass(activity);
                jmethodID const start    = env->GetMethodID(act_cls, "startActivity",
                    "(Landroid/content/Intent;)V");
                env->CallVoidMethod(activity, start, to_start);
                ok = !env->ExceptionCheck();
                env->DeleteLocalRef(act_cls);
            }
            if (chooser) env->DeleteLocalRef(chooser);
        }
        if (send) env->DeleteLocalRef(send);
    }
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        ok = false;
    }
    if (!ok)
        DIL_LOGE("open_file(%s): nothing opened it", path_under_files_dir.c_str());
    if (intent_cls) env->DeleteLocalRef(intent_cls);
    env->DeleteLocalRef(uri);
    return ok;
}

bool has_permission(const std::string& android_permission)
{
    JNIEnv* const env = jni();
    if (!env || !g_state.activity)
        return false;

    jobject const   activity = g_state.activity->clazz;
    jclass const    act_cls  = env->GetObjectClass(activity);
    jmethodID const check    = env->GetMethodID(act_cls, "checkSelfPermission", "(Ljava/lang/String;)I");
    env->DeleteLocalRef(act_cls);
    if (!check)
        return false;

    jstring const perm   = java_string(env, android_permission);
    const jint    result = env->CallIntMethod(activity, check, perm);
    env->DeleteLocalRef(perm);
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        return false;
    }
    return result == 0;   // PackageManager.PERMISSION_GRANTED
}

namespace {

struct PermissionRequest
{
    std::vector<std::string>   names;
    std::function<void(bool)>  done;
};

// The frame thread's. The front of the queue is the one in flight while
// g_perm_in_flight is set.
std::deque<PermissionRequest> g_perm_queue;
bool                          g_perm_in_flight = false;
bool                          g_perm_paused    = false;   // the app left the foreground after the send
uint64_t                      g_perm_serial    = 0;
dil::TimerHandle              g_perm_timer;

// Handed from the frame thread to the main thread, which really asks.
std::mutex               g_perm_send_lock;
std::vector<std::string> g_perm_to_send;
std::atomic<bool>        g_perm_sent{ false };   // the main thread has called requestPermissions

// Arbitrary: NativeActivity ignores the result code, as it ignores the result.
constexpr jint kPermissionRequestCode = 0x0d11;

// How long a sent request may leave the app in the foreground before it is
// taken as answered without a dialog ("don't ask again", or a permission the
// manifest does not declare).
constexpr int kPermissionNoDialogMs = 2500;

bool all_granted(const std::vector<std::string>& names)
{
    for (const std::string& n : names)
        if (!has_permission(n))
            return false;
    return true;
}

void permissions_start_next();

void permissions_finish()
{
    g_perm_timer.cancel();
    PermissionRequest r = std::move(g_perm_queue.front());
    g_perm_queue.pop_front();
    g_perm_in_flight = false;
    const bool ok    = all_granted(r.names);
    dil::platform::permissions_changed();
    dil::wake_host();
    if (r.done)
        r.done(ok);
    permissions_start_next();
}

// Re-armed while the main thread has not sent the request yet: that waits
// for the activity's first resume, and the dialog cannot have been refused
// before it was shown.
void permissions_arm_timer(uint64_t serial)
{
    g_perm_timer = dil::after(kPermissionNoDialogMs, [serial] {
        if (!g_perm_in_flight || serial != g_perm_serial || g_perm_paused)
            return;
        if (!g_perm_sent.load())
        {
            permissions_arm_timer(serial);
            return;
        }
        permissions_finish();
    });
}

void permissions_start_next()
{
    while (!g_perm_in_flight && !g_perm_queue.empty())
    {
        PermissionRequest& r = g_perm_queue.front();
        if (all_granted(r.names))
        {
            // Nothing to ask: no dialog, and the answer on the next frame
            // rather than inside the caller's own stack.
            std::function<void(bool)> done = std::move(r.done);
            g_perm_queue.pop_front();
            if (done)
                dil::after(0, [done] { done(true); });
            continue;
        }
        g_perm_in_flight = true;
        g_perm_paused    = false;
        g_perm_sent.store(false);
        {
            std::lock_guard<std::mutex> hold(g_perm_send_lock);
            g_perm_to_send = r.names;
        }
        post_ui();
        permissions_arm_timer(++g_perm_serial);
    }
}

// Main thread (apply_ui_state()): Activity.requestPermissions(), which starts
// the system's own dialog activity.
void send_pending_permissions(JNIEnv* env)
{
    std::vector<std::string> names;
    {
        std::lock_guard<std::mutex> hold(g_perm_send_lock);
        names.swap(g_perm_to_send);
    }
    if (names.empty() || !g_state.activity)
        return;

    jobject const   activity = g_state.activity->clazz;
    jclass const    str_cls  = env->FindClass("java/lang/String");
    jobjectArray const arr   = env->NewObjectArray((jsize)names.size(), str_cls, nullptr);
    for (size_t i = 0; i < names.size(); ++i)
    {
        jstring const n = java_string(env, names[i]);   // a script's text: real UTF-8, not modified
        env->SetObjectArrayElement(arr, (jsize)i, n);
        if (n)
            env->DeleteLocalRef(n);
    }
    jclass const    act_cls = env->GetObjectClass(activity);
    jmethodID const request = env->GetMethodID(act_cls, "requestPermissions", "([Ljava/lang/String;I)V");
    if (request)
        env->CallVoidMethod(activity, request, arr, kPermissionRequestCode);
    if (env->ExceptionCheck())
    {
        env->ExceptionDescribe();
        env->ExceptionClear();
        DIL_LOGE("requestPermissions failed");
    }
    env->DeleteLocalRef(act_cls);
    env->DeleteLocalRef(arr);
    env->DeleteLocalRef(str_cls);
    g_perm_sent.store(true);
}

// Frame thread, from set_lifecycle(). Coming back to the foreground re-reads
// every permission a binding reads -- Settings may have changed one -- and
// answers the request in flight once its dialog has come and gone.
void permissions_on_lifecycle(bool active, bool became_active)
{
    if (!active && g_perm_in_flight && g_perm_sent.load())
        g_perm_paused = true;
    if (!became_active)
        return;
    dil::platform::permissions_changed();
    if (g_perm_in_flight && g_perm_paused)
        permissions_finish();
}

bool platform_has_permission_hook(const char* name) { return has_permission(name); }

void platform_request_permissions_hook(const std::string* names, int count)
{
    request_permissions(std::vector<std::string>(names, names + count), nullptr);
}

} // namespace

void request_permissions(const std::vector<std::string>& android_permissions,
                         std::function<void(bool all_granted)> done)
{
    PermissionRequest r;
    r.names = android_permissions;
    r.done  = std::move(done);
    g_perm_queue.push_back(std::move(r));
    permissions_start_next();
}

} // namespace android

//-----------------------------------------------------------------------------
// The input method bridge
//-----------------------------------------------------------------------------
//
// dil/support/android/dil/DilInputView.java, carried in this library as dex. It
// is loaded the first time an editor takes active focus, and then shown, hidden
// and kept in step with that editor. Java calls in on the UI thread with what the
// input method did; that waits under a lock for the editor's next build().

namespace android {
extern const unsigned char kInputDex[];
extern const unsigned int  kInputDexSize;
} // namespace android

namespace {

struct ImeBridge
{
    bool       tried      = false;
    bool       loaded     = false;
    jclass     view_class = nullptr;   // a global reference
    jmethodID  show       = nullptr;
    jmethodID  hide       = nullptr;
    jmethodID  set_state  = nullptr;
    jmethodID  watch_insets = nullptr; // not the input method's: see start_insets_watch()
    jmethodID  start_drag   = nullptr; // nor this: an Automatic drag going out
    TextInput* target     = nullptr;   // the render thread's alone

    // Written on the UI thread, read on the render thread.
    std::mutex       lock;
    bool             pending       = false;
    std::u32string   text;
    int              sel_start     = 0;
    int              sel_end       = 0;
    int              compose_start = -1;
    int              compose_end   = -1;
    std::vector<int> actions;
    // Bumped by every ime_show() and handed to the view: what the input
    // method says under another number is an earlier editor's, and dropped.
    int              session       = 0;
};

ImeBridge& ime()
{
    static ImeBridge b;
    return b;
}

} // namespace

namespace android {
void ime_forget_target() { ime().target = nullptr; }
} // namespace android

namespace {

bool jni_failed(JNIEnv* env)
{
    if (!env->ExceptionCheck())
        return false;
    env->ExceptionDescribe();
    env->ExceptionClear();
    return true;
}

// Java's UTF-16 positions, as positions among the code points of the same text.
void JNICALL ime_native_state(JNIEnv* env, jclass, jint session, jstring text, jint ss, jint se, jint cs,
                              jint ce)
{
    {
        // An earlier editor's connection winding down after the next was
        // shown: its text is not this editor's.
        ImeBridge&                  b0 = ime();
        std::lock_guard<std::mutex> hold0(b0.lock);
        if ((int)session != b0.session)
            return;
    }
    const jsize        len   = text ? env->GetStringLength(text) : 0;
    const jchar* const units = text ? env->GetStringChars(text, nullptr) : nullptr;
    if (text && !units)
        return;   // out of memory: the update is dropped, as a stale one is (the next one brings the text)
    std::u32string     cps;
    std::vector<int>   at((size_t)len + 1, 0);
    cps.reserve((size_t)len);
    for (jsize i = 0; i < len;)
    {
        at[(size_t)i] = (int)cps.size();
        char32_t c = units[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < len && units[i + 1] >= 0xDC00 && units[i + 1] <= 0xDFFF)
        {
            c = 0x10000 + ((c - 0xD800) << 10) + (char32_t)(units[i + 1] - 0xDC00);
            at[(size_t)i + 1] = (int)cps.size();
            i += 2;
        }
        else
        {
            ++i;
        }
        cps += c;
    }
    at[(size_t)len] = (int)cps.size();
    if (units)
        env->ReleaseStringChars(text, units);

    auto position = [&](jint u) { return u < 0 ? -1 : at[(size_t)(u > len ? len : u)]; };
    ImeBridge& b = ime();
    std::lock_guard<std::mutex> hold(b.lock);
    // Again, under the lock that writes: an ime_show() while the text above
    // was being read made a new session, and this is the old editor's
    // (review 2026-11-04d).
    if ((int)session != b.session)
        return;
    b.text          = std::move(cps);
    b.sel_start     = position(ss);
    b.sel_end       = position(se);
    b.compose_start = position(cs);
    b.compose_end   = position(ce);
    b.pending       = true;
    android::wake();   // the editor takes it in the next frame
}

void JNICALL ime_native_action(JNIEnv*, jclass, jint session, jint action)
{
    ImeBridge& b = ime();
    std::lock_guard<std::mutex> hold(b.lock);
    if ((int)session != b.session)
        return;
    b.actions.push_back((int)action);
    android::wake();
}

// The keyboard's height, as the view measured it on the UI thread.
void JNICALL ime_native_keyboard(JNIEnv*, jclass, jint px)
{
    android::set_keyboard((int)px);
}

// The decor view's insets changed (DilInputView.watchInsets()).
void JNICALL ime_native_insets(JNIEnv*, jclass)
{
    android::insets_changed();
}

// An Automatic drag of ours, as DilInputView's OnDragListener reports it on
// the UI thread: queued for the render thread, which takes it
// in drag_pump().
struct DragReport
{
    int   what;   // 1 over (x, y), 2 gone off, 3 let go at (x, y), 4 ended
    float x, y;
    bool  result;
};
std::mutex              g_drag_lock;
std::vector<DragReport> g_drag_reports;

void JNICALL drag_native(JNIEnv*, jclass, jint what, jfloat x, jfloat y, jboolean result)
{
    {
        std::lock_guard<std::mutex> hold(g_drag_lock);
        g_drag_reports.push_back({ (int)what, (float)x, (float)y, result != JNI_FALSE });
    }
    android::wake();
}

bool ime_load(JNIEnv* env)
{
    ImeBridge& b = ime();
    if (b.tried)
        return b.loaded;
    b.tried = true;
    if (android::kInputDexSize == 0)
    {
        DIL_LOGI("input method bridge: not built in, so editors hear raw key events");
        return false;
    }

    ANativeActivity* const na         = android::g_state.activity;
    jobject const          activity   = na->clazz;
    jclass const           act_cls    = env->GetObjectClass(activity);
    jmethodID const        get_loader = env->GetMethodID(act_cls, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject const          parent     = env->CallObjectMethod(activity, get_loader);

    jobject loader = nullptr;
    if (na->sdkVersion >= 26)
    {
        jobject const   buffer = env->NewDirectByteBuffer((void*)android::kInputDex, (jlong)android::kInputDexSize);
        jclass const    cls    = env->FindClass("dalvik/system/InMemoryDexClassLoader");
        jmethodID const ctor   = env->GetMethodID(cls, "<init>", "(Ljava/nio/ByteBuffer;Ljava/lang/ClassLoader;)V");
        loader = env->NewObject(cls, ctor, buffer, parent);
        env->DeleteLocalRef(cls);
        env->DeleteLocalRef(buffer);
    }
    else
    {
        // API 24 and 25 load dex only from a file: into the code cache, read-only,
        // as later Androids insist a loaded file be.
        jmethodID const   get_cache = env->GetMethodID(act_cls, "getCodeCacheDir", "()Ljava/io/File;");
        jobject const     dir       = env->CallObjectMethod(activity, get_cache);
        jclass const      file_cls  = env->FindClass("java/io/File");
        jmethodID const   absolute  = env->GetMethodID(file_cls, "getAbsolutePath", "()Ljava/lang/String;");
        jstring const     jdir      = (jstring)env->CallObjectMethod(dir, absolute);
        const std::string path      = utf8_string(env, jdir) + "/dil_input.dex";
        unlink(path.c_str());
        if (FILE* const f = fopen(path.c_str(), "wb"))
        {
            fwrite(android::kInputDex, 1, android::kInputDexSize, f);
            fclose(f);
            chmod(path.c_str(), 0444);
        }
        jclass const    cls   = env->FindClass("dalvik/system/DexClassLoader");
        jmethodID const ctor  = env->GetMethodID(cls, "<init>",
            "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/ClassLoader;)V");
        jstring const   jpath = java_string(env, path);
        loader = env->NewObject(cls, ctor, jpath, jdir, nullptr, parent);
        env->DeleteLocalRef(jpath);
        env->DeleteLocalRef(cls);
        env->DeleteLocalRef(jdir);
        env->DeleteLocalRef(file_cls);
        env->DeleteLocalRef(dir);
    }
    env->DeleteLocalRef(act_cls);
    if (parent)
        env->DeleteLocalRef(parent);
    if (jni_failed(env) || !loader)
    {
        DIL_LOGE("input method bridge: the dex did not load");
        return false;
    }

    jclass const    loader_cls = env->GetObjectClass(loader);
    jmethodID const load_class = env->GetMethodID(loader_cls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring const   name       = env->NewStringUTF("dil.DilInputView");
    jclass const    view_cls   = (jclass)env->CallObjectMethod(loader, load_class, name);
    env->DeleteLocalRef(name);
    env->DeleteLocalRef(loader_cls);
    env->DeleteLocalRef(loader);
    if (jni_failed(env) || !view_cls)
    {
        DIL_LOGE("input method bridge: no dil.DilInputView in the dex");
        return false;
    }

    static const JNINativeMethod kNatives[] = {
        { "nativeState",  "(ILjava/lang/String;IIII)V", (void*)&ime_native_state },
        { "nativeAction", "(II)V",                     (void*)&ime_native_action },
        { "nativeKeyboard", "(I)V",                    (void*)&ime_native_keyboard },
        { "nativeInsets",   "()V",                     (void*)&ime_native_insets },
        { "nativeDrag",     "(IFFZ)V",                 (void*)&drag_native },
    };
    if (env->RegisterNatives(view_cls, kNatives, (jint)(sizeof kNatives / sizeof kNatives[0])) != 0 || jni_failed(env))
    {
        DIL_LOGE("input method bridge: RegisterNatives failed");
        return false;
    }
    b.show      = env->GetStaticMethodID(view_cls, "show", "(Landroid/app/Activity;IIILjava/lang/String;II)V");
    b.hide      = env->GetStaticMethodID(view_cls, "hide", "(Landroid/app/Activity;)V");
    b.set_state = env->GetStaticMethodID(view_cls, "setState", "(Landroid/app/Activity;Ljava/lang/String;IIZ)V");
    if (jni_failed(env) || !b.show || !b.hide || !b.set_state)
    {
        DIL_LOGE("input method bridge: DilInputView lacks show, hide or setState");
        return false;
    }
    // Optional: an editor works without it, and the insets fall back to polling.
    b.watch_insets = env->GetStaticMethodID(view_cls, "watchInsets", "(Landroid/app/Activity;)V");
    if (jni_failed(env))
        b.watch_insets = nullptr;
    b.start_drag = env->GetStaticMethodID(view_cls, "startDrag",
        "(Landroid/app/Activity;[Ljava/lang/String;[Ljava/lang/String;[Ljava/lang/String;)V");
    if (jni_failed(env))
        b.start_drag = nullptr;
    b.view_class = (jclass)env->NewGlobalRef(view_cls);
    env->DeleteLocalRef(view_cls);
    b.loaded = true;
    DIL_LOGI("input method bridge loaded, %u bytes of dex", android::kInputDexSize);
    return true;
}

} // namespace

namespace android {

// On the render thread, the first time the bars are changed: loads the dex if
// no editor has yet and has the decor view report its insets from now on.
// False where the app carries no dex (or it would not load), and poll() keeps
// its settle window.
bool start_insets_watch()
{
    JNIEnv* const env = jni();
    if (!env || !g_state.activity || !ime_load(env) || !ime().watch_insets)
        return false;
    env->CallStaticVoidMethod(ime().view_class, ime().watch_insets, g_state.activity->clazz);
    if (jni_failed(env))
    {
        DIL_LOGE("insets: watchInsets failed, polling instead");
        return false;
    }
    DIL_LOGI("insets: the decor view reports them");
    return true;
}

//-----------------------------------------------------------------------------
// An Automatic drag going out
//-----------------------------------------------------------------------------
//
// DilInputView.startDrag() makes it the decor view's View.startDragAndDrop()
// on the UI thread, global, with its URIs readable by whoever takes it: a file
// URL under the files directory goes as the FileProvider's content: URI (the
// app needs FILE_PROVIDER for another app to read it), a file anywhere else is
// left out, and any other URL goes as it is. The system has the finger from
// there, and cancels the press it was in. What the decor view hears of it is
// taken here, a frame at a time, from the frame task installed as it starts.

namespace {

void (*g_drag_ended)(bool dropped) = nullptr;
void (*g_drag_over)(int what, dil::Vec2 at) = nullptr;

void drag_pump()
{
    std::vector<DragReport> reports;
    {
        std::lock_guard<std::mutex> hold(g_drag_lock);
        reports.swap(g_drag_reports);
    }
    for (const DragReport& r : reports)
    {
        if (r.what >= 1 && r.what <= 3)
        {
            if (g_drag_over)
                g_drag_over(r.what, dil::Vec2(r.x, r.y));
        }
        else if (r.what == 4)
        {
            if (g_drag_over)
                g_drag_over(2, dil::Vec2(0.0f, 0.0f));
            g_drag_over = nullptr;
            if (void (*ended)(bool) = g_drag_ended)
            {
                g_drag_ended = nullptr;
                ended(r.result);
            }
        }
    }
}

jobjectArray java_strings(JNIEnv* env, const std::vector<std::string>& v)
{
    jclass const       cls = env->FindClass("java/lang/String");
    jobjectArray const out = env->NewObjectArray((jsize)v.size(), cls, nullptr);
    for (size_t i = 0; out && i < v.size(); ++i)
    {
        jstring const s = java_string(env, v[i]);
        env->SetObjectArrayElement(out, (jsize)i, s);
        if (s)
            env->DeleteLocalRef(s);
    }
    env->DeleteLocalRef(cls);
    return out;
}

bool drag_out_hook(const dil::DragOut& out)
{
    JNIEnv* const env = jni();
    if (!env || !g_state.activity || !ime_load(env) || !ime().start_drag || g_drag_ended)
        return false;
    std::vector<std::string> mimes, texts, uris;
    for (const auto& kv : out.data)
    {
        mimes.push_back(kv.first);
        texts.push_back(kv.second);
    }
    const std::string files = g_state.activity->internalDataPath ? g_state.activity->internalDataPath : "";
    for (const std::string& u : out.urls)
    {
        if (u.compare(0, 7, "file://") != 0)
        {
            uris.push_back(u);
            continue;
        }
        std::string path;
        for (size_t i = 7; i < u.size(); ++i)
        {
            // "%zz" is not an escape: strtol read it as 0, a NUL in the path.
            if (u[i] == '%' && i + 2 < u.size() && isxdigit((unsigned char)u[i + 1]) &&
                isxdigit((unsigned char)u[i + 2]))
            {
                path += (char)strtol(u.substr(i + 1, 2).c_str(), nullptr, 16);
                i += 2;
            }
            else
                path += u[i];
        }
        if (!files.empty() && path.compare(0, files.size() + 1, files + "/") == 0)
        {
            const std::string c = content_uri_for(path.substr(files.size() + 1));
            if (!c.empty())
                uris.push_back(c);
        }
    }
    if (mimes.empty() && uris.empty())
        return false;
    {
        std::lock_guard<std::mutex> hold(g_drag_lock);
        g_drag_reports.clear();
    }
    g_drag_ended = out.ended;
    g_drag_over  = out.over;
    dil::add_frame_task_hook(&drag_pump);
    jobjectArray const jm = java_strings(env, mimes);
    jobjectArray const jt = java_strings(env, texts);
    jobjectArray const ju = java_strings(env, uris);
    env->CallStaticVoidMethod(ime().view_class, ime().start_drag, g_state.activity->clazz, jm, jt, ju);
    const bool failed = jni_failed(env);
    for (jobjectArray a : { jm, jt, ju })
        if (a)
            env->DeleteLocalRef(a);
    if (failed)
    {
        DIL_LOGE("drag out: startDrag failed");
        g_drag_ended = nullptr;
        g_drag_over  = nullptr;
        return false;
    }
    return true;
}

} // namespace
} // namespace android

namespace {

// Android's EditorInfo.inputType for an editor, from its echo mode and the input
// method hints.
int input_type_of(const TextInput& t)
{
    const int  h      = t.input_method_hints;
    const bool hidden = t.echo_mode != TextInput::EchoMode::Normal || (h & 0x1);
    if (h & 0x10000)                                   // ImhDigitsOnly
        return 0x2 | (hidden ? 0x10 : 0);
    if (h & 0x20000)                                   // ImhFormattedNumbersOnly
        return 0x2 | 0x1000 | 0x2000 | (hidden ? 0x10 : 0);
    if (h & 0x100000)                                  // ImhDialableCharactersOnly
        return 0x3;
    if (h & 0x80)                                      // ImhDate
        return 0x4 | 0x10;
    if (h & 0x100)                                     // ImhTime
        return 0x4 | 0x20;

    int type = 0x1;                                    // TYPE_CLASS_TEXT
    if (h & 0x200000)      type |= 0x20;               // an email address
    else if (h & 0x400000) type |= 0x10;               // a URI
    if (hidden)
        type = (type & ~0xFF0) | 0x80;                 // a password
    if (h & (0x40 | 0x2))
        type |= 0x80000;                               // no suggestions
    if (h & (0x10 | 0x40000))
        type |= 0x1000;                                // capitals
    else if (!(h & (0x4 | 0x20 | 0x80000)) && !hidden)
        type |= 0x4000;                                // a capital to start each sentence
    if ((h & 0x400) || t.multi_line())
        type |= 0x20000;                               // more than one line
    return type;
}

int ime_options_of(const TextInput& t)
{
    // Done -- or, for more than one line, an Enter that types a break -- and
    // never the full-screen extracted editor a landscape phone shows.
    int o = (t.multi_line() ? 0x1 | 0x40000000 : 0x6) | 0x10000000 | 0x2000000;
    if (t.input_method_hints & 0x2)
        o |= 0x1000000;                                // nothing learned from it
    return o;
}

int utf16_units(const std::u32string& s, int cps)
{
    int n = 0;
    for (int i = 0; i < cps && i < (int)s.size(); ++i)
        n += s[(size_t)i] > 0xFFFF ? 2 : 1;
    return n;
}

void ime_send(JNIEnv* env, TextInput& editor, jmethodID method, bool restart)
{
    ImeBridge&           b    = ime();
    const std::string&   utf8 = editor.text();
    const std::u32string cps  = utf32_of(utf8);
    jstring const        text = java_string(env, utf8);
    const int            ss   = utf16_units(cps, editor.selection_start());
    const int            se   = utf16_units(cps, editor.selection_end());
    jobject const        act  = android::g_state.activity->clazz;
    if (method == b.show)
        env->CallStaticVoidMethod(b.view_class, method, act, (jint)b.session, input_type_of(editor),
                                  ime_options_of(editor), text, ss, se);
    else
        env->CallStaticVoidMethod(b.view_class, method, act, text, ss, se, (jboolean)restart);
    env->DeleteLocalRef(text);
    jni_failed(env);
}

} // namespace

void ime_show(TextInput& editor)
{
    ImeBridge& b = ime();
    b.target     = &editor;
    {
        std::lock_guard<std::mutex> hold(b.lock);
        b.pending = false;
        b.actions.clear();
        ++b.session;
    }
    JNIEnv* const env = android::jni();
    if (env && ime_load(env))
        ime_send(env, editor, b.show, false);
}

void ime_hide(TextInput& editor)
{
    ImeBridge& b = ime();
    if (b.target != &editor)
        return;
    b.target = nullptr;
    {
        std::lock_guard<std::mutex> hold(b.lock);
        b.pending = false;
        b.actions.clear();
    }
    JNIEnv* const env = android::jni();
    if (!env || !b.loaded)
        return;
    env->CallStaticVoidMethod(b.view_class, b.hide, android::g_state.activity->clazz);
    jni_failed(env);
}

void ime_update(TextInput& editor, bool restart)
{
    ImeBridge& b = ime();
    if (b.target != &editor || !b.loaded)
        return;
    {
        // Whatever the input method sent before this is stale now: the editor wins.
        std::lock_guard<std::mutex> hold(b.lock);
        b.pending = false;
    }
    if (JNIEnv* const env = android::jni())
        ime_send(env, editor, b.set_state, restart);
}

void ime_poll(TextInput& editor)
{
    ImeBridge& b = ime();
    if (b.target != &editor || !b.loaded)
        return;

    std::u32string   text;
    int              ss = 0, se = 0, cs = -1, ce = -1;
    bool             have = false;
    std::vector<int> actions;
    {
        std::lock_guard<std::mutex> hold(b.lock);
        if (b.pending)
        {
            text      = std::move(b.text);
            ss        = b.sel_start;
            se        = b.sel_end;
            cs        = b.compose_start;
            ce        = b.compose_end;
            b.pending = false;
            have      = true;
        }
        actions.swap(b.actions);
    }
    if (have)
        editor.ime_apply(text, ss, se, cs, ce);
    for (size_t i = 0; i < actions.size(); ++i)
        editor.ime_action();
}

//-----------------------------------------------------------------------------
// Accessibility
//-----------------------------------------------------------------------------
//
// dil.DilAccessView, carried as dex alongside the input method bridge (the
// same kInputDex blob -- dex_to_cpp.cmake bundles every class javac wrote).
// Added once, at startup, as an always-present overlay; a real
// AccessibilityNodeProvider virtualizes whatever dil::a11y::tree() finds.

namespace android {
namespace {

// Only for an app with dil_app(... ACCESSIBILITY) (dil/cmake/dil_a11y.cmake):
// without it DilAccessView is not in the dex and accessibility_init() and
// accessibility_push() below do nothing.
#if DIL_ACCESSIBILITY
struct A11yBridge
{
    bool      tried      = false;
    bool      loaded     = false;
    jclass    view_class = nullptr;   // a global reference
    jmethodID init_m     = nullptr;
    jmethodID set_tree_m = nullptr;

    // Whether any accessibility service is running, as DilAccessView hears it
    // from AccessibilityManager (nativeSetActive, on the UI thread). Until one
    // is, the tree is neither walked nor pushed: TalkBack off costs a frame
    // one atomic load. `resend` asks the next push for the whole tree, as a
    // service that just started has seen none of it.
    std::atomic<bool> active{ false };
    std::atomic<bool> resend{ false };

    // The tree last pushed: what a queued click's virtual-view id looks up to
    // find where, on screen, to tap. Render-thread-only: written by
    // accessibility_push() and read only while draining pending_clicks, both
    // on the render thread -- see the note on `lock` below for why a click
    // itself cannot go straight through to dil::input from here.
    std::vector<dil::a11y::Node> last;

    // nativeClick() is a registered native called by Android's accessibility
    // framework, which runs AccessibilityNodeProvider callbacks on the UI
    // thread -- a different thread from the one running android_main() and
    // dil::input's event queue (see android_native_app_glue). dil::input::
    // press()/release() push into a plain std::vector with no locking of its
    // own (the render thread alone drains it in begin_frame()), so calling
    // them directly from nativeClick() would be an unguarded cross-thread
    // race -- exactly what ImeBridge's own lock above exists to avoid for the
    // input method's callbacks. A queued node id is drained once a frame, on
    // the render thread, by accessibility_push(), the same poll-once-a-frame
    // shape ime_poll() already uses.
    std::mutex       lock;
    std::vector<int> pending_clicks;
    // Slider steps, queued the same way: node id and +1 or -1.
    std::vector<std::pair<int, int>> pending_adjusts;
};

A11yBridge& a11y()
{
    static A11yBridge b;
    return b;
}
#endif // DIL_ACCESSIBILITY

// The class-loading half of ime_load(), kept apart so neither bridge's own
// working path is disturbed by factoring for the other's sake; the two
// classes still share one dex (kInputDex), loaded twice rather than cached
// once, which costs a handful of JNI calls at startup and nothing after.
jclass load_class(JNIEnv* env, const char* dotted_name, const char* dex_file_name,
                  const unsigned char* dex = kInputDex, unsigned int dex_size = kInputDexSize)
{
    jobject const          activity   = context();
    const int              sdk        = sdk_version();
    jclass const           act_cls    = env->GetObjectClass(activity);
    jmethodID const        get_loader = env->GetMethodID(act_cls, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject const          parent     = env->CallObjectMethod(activity, get_loader);

    jobject loader = nullptr;
    if (sdk >= 26)
    {
        jobject const   buffer = env->NewDirectByteBuffer((void*)dex, (jlong)dex_size);
        jclass const    cls    = env->FindClass("dalvik/system/InMemoryDexClassLoader");
        jmethodID const ctor   = env->GetMethodID(cls, "<init>", "(Ljava/nio/ByteBuffer;Ljava/lang/ClassLoader;)V");
        loader = env->NewObject(cls, ctor, buffer, parent);
        env->DeleteLocalRef(cls);
        env->DeleteLocalRef(buffer);
    }
    else
    {
        jmethodID const   get_cache = env->GetMethodID(act_cls, "getCodeCacheDir", "()Ljava/io/File;");
        jobject const     dir       = env->CallObjectMethod(activity, get_cache);
        jclass const      file_cls  = env->FindClass("java/io/File");
        jmethodID const   absolute  = env->GetMethodID(file_cls, "getAbsolutePath", "()Ljava/lang/String;");
        jstring const     jdir      = (jstring)env->CallObjectMethod(dir, absolute);
        const std::string path      = utf8_string(env, jdir) + "/" + dex_file_name;
        unlink(path.c_str());
        if (FILE* const f = fopen(path.c_str(), "wb"))
        {
            fwrite(dex, 1, dex_size, f);
            fclose(f);
            chmod(path.c_str(), 0444);
        }
        jclass const    cls   = env->FindClass("dalvik/system/DexClassLoader");
        jmethodID const ctor  = env->GetMethodID(cls, "<init>",
            "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/ClassLoader;)V");
        jstring const   jpath = java_string(env, path);
        loader = env->NewObject(cls, ctor, jpath, jdir, nullptr, parent);
        env->DeleteLocalRef(jpath);
        env->DeleteLocalRef(cls);
        env->DeleteLocalRef(jdir);
        env->DeleteLocalRef(file_cls);
        env->DeleteLocalRef(dir);
    }
    env->DeleteLocalRef(act_cls);
    // The parent loader and the new one are only needed to find the class (which
    // keeps its own loader alive): not left as local references -- a worker
    // thread's are not freed until it ends, and a failed load repeated made
    // two more each time.
    if (parent)
        env->DeleteLocalRef(parent);
    if (jni_failed(env) || !loader)
        return nullptr;

    jclass const    loader_cls = env->GetObjectClass(loader);
    jmethodID const load_m     = env->GetMethodID(loader_cls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring const   name       = env->NewStringUTF(dotted_name);
    jclass const    cls        = (jclass)env->CallObjectMethod(loader, load_m, name);
    env->DeleteLocalRef(name);
    env->DeleteLocalRef(loader_cls);
    env->DeleteLocalRef(loader);
    if (jni_failed(env) || !cls)
        return nullptr;
    return cls;
}

#if DIL_ACCESSIBILITY
// A tap, synthesized at the clicked node's own centre -- the same
// press-then-release input::press()/release() pair the desktop preview's
// --tap flag drives, so a virtual click behaves like a finger would: it
// starts a MouseArea's ripple, runs its onClicked, everything a real touch
// does. `t` is this bridge's own clock, not the touch stream's -- a synthetic
// click never shares a pointer id with a real finger (see kSyntheticPointer),
// so the two clocks never need to agree.
constexpr int32_t kSyntheticPointer = 0x7ffffff0;

double now_seconds()
{
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// Called on the UI thread (see A11yBridge::lock above) -- only ever queues
// the id; accessibility_push() does the actual tap, on the render thread.
void JNICALL a11y_native_click(JNIEnv*, jclass, jint node_id)
{
    A11yBridge& b = a11y();
    std::lock_guard<std::mutex> hold(b.lock);
    b.pending_clicks.push_back((int)node_id);
    wake();
}

// Called on the UI thread, as a click is: a slider node stepped. Queued for
// accessibility_push(), which hands it to the frame as input::adjust().
void JNICALL a11y_native_adjust(JNIEnv*, jclass, jint node_id, jint dir)
{
    A11yBridge& b = a11y();
    std::lock_guard<std::mutex> hold(b.lock);
    b.pending_adjusts.emplace_back((int)node_id, (int)dir);
    wake();
}

// Called on the UI thread: a service started or stopped (DilAccessView's
// AccessibilityStateChangeListener, and once from init()).
void JNICALL a11y_native_set_active(JNIEnv*, jclass, jboolean on)
{
    A11yBridge& b = a11y();
    const bool was = b.active.exchange(on != JNI_FALSE);
    // Accessible.name and .description are worked out only while a service
    // reads them; turned on, every screen works them out again (dil.h).
    dil::a11y::set_names_wanted(on != JNI_FALSE);
    if ((on != JNI_FALSE) != was)
        DIL_LOGI("accessibility: %s", on ? "a service is on, the tree is pushed" : "no service, nothing walked");
    if (on && !was)
    {
        b.resend = true;
        wake();   // the next frame pushes the tree
    }
}

bool a11y_load(JNIEnv* env)
{
    A11yBridge& b = a11y();
    if (b.tried)
        return b.loaded;
    b.tried = true;
    if (kInputDexSize == 0)
        return false;   // dil_input_dex_none.cpp: no javac/d8 at build time

    jclass const cls = load_class(env, "dil.DilAccessView", "dil_access.dex");
    if (!cls)
    {
        DIL_LOGE("accessibility bridge: no dil.DilAccessView in the dex");
        return false;
    }

    static const JNINativeMethod kNatives[] = {
        { "nativeClick",     "(I)V", (void*)&a11y_native_click },
        { "nativeAdjust",    "(II)V", (void*)&a11y_native_adjust },
        { "nativeSetActive", "(Z)V", (void*)&a11y_native_set_active },
    };
    if (env->RegisterNatives(cls, kNatives, (jint)(sizeof kNatives / sizeof kNatives[0])) != 0 || jni_failed(env))
    {
        DIL_LOGE("accessibility bridge: RegisterNatives failed");
        return false;
    }
    b.init_m     = env->GetStaticMethodID(cls, "init", "(Landroid/app/Activity;)V");
    b.set_tree_m = env->GetStaticMethodID(cls, "setTree",
        "(Landroid/app/Activity;[I[Ljava/lang/String;[Ljava/lang/String;IILjava/lang/String;Ljava/lang/String;)V");
    if (jni_failed(env) || !b.init_m || !b.set_tree_m)
    {
        DIL_LOGE("accessibility bridge: DilAccessView lacks init or setTree");
        return false;
    }
    b.view_class = (jclass)env->NewGlobalRef(cls);
    env->DeleteLocalRef(cls);
    b.loaded = true;
    DIL_LOGI("accessibility bridge loaded");
    return true;
}
#endif // DIL_ACCESSIBILITY

// dex_class()'s: namespace scope rather than function-local statics, since
// the build has -fno-threadsafe-statics and a network worker (DilTrustAll) or
// dil::secret may be the first to ask, on its own thread.
std::mutex                                  g_dex_lock;
std::vector<std::pair<std::string, jclass>> g_dex_loaded;

} // namespace

jclass dex_class(JNIEnv* env, const char* dotted_name)
{
    return dex_class(env, dotted_name, kInputDex, kInputDexSize);
}

jclass dex_class(JNIEnv* env, const char* dotted_name, const unsigned char* dex, unsigned int dex_size)
{
    if (!env || !dotted_name || !dex || dex_size == 0 || !context())
        return nullptr;

    std::mutex&                                  lock   = g_dex_lock;
    std::vector<std::pair<std::string, jclass>>& loaded = g_dex_loaded;
    std::lock_guard<std::mutex>                  guard(lock);
    for (const auto& l : loaded)
        if (l.first == dotted_name)
            return l.second;

    // A file of its own per class on the API 24/25 path, so two threads
    // loading two classes never write the same file.
    std::string file = "dil_";
    for (const char* p = dotted_name; *p; ++p)
        file += *p == '.' ? '_' : *p;
    file += ".dex";

    jclass const local = load_class(env, dotted_name, file.c_str(), dex, dex_size);
    if (!local)
    {
        if (env->ExceptionCheck())
            env->ExceptionClear();
        // Remembered: a class that is not in this dex (or a dex that will not
        // load) stays so, and each retry built a whole new class loader over
        // the dex -- and, below API 26, wrote the file again.
        loaded.emplace_back(dotted_name, nullptr);
        return nullptr;
    }
    jclass const global = (jclass)env->NewGlobalRef(local);
    env->DeleteLocalRef(local);
    loaded.emplace_back(dotted_name, global);
    return global;
}

void accessibility_init()
{
    // Nothing reads Accessible.name or .description until a service says it
    // runs (a11y_native_set_active, called from init() below with what
    // AccessibilityManager says, the first time; an activity made again keeps
    // the view, and what it heard last); an app without the module has none.
#if DIL_ACCESSIBILITY
    dil::a11y::set_names_wanted(a11y().active.load());
#else
    dil::a11y::set_names_wanted(false);
#endif
#if DIL_ACCESSIBILITY
    JNIEnv* const env = jni();
    if (!env || !a11y_load(env))
        return;
    A11yBridge& b = a11y();
    env->CallStaticVoidMethod(b.view_class, b.init_m, g_state.activity->clazz);
    jni_failed(env);
    // TalkBack's slider steps reach the controls (nativeAdjust).
    dil::a11y::enable_adjust();
#endif
}

void accessibility_push(Item& root)
{
#if DIL_ACCESSIBILITY
    A11yBridge& b = a11y();
    if (!b.loaded)
        return;
    // No screen reader running: nothing walked, nothing kept.
    if (!b.active.load())
    {
        if (!b.last.empty())
            std::vector<dil::a11y::Node>().swap(b.last);
        return;
    }
    // One just started: the whole tree, whether or not it changed.
    if (b.resend.exchange(false))
        b.last.clear();

    // Taps queued since the last frame, against the tree as it stood when
    // each one was made -- not this frame's fresh rebuild below, which may
    // already have moved or removed the node a screen-reader user tapped.
    std::vector<int> clicks;
    std::vector<std::pair<int, int>> adjusts;
    {
        std::lock_guard<std::mutex> hold(b.lock);
        clicks.swap(b.pending_clicks);
        adjusts.swap(b.pending_adjusts);
    }
    // A slider step goes to the node's item, which the frame checks is still
    // in the tree before it follows it (dil::a11y::adjust_item).
    for (const std::pair<int, int>& a : adjusts)
        if (a.first >= 0 && (size_t)a.first < b.last.size())
            input::adjust(b.last[(size_t)a.first].item, a.second, now_seconds());
    for (int node_id : clicks)
    {
        if (node_id < 0 || (size_t)node_id >= b.last.size())
            continue;
        const dil::a11y::Node& n = b.last[(size_t)node_id];
        const float             x = n.bounds.x + n.bounds.w * 0.5f;
        const float             y = n.bounds.y + n.bounds.h * 0.5f;
        const double            t = now_seconds();
        input::press(kSyntheticPointer, x, y, t);
        input::release(kSyntheticPointer, x, y, t);
    }

    // A popup, menu or drawer opening or closing: TalkBack's
    // focus moves into it, or back to what opened it, and the pane is said.
    dil::a11y::Change change;
    if (!dil::a11y::rebuild(root, b.last, change))
        return;   // unchanged since the last push: nothing to tell Java

    JNIEnv* const env = jni();
    if (!env)
        return;

    const jsize   n       = (jsize)b.last.size();
    jclass const  str_cls = env->FindClass("java/lang/String");
    std::vector<jint> packed((size_t)n * 7);
    jobjectArray names = env->NewObjectArray(n, str_cls, nullptr);
    jobjectArray descs = env->NewObjectArray(n, str_cls, nullptr);
    env->DeleteLocalRef(str_cls);
    for (jsize i = 0; i < n; ++i)
    {
        const dil::a11y::Node& node = b.last[(size_t)i];
        jint* const             p    = &packed[(size_t)i * 7];
        p[0] = node.parent;
        p[1] = (jint)node.role;
        p[2] = (node.checkable ? 1 : 0) | (node.checked ? 2 : 0) |
               (node.enabled ? 4 : 0) | (node.clickable ? 8 : 0) | (node.adjustable ? 16 : 0);
        p[3] = (jint)node.bounds.x;
        p[4] = (jint)node.bounds.y;
        p[5] = (jint)(node.bounds.x + node.bounds.w);
        p[6] = (jint)(node.bounds.y + node.bounds.h);

        jstring const jname = java_string(env, node.name);
        jstring const jdesc = java_string(env, node.description);
        env->SetObjectArrayElement(names, i, jname);
        env->SetObjectArrayElement(descs, i, jdesc);
        env->DeleteLocalRef(jname);
        env->DeleteLocalRef(jdesc);
    }

    jintArray jpacked = env->NewIntArray((jsize)packed.size());
    env->SetIntArrayRegion(jpacked, 0, (jsize)packed.size(), packed.data());

    jstring const jpane = java_string(env, change.pane);
    // An AlertMessage that appeared or changed (a toast): said by TalkBack
    // where it is, through announceForAccessibility.
    jstring const jsay  = java_string(env, change.announce);
    env->CallStaticVoidMethod(b.view_class, b.set_tree_m, g_state.activity->clazz, jpacked, names, descs,
                              (jint)change.focus, (jint)(change.opened ? 1 : change.closed ? 2 : 0), jpane, jsay);
    jni_failed(env);
    env->DeleteLocalRef(jpane);
    env->DeleteLocalRef(jsay);

    env->DeleteLocalRef(jpacked);
    env->DeleteLocalRef(names);
    env->DeleteLocalRef(descs);
#else
    (void)root;
#endif
}

//-----------------------------------------------------------------------------
// Platform.vibrate(): the system Vibrator
//-----------------------------------------------------------------------------

// activity.getSystemService("vibrator"), then VibrationEffect.createOneShot()
// where the API has it (26) and the one-argument vibrate(long) below that --
// tried rather than chosen by the SDK level, so one APK runs on both. Any
// Java exception (no permission, no service) is cleared and the pulse is
// simply not felt: feedback is never worth a crash.
// The system Vibrator from whichever Context is attached (the activity's, or
// the headless one), with hasVibrator() checked; null with neither or none.
namespace {
jobject vibrator_of(JNIEnv* env)
{
    jobject const ctx = context();
    if (!env || !ctx)
        return nullptr;
    jclass const    ctx_cls = env->GetObjectClass(ctx);
    jmethodID const get_svc = env->GetMethodID(ctx_cls, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
    jstring const   name    = env->NewStringUTF("vibrator");
    jobject const   vib     = get_svc ? env->CallObjectMethod(ctx, get_svc, name) : nullptr;
    env->DeleteLocalRef(name);
    env->DeleteLocalRef(ctx_cls);
    if (env->ExceptionCheck() || !vib)
    {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    jclass const    vib_cls = env->GetObjectClass(vib);
    jmethodID const has     = env->GetMethodID(vib_cls, "hasVibrator", "()Z");
    const bool      ok      = has && env->CallBooleanMethod(vib, has) && !env->ExceptionCheck();
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(vib_cls);
    if (!ok)
    {
        env->DeleteLocalRef(vib);
        return nullptr;
    }
    return vib;
}
} // namespace

void vibrate_pattern(const std::vector<int>& ms, int repeat_from)
{
    JNIEnv* const env = jni_thread();
    jobject const vib = vibrator_of(env);
    if (!vib)
        return;
    jlongArray const arr = env->NewLongArray((jsize)ms.size());
    {
        std::vector<jlong> v(ms.begin(), ms.end());
        env->SetLongArrayRegion(arr, 0, (jsize)v.size(), v.data());
    }
    jclass const vib_cls = env->GetObjectClass(vib);
    bool         done    = false;
    jclass const effect_cls = env->FindClass("android/os/VibrationEffect");
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (effect_cls && sdk_version() >= 26)
    {
        jmethodID const waveform = env->GetStaticMethodID(effect_cls, "createWaveform", "([JI)Landroid/os/VibrationEffect;");
        jobject const   effect   = waveform ? env->CallStaticObjectMethod(effect_cls, waveform, arr, (jint)repeat_from) : nullptr;
        if (effect && !env->ExceptionCheck())
        {
            // Alarm attributes: the buzz follows the alarm channel, so a silenced
            // ringer or Do Not Disturb (where alarms are let through) keeps it.
            jobject attrs = nullptr;
            if (jclass const ab_cls = env->FindClass("android/media/AudioAttributes$Builder"))
            {
                jmethodID const ctor  = env->GetMethodID(ab_cls, "<init>", "()V");
                jmethodID const usage = env->GetMethodID(ab_cls, "setUsage", "(I)Landroid/media/AudioAttributes$Builder;");
                jmethodID const build = env->GetMethodID(ab_cls, "build", "()Landroid/media/AudioAttributes;");
                jobject const   b     = ctor ? env->NewObject(ab_cls, ctor) : nullptr;
                if (b && usage && build)
                {
                    jobject const b2 = env->CallObjectMethod(b, usage, (jint)4);   // USAGE_ALARM
                    attrs = b2 ? env->CallObjectMethod(b2, build) : nullptr;
                    if (b2) env->DeleteLocalRef(b2);
                }
                if (b) env->DeleteLocalRef(b);
                env->DeleteLocalRef(ab_cls);
            }
            if (env->ExceptionCheck()) { env->ExceptionClear(); attrs = nullptr; }
            jmethodID const play = attrs ? env->GetMethodID(vib_cls, "vibrate", "(Landroid/os/VibrationEffect;Landroid/media/AudioAttributes;)V")
                                         : env->GetMethodID(vib_cls, "vibrate", "(Landroid/os/VibrationEffect;)V");
            if (play && !env->ExceptionCheck())
            {
                if (attrs) env->CallVoidMethod(vib, play, effect, attrs);
                else       env->CallVoidMethod(vib, play, effect);
                done = !env->ExceptionCheck();
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (attrs) env->DeleteLocalRef(attrs);
        }
        if (effect) env->DeleteLocalRef(effect);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (effect_cls) env->DeleteLocalRef(effect_cls);
    if (!done)
    {
        jmethodID const old = env->GetMethodID(vib_cls, "vibrate", "([JI)V");
        if (old) env->CallVoidMethod(vib, old, arr, (jint)repeat_from);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    env->DeleteLocalRef(arr);
    env->DeleteLocalRef(vib_cls);
    env->DeleteLocalRef(vib);
}

void stop_vibration()
{
    JNIEnv* const env = jni_thread();
    jobject const vib = vibrator_of(env);
    if (!vib)
        return;
    jclass const    vib_cls = env->GetObjectClass(vib);
    jmethodID const cancel  = env->GetMethodID(vib_cls, "cancel", "()V");
    if (cancel) env->CallVoidMethod(vib, cancel);
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(vib_cls);
    env->DeleteLocalRef(vib);
}

void vibrate(int ms)
{
    JNIEnv* const env = jni();
    if (!env || !g_state.activity || ms <= 0)
        return;

    jobject const   activity = g_state.activity->clazz;
    jclass const    ctx_cls  = env->GetObjectClass(activity);
    jmethodID const get_svc  = env->GetMethodID(ctx_cls, "getSystemService",
                                                "(Ljava/lang/String;)Ljava/lang/Object;");
    jstring const   name     = env->NewStringUTF("vibrator");
    jobject const   vib      = get_svc ? env->CallObjectMethod(activity, get_svc, name) : nullptr;
    env->DeleteLocalRef(name);
    env->DeleteLocalRef(ctx_cls);
    if (env->ExceptionCheck() || !vib)
    {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }

    jclass const    vib_cls = env->GetObjectClass(vib);
    jmethodID const has     = env->GetMethodID(vib_cls, "hasVibrator", "()Z");
    if (!has || !env->CallBooleanMethod(vib, has) || env->ExceptionCheck())
    {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(vib_cls);
        env->DeleteLocalRef(vib);
        return;
    }

    bool         done       = false;
    jclass const effect_cls = env->FindClass("android/os/VibrationEffect");
    if (env->ExceptionCheck())
        env->ExceptionClear();
    if (effect_cls)
    {
        jmethodID const one_shot = env->GetStaticMethodID(effect_cls, "createOneShot",
                                                          "(JI)Landroid/os/VibrationEffect;");
        jmethodID const play     = env->GetMethodID(vib_cls, "vibrate",
                                                    "(Landroid/os/VibrationEffect;)V");
        if (one_shot && play && !env->ExceptionCheck())
        {
            // -1 is VibrationEffect.DEFAULT_AMPLITUDE.
            jobject const effect = env->CallStaticObjectMethod(effect_cls, one_shot, (jlong)ms, (jint)-1);
            if (effect && !env->ExceptionCheck())
            {
                env->CallVoidMethod(vib, play, effect);
                done = !env->ExceptionCheck();
            }
            if (effect)
                env->DeleteLocalRef(effect);
        }
        if (env->ExceptionCheck())
            env->ExceptionClear();
        env->DeleteLocalRef(effect_cls);
    }
    if (!done)
    {
        jmethodID const old = env->GetMethodID(vib_cls, "vibrate", "(J)V");
        if (old && !env->ExceptionCheck())
            env->CallVoidMethod(vib, old, (jlong)ms);
        if (env->ExceptionCheck())
            env->ExceptionClear();
    }
    env->DeleteLocalRef(vib_cls);
    env->DeleteLocalRef(vib);
}

} // namespace android

} // namespace dil
