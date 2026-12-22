// DIL platform support: Android.
//
// dil/runtime is pure layout and paint -- it knows about rectangles and draw
// lists and nothing else. This is the other half: the platform facts a host
// has to feed it, which on Android means system-bar geometry.
//
// It lives here rather than in the app because it is not app logic. Every DIL
// screen on Android needs the same answer to "where is it actually safe to
// draw", and none of them should be reimplementing JNI to find out.
//
// Built into the dil_support library, which dil_add_ui() links into the app.
// It is device code, cross-compiled with the app and with the app's flags --
// nothing here runs on the build machine.
#pragma once

#include <android/input.h>
#include <android/native_activity.h>

#include <functional>
#include <string>
#include <vector>

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_screen.h"

namespace dil {
namespace android {

// Device pixels covered by the system on each edge.
struct Insets
{
    int left = 0, top = 0, right = 0, bottom = 0;

    bool empty() const { return left == 0 && top == 0 && right == 0 && bottom == 0; }
};

// Wire up the activity once, from android_main(). detach() drops the cached
// JNIEnv; call it when the activity is going away.
void attach(ANativeActivity* activity);
void detach();

// A JNIEnv for whatever thread is asking.
//
// The cached env the rest of this file uses belongs to the thread attach() was
// called on -- the frame thread -- and a JNIEnv may not cross threads. This
// one attaches the calling thread to the VM if it is not attached already and
// arranges for it to detach itself when it ends, which it must: a thread that
// ends still attached takes the process down. That makes it what a worker
// calls -- dil::net's request threads, and whatever else grows beside them.
//
// Null before attach(), and after detach(). Cheap once a thread has been
// attached: a GetEnv, which is a thread-local read.
JNIEnv* jni_thread();

// UTF-8 to a java.lang.String and back, through String(byte[], "UTF-8") and
// getBytes("UTF-8"). NewStringUTF and GetStringUTFChars speak Java's modified
// UTF-8 instead: an emoji handed to NewStringUTF aborts a debuggable app
// (CheckJNI), and one read back by GetStringUTFChars arrives as a 6-byte
// surrogate pair, which DIL decodes as six U+FFFD (review 2026-11-01b). Any
// thread with an env; the jstring is a local reference the caller deletes.
jstring     java_string(JNIEnv* env, const std::string& utf8);
std::string utf8_string(JNIEnv* env, jstring s);

// A class out of DIL's own embedded dex (dil/support/android/dil/*.java, e.g.
// "dil.DilTrustAll"), as a global reference kept for the life of the process.
// Any thread; loaded once per name. Null when the dex was not built in (no
// JDK at build time) or the class is not in it.
jclass dex_class(JNIEnv* env, const char* dotted_name);

// The same, out of a dex of the caller's own rather than the shared one: a
// module that is linked only when an app names it (dil::bt) carries its Java
// in its own translation unit, so an app that never names it carries none.
// Cached by name alongside the others; empty `dex` is null.
jclass dex_class(JNIEnv* env, const char* dotted_name, const unsigned char* dex, unsigned int dex_size);

// The activity attach() was given -- the Context every getSystemService()
// starts from, for a module of DIL's own that has JNI to do and no business
// knowing how the host found the activity. Null before attach(), and after
// detach(). dil::net's reachability is the first caller.
ANativeActivity* activity();

//-----------------------------------------------------------------------------
// A process with no activity
//-----------------------------------------------------------------------------
//
// A background job, an alarm or a push message can start the app's process
// with no activity in it: the system instantiates a service or a receiver out
// of classes.dex, and that Java loads libmain.so itself. attach_headless()
// gives the rest of this file what attach() would have -- the VM and a
// Context -- so jni_thread(), dex_class(), the dil::platform directories,
// package_id() and dil::net work there too. `context` is the application
// Context; a global reference is kept for the life of the process. Calling it
// again, or with an activity attached, changes nothing the activity gave.
void attach_headless(JavaVM* vm, JNIEnv* env, jobject context);

// The Context everything JNI starts from: the activity when there is one,
// otherwise the one attach_headless() was given. Null with neither.
jobject context();

// Build.VERSION.SDK_INT, from whichever of the two is attached; 0 with neither.
int sdk_version();

// A class out of the APK's own classes.dex (DilNotify, DilWorkService, what a
// dil_app() flag put there) through the Context's class loader -- which, unlike
// FindClass on a thread the VM did not start, sees the app's classes. A local
// reference, or null (and no pending exception) when it is not there.
jclass app_class(JNIEnv* env, const char* dotted_name);

// The directories an activity has on it (internalDataPath and friends) as a
// headless process read them from its Context: 0 files, 1 cache, 2 external.
// Empty before attach_headless().
std::string headless_dir(int which);

// Called on the frame thread each time the activity comes back to the
// foreground (the first time included) -- where a notification tapped while
// the app was away is picked up. At most eight; the same one twice is one.
void add_resume_hook(void (*hook)());

// The device's language as "ll_CC" ("pt_BR"), or "ll" when no country is set,
// from the activity's configuration. Empty before attach(). An activity that
// lists `locale` in its manifest's configChanges keeps running when the
// person changes the system language; config_changed() then re-reads it and
// calls the hook -- on the frame thread -- so an app that follows the system
// language can switch without a restart.
std::string locale();
void        set_locale_hook(void (*hook)(const std::string& locale));

// The person's whole language list, most preferred first, as BCP 47 tags
// ("pt-BR"): Configuration.getLocales(). And a listener for when it changes
// (a reorder counts), beside the app's own hook above; at most eight.
std::vector<std::string> locales();
void                     add_locale_listener(void (*fn)());

// Wakes the thread attach() was called on out of
// ALooper_pollOnce(), from any thread, and remembers that it did until
// take_wake(). attach() makes it DIL's dil::wake_host(), so a picture decoded
// on a worker, the input method's text and TalkBack's clicks each get the
// frame that takes them while the app is otherwise idle.
void wake();
bool take_wake();

// Ask the platform again. Not free -- it is a handful of JNI calls -- so drive
// it with poll() rather than calling it every frame.
void refresh_insets();

// Call once per frame. Refreshes at most every `every_frames` calls, which
// picks up rotation and IME changes without paying for them constantly.
void poll(int every_frames = 30);

Insets insets();

// How far up from the display's bottom edge the soft keyboard reaches, in
// pixels, 0 when there is none. The input method's bridge reports it -- it is
// the one that knows when a keyboard is up -- from the UI thread, and the next
// frame lays the screen out above it: safe_area() takes the larger of this and
// the bottom inset, and Screen.keyboardHeight reads it.
void set_keyboard(int px);
int  keyboard();

// Override whatever the platform reported. Useful when the app deliberately
// draws under the bars, or on a device that reports nothing usable. Once set,
// poll() stops overwriting it.
void set_insets(int left, int top, int right, int bottom);

// Hands a motion event to DIL: every pointer, as dil::input presses, moves and
// releases, with the tool type as the device; a mouse wheel as a wheel. Call it
// from the app's input callback, alongside whatever else handles the event.
// `accept_press`, when given, can turn a press away -- one landing on something
// the host draws over DIL -- and then that pointer's moves and release go
// nowhere either. Anything that is not a motion event is ignored.
void forward_motion(const AInputEvent* event, bool (*accept_press)(float x, float y) = nullptr);

// Hands a key event to DIL, as dil::input::key() with its number, and holds
// on to it: the system hears about it only once a frame has routed it -- see
// finish_keys() -- consumed if a handler accepted it and handed back if nobody
// did. That is the rule for Back and the volume keys, and it costs a key the
// system does act on one frame. `queue` is the queue the event came from, and
// the caller must not finish the event itself when this returns true. False
// for anything that is not a key press or release DIL has a name for.
bool hold_key(AInputQueue* queue, AInputEvent* event);

// After the frame's build(): finishes every key held before it, each as its
// handlers left it.
void finish_keys();

// Finishes every held key now, handled or not, with no frame to route them:
// when the DIL screen goes away, or before the input queue changes.
void release_keys(bool handled);

// Loads the phone's UI face, makes it DIL's default at `default_px`, and
// teaches the font system where /system/fonts keeps the rest: a family a screen
// names -- "sans-serif", "serif", "monospace", or a real one such as
// "NotoSerif" -- is then looked for by Android's file-naming convention, once
// per family, weight and slant. False when the phone has no readable .ttf at
// all, which means text will not draw.
bool use_system_fonts(float default_px);

// The display DIL was given minus the insets. Hand this straight to
// dil::begin_fullscreen(). Falls back to the whole viewport if the insets would
// leave nothing to draw into.
Rect safe_area();

//-----------------------------------------------------------------------------
// Immersive fullscreen and keep-awake
//-----------------------------------------------------------------------------

// Hides the status and navigation bars (sticky immersive: a swipe from the
// edge peeks them and they hide again on their own). JNI against the
// activity's own DecorView -- the same object refresh_insets() already reads
// -- since there is no NDK entry point for system-bar visibility. Idempotent;
// poll() reapplies it while on, since Android restores the bars on its own
// after some system UI (a dialog, a share sheet) has been on screen.
// ApplicationWindow's `visibility: Window.FullScreen` (dil_application_window)
// is what actually calls this from a screen.
void set_immersive(bool on);
bool immersive();

// Dark status and navigation bar icons (`light`: the app behind them is light),
// or light ones -- what the colour hints
// set. The host calls it every frame from Theme.window; only a change reaches
// the main thread. Until the first call the activity theme's own choice holds.
void set_light_system_bars(bool light);

// FLAG_KEEP_SCREEN_ON on the activity's own window: a single NDK call
// (ANativeActivity_setWindowFlags), no JNI. Held only while both `on` and the
// app is in the foreground -- set_lifecycle() re-derives it on every
// foreground/background transition, so a screen that asked for this and then
// gets backgrounded can never keep the display from sleeping.
void set_keep_awake(bool on);
bool keep_awake();

// A haptic pulse of `ms` milliseconds on the system Vibrator; what
// `Platform.vibrate()` reaches through dil::platform (attach() installs it).
// Needs android.permission.VIBRATE; without it, or without a motor, nothing.
void vibrate(int ms);
// A vibration pattern and its end (dil::platform::vibrate_pattern / stop_vibration):
// VibrationEffect.createWaveform with alarm audio attributes from
// API 26, the array call below; through the Context, so it works headless too.
void vibrate_pattern(const std::vector<int>& ms, int repeat_from);
void stop_vibration();

//-----------------------------------------------------------------------------
// The platform, as a .dil reads it
//-----------------------------------------------------------------------------
//
// dil/runtime/dil_screen.h is the portable half: Screen.*, Application.state,
// Clipboard.text and Dil.openUrlExternally(), fed by whatever host runs the
// screen. This is Android's feeding of it. attach() installs the clipboard and
// URL hooks; the rest a host calls from its own loop and command handler.

// density / 160, as the configuration last said: the scale to hand
// dil::begin_fullscreen(). Follows a configuration change -- the display-size
// setting moves it -- rather than being read once at startup.
float scale();

// Re-reads the configuration now: density, the system font scale and the
// dark-mode setting. For APP_CMD_CONFIG_CHANGED; poll() also does it on its
// own countdown, so a host that forgets still catches up within half a
// second. Needs the manifest's configChanges to include what should not
// restart the activity -- orientation, screenSize, density, uiMode, fontScale.
void config_changed();

// Pushes the display into dil::screen, in dp: the size from dil::display(),
// the insets, the density, the font scale and dark mode. Call once a frame,
// after dil::set_display(); everything it writes is a no-op when unchanged, so
// a frame where nothing moved dirties nothing.
void push_screen();

// The app's lifecycle, from the host's APP_CMD_* handling, into
// dil::app::set_state(). Leaving the foreground also flushes the settings
// store, since after that Android may kill the process without a word.
void set_lifecycle(app::State s);

// Opens `file` in the activity's internal storage as the settings store
// `persist property` reads and writes (dil_settings.h). False when there is no
// activity yet. A screen without `persist` never needs this.
bool open_settings(const char* file = "dil.settings");

//-----------------------------------------------------------------------------
// Intents and the FileProvider
//-----------------------------------------------------------------------------
//
// A path here is always relative to the activity's own files directory
// (ANativeActivity::internalDataPath, the same root open_settings() writes
// under, and the one DilFileProvider.java resolves against via
// getContext().getFilesDir()) -- never an absolute path, and never one
// containing "..". These calls are all no-ops (false, or empty) without the
// app both linking FILE_PROVIDER (dil_android_app() in dil/CMakeLists.txt)
// and declaring the <provider> in its own manifest -- see
// dil/support/android/dil/DilFileProvider.java's header comment for the exact
// XML. Building a content:// URI needs no JNI (it is just string
// concatenation against a fixed authority, "<applicationId>.dilfileprovider"),
// but handing one to an Intent does: Uri.parse(), one JNI call, is what
// content_uri_for() and every function below it spend.

// "content://<applicationId>.dilfileprovider/<path>", percent-encoded. Empty
// on failure (JNI unavailable, or the FileProvider was never linked).
std::string content_uri_for(const std::string& path_under_files_dir);

// The app's package name (getPackageName()). Empty before attach(), or when JNI
// is not there. What dil::platform::app_id() answers on a phone.
std::string package_id();

// ACTION_SEND through the system chooser ("Open with" / "Share"): grants the
// receiving app temporary read access to the content:// URI and revokes it
// once that app is done. `chooser_title` empty picks the platform's own
// wording.
bool share_file(const std::string& path_under_files_dir, const std::string& mime_type,
                 const std::string& chooser_title = "");

// The same chooser for text and any number of files under files_dir(): EXTRA_TEXT
// when `text` is not empty, EXTRA_STREAM with one file (ACTION_SEND) or an
// ArrayList of them (ACTION_SEND_MULTIPLE). With no files, a text/plain send.
bool share_items(const std::string& text, const std::vector<std::string>& paths_under_files_dir,
                 const std::string& mime_type, const std::string& chooser_title = "");

//-----------------------------------------------------------------------------
// Activity results (an app F5): dil/support/dil_android_result.cpp
//-----------------------------------------------------------------------------
//
// The system's document picker, document creator and camera answer an
// Activity; DilResultActivity (dil/support/android/dil/DilResultActivity.java,
// the RESULT_ACTIVITY option of dil_android_app(), plus an <activity> in the
// app's manifest) is that activity. Each call below starts one, returns false
// at once when the bridge is not there (and then never calls `done`), and
// otherwise calls `done` exactly once, on the frame thread -- or never, when
// Android killed the process while the picker was up: that answer is dropped.
// Paths are absolute here; the copy runs on a worker, so a large file does not
// hold a frame.

struct DocResult
{
    bool        ok = false;        // false: cancelled, or `error` says why
    std::string path;              // open/capture: the local copy; create: the document's URI
    std::string display_name;      // what the provider calls it ("backup.zip")
    std::string error;             // empty for a plain cancel
};

using DocDone = std::function<void(const DocResult&)>;

// ACTION_OPEN_DOCUMENT for any of `mime_types` (empty: anything), the chosen
// document copied to `dest_path`.
bool open_document(const std::vector<std::string>& mime_types, const std::string& dest_path, DocDone done);

// The same with EXTRA_ALLOW_MULTIPLE: each chosen document copied into the
// app's cache under its own name (made safe, and unique among them). `done`'s
// path holds their paths and display_name their names, one a line.
bool open_documents(const std::vector<std::string>& mime_types, DocDone done);

// ACTION_CREATE_DOCUMENT titled `suggested_name`, typed `mime_type`, and
// `source_path` copied into what the person chose.
bool create_document(const std::string& suggested_name, const std::string& mime_type,
                     const std::string& source_path, DocDone done);

// ACTION_IMAGE_CAPTURE into `path_under_files_dir` (through DilFileProvider,
// so FILE_PROVIDER is needed too). `done`'s path is the absolute path.
bool capture_photo(const std::string& path_under_files_dir, DocDone done);

// ACTION_OPEN_DOCUMENT_TREE: the chosen folder's whole tree copied into
// `dest_dir` (emptied first), leaving out entries named in `skip_names` at
// any depth. `done`'s path is `dest_dir`, its name the folder's.
bool open_document_tree(const std::string& dest_dir, const std::vector<std::string>& skip_names, DocDone done);

// Makes the four above dil::platform's open_file/save_file/capture_photo/
// pick_folder (dil_pick.h). attach() calls it.
void install_pick_hooks();

// One PackageManager.queryIntentActivities() result for ACTION_VIEW of a MIME
// type: enough to both list handlers (label, for a picker DIL draws itself)
// and to reopen one later without asking again (package + activity, an
// explicit ComponentName for open_file()).
struct AppHandler
{
    std::string label;
    std::string package;
    std::string activity;
};

// Every activity that answers to ACTION_VIEW of `mime_type`. Needs the
// matching <queries><intent> entry in the app's manifest (Android 11+ hides
// packages an app never declared curiosity about) -- dil_android_app() does
// not write manifests, so this is the app's own business, same as the
// FileProvider's <provider> entry.
std::vector<AppHandler> query_handlers(const std::string& mime_type);

// The current label for a package/activity pair queried earlier (an app can
// be updated, or uninstalled, between asking and using), for a settings
// screen that remembers "always open with X". Falls back to `package` itself
// once that app is gone.
std::string handler_label(const std::string& package, const std::string& activity);

// ACTION_VIEW of the content:// URI for `path_under_files_dir`, typed
// `mime_type`. `package`/`activity` both empty opens the system chooser;
// both set opens that exact handler directly (an explicit ComponentName,
// FLAG_ACTIVITY_NEW_TASK). False when nothing on the device can open it.
bool open_file(const std::string& path_under_files_dir, const std::string& mime_type,
                const std::string& package = "", const std::string& activity = "");

// checkSelfPermission() against the activity's own Context: true when
// `android_permission` (its fully-qualified manifest name, e.g.
// "android.permission.POST_NOTIFICATIONS") is already granted.
bool has_permission(const std::string& android_permission);

// Asks for runtime permissions -- the system's dialog, when any of them is
// not granted yet -- and calls `done` on the frame thread with whether every
// one of them is granted now. Already granted: `done` runs on the next frame
// with no dialog. Frame thread.
//
// NativeActivity never hears onRequestPermissionsResult, so the answer is read
// back with has_permission() once the dialog has gone: the dialog is an
// activity of its own, so ours pauses under it and resumes after it, and
// set_lifecycle() sees both. A request the system answers without showing
// anything ("don't ask again") pauses nothing, so one that has not paused the
// app within a couple of seconds is read back then. One request is in flight
// at a time; more wait their turn. Also what `Platform.requestPermission()`
// reaches, with no `done`.
void request_permissions(const std::vector<std::string>& android_permissions,
                         std::function<void(bool all_granted)> done);

//-----------------------------------------------------------------------------
// Accessibility
//-----------------------------------------------------------------------------
//
// dil::a11y::tree() (dil/runtime/dil_a11y.h) is the portable half: walking
// Accessible.* into a flat list, which works identically on every platform
// and is what the preview's inspector reads directly, in-process. This is the
// Android half: pushing that list to a real accessibility-service consumer
// (TalkBack, or `adb shell uiautomator dump`) through a Java
// AccessibilityNodeProvider, the same embedded-dex pattern the input method
// bridge uses. A screen with no Accessible.* anywhere still pays for the one
// always-present overlay View accessibility_init() adds (needed so TalkBack
// has something to query at all) but rebuild() then always says "unchanged",
// so nothing more is ever pushed.

// Adds the always-present accessibility overlay View, once. Call after
// attach(); safe to call again, which does nothing.
void accessibility_init();

// Call once a frame, after the screen's build(): rebuilds the tree from
// `root` and pushes it to the Java side only when it actually changed.
void accessibility_push(Item& root);

} // namespace android
} // namespace dil
