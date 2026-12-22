// DIL platform support: the iPhone and iPad.
//
// The UIKit counterpart of dil/support/macos/dil_desktop_cocoa.h, with the same shapes where the two meet
// (dil/support/dil_desktop_host.h) and Android's where they do not: ONE UIWindowScene, one window, one
// UIViewController whose root view is DIL's view (a CAMetalLayer or a CAEAGLLayer for its layer); the touches as
// pointers with their own ids (the path dil::android::forward_motion feeds); the software keyboard through
// UITextInput over a mirror of the focused editor's text (DilInputView.java's counterpart); the keyboard's height,
// the safe area, the system's dark mode and Dynamic Type as the facts Screen.* reads.
//
// The loop is UIKit's own (UIApplicationMain never returns): the host is called back from a run-loop observer just
// before the loop would sleep (loop::init's `frame`), which is where it draws if a frame is due. request() wakes it
// from any thread (a CFRunLoopSource). A CADisplayLink paces frames only while an animation, a fling or a touch is
// going on.
//
// Plain C++ on the outside, so the host (dil/app/dil_app_ios.mm) and the platform services see no Objective-C
// types; pointers to UIKit objects are void*.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_input.h"

namespace dil {
class TextInput;

namespace desktop {
namespace ios {

// What draws into the view: a CAMetalLayer, or a CAEAGLLayer (OpenGL ES 3.0 through EAGL: the bring-up path and
// the fallback where there is no Metal device, decision 7).
enum class Surface { GL, Metal };

// Which part of its life the app is in, as the scene says (decision 5): foreground-active, foreground-inactive
// (the app switcher, a call, Control Centre), background. Mapped onto dil::app::State by the host.
enum class Life { Active, Inactive, Background };

// What the view reports; written by UIKit callbacks on the main thread, read by the host's frame.
struct ViewState
{
    int   fb_w = 0, fb_h = 0;          // the drawable, in pixels
    float scale = 1.0f;                // pixels per point (the screen's nativeScale)
    float pt_w = 0.0f, pt_h = 0.0f;    // the view, in points
    float safe_l = 0.0f, safe_t = 0.0f, safe_r = 0.0f, safe_b = 0.0f;   // safeAreaInsets, points
    float keyboard = 0.0f;             // how much of the view's bottom the keyboard covers, points
    bool  configured = false;          // the view has a size: it may be drawn
    bool  resized = false;             // fb_w / fb_h / scale / the insets changed since the host cleared this
    bool  wants_frame = false;         // an event wants a frame
    bool  dark = false;                // userInterfaceStyle
    float font_scale = 1.0f;           // Dynamic Type, as dil::screen::set_font_scale reads it (Q10)
    bool  clock_24h = false;
    bool  reduce_motion = false;
    Life  life = Life::Inactive;
    bool  scene = false;               // a scene has connected
    bool  gl_pending = false;          // the GL surface must be rebuilt (the view changed size)
    bool  in_animation = false;        // the size is changing inside the system's rotation animation
    dil::input::Session* session = nullptr;
};
ViewState& state();

struct Callbacks
{
    // The scene connected and the view has a drawing surface and a size: the host builds the graphics backend.
    // False (no backend could start) ends the app.
    bool (*scene_ready)() = nullptr;
    // The life changed (decision 5): the host maps it and flushes the settings on the way out.
    void (*life)(Life) = nullptr;
    // The system's look changed: dark mode, Dynamic Type, the locale, the 24-hour setting.
    void (*appearance)() = nullptr;
    // iOS asked for memory back (decision 15).
    void (*low_memory)() = nullptr;
    // Files the system asks the app to open (a document, a share, a URL), at launch or while it runs.
    void (*open_files)(const std::vector<std::string>& paths) = nullptr;
    // A link the app was opened with -- one of its schemes, or a Universal Link (an https URL its associated
    // domains claim). Null: such links go to open_files as they are, as before.
    void (*open_url)(const std::string& url) = nullptr;
    // A notification was tapped: the identifier it carried.
    void (*notification_tap)(const std::string& id, const std::string& payload) = nullptr;
};

// UIApplicationMain with DIL's delegates. Never returns. `surface` is the preferred one: Metal is used only when
// a device exists; the host reads which came out with surface().
int run(int argc, char** argv, const Callbacks& cb, Surface preferred);

Surface surface();
// Metal: the view's CAMetalLayer and its device (id<MTLDevice>); null while the surface is GL.
void* metal_layer();
void* metal_device();
// The graphics backend could not start on Metal: the view becomes a GL one (decision 7). False when it cannot.
bool switch_to_gl();

// GL (OpenGL ES 3.0 through EAGL): the context current on this thread; the frame's target bound (the host's own
// framebuffer: EAGL has no default framebuffer); the renderbuffer presented.
bool  gl_make_current();
bool  gl_bind_frame();
bool  gl_present();
void* gl_proc(const char* name);

//-----------------------------------------------------------------------------
// The loop
//-----------------------------------------------------------------------------

namespace loop {
// Installs the observer: `frame` is called on the main thread whenever the run loop is about to wait (after
// events, a wake, a timer or a display-link tick) -- the host draws there if a frame is due. Called once, when
// the app launches.
void init(void (*frame)());
// Wakes the loop from any thread: `frame` runs soon.
void request();
// `frame` runs again at `t` (now_seconds() clock) at the latest; dil::kNever cancels.
void wake_at(double t);
// While on, the display link ticks once per refresh and each tick wakes the loop. `high` asks for the ProMotion
// range (up to 120 Hz) while an animation or a fling runs, 60 otherwise (Q12).
void animate(bool on, bool high = true);
uint64_t ticks();
} // namespace loop

//-----------------------------------------------------------------------------
// The keyboard and the system's look
//-----------------------------------------------------------------------------

// The input method on the view that has the keyboard (UITextInput): installs dil::desktop's ImeHooks.
void install_ime_hooks();

// The editor the software keyboard speaks for, or null.
dil::TextInput* ime_target();

// Hides the keyboard if one is up.
void dismiss_keyboard();

// Tests (`--type` on the launch line): one operation of the software keyboard performed through the same UITextInput
// calls the system's makes -- "t:text" (insertText:), "m:text" (setMarkedText:), "u" (unmarkText), "b" (deleteBackward),
// "r" (Return), "d" (put the keyboard away, as a swipe down does). False when no editor has the keyboard.
bool test_text(const std::string& op);

// A scripted tap (`--type k:x,y`) stands in for a touch on the view: the keyboard comes back if it was put away.
void note_touch();

// Asks the scene to turn: "portrait", "landscape" or "all" (tests and shots: a simulator has no hand to turn it;
// the manifest's orientations still bound what is granted).
void request_orientation(const char* which);

// Dynamic Type's content size category as a font scale (Q10).
float font_scale_of_category();

//-----------------------------------------------------------------------------
// Services the platform layer (dil/platform/dil_platform_ios.mm) and the host use
//-----------------------------------------------------------------------------

// The UIViewController* that presents sheets and pickers, and the UIView* DIL draws in.
void* root_view_controller();
void* root_view();
// The status bar and the home indicator follow the app's own light or dark and the full-screen request.
void set_status_bar(bool dark_content_wanted, int manifest_choice);
void set_full_screen(bool on);
void set_keep_awake(bool on);
// A haptic pulse: UIImpactFeedbackGenerator of a weight from `ms` (decision 13).
void haptic(int ms);

// UIPasteboard.hasStrings: asks nothing of the person (reading the text of another app's copy does, on iOS 16 and later).
bool        clipboard_has_text();
std::string clipboard_get();
void        clipboard_set(const std::string& text);
// UIApplication openURL. False when nothing could be opened.
bool open_url(const char* url);

// The monotonic clock the host's frames use (the Linux and Mac hosts' now_seconds).
double now_seconds();

} // namespace ios
} // namespace desktop
} // namespace dil
