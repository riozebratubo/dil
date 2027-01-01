// DIL platform facts: the display, the application's lifecycle
// state, the clipboard, and opening a URL in whatever the system uses for it.
//
// dil/runtime is pure layout and paint, and knows nothing about Android or
// win32. This is the seam: a host (src/main.cpp on the device, the preview on
// the desktop) pushes what it knows into here once a frame or whenever the
// system tells it something changed, and a .dil reads it back through
// `Screen.*`, `Application.state`, `Clipboard.text` and
// `Dil.openUrlExternally()`.
//
// Everything here is reactive the same way a global property is: each
// namespace has a version() that bumps only when a value actually moved, and
// dilc gives a component one slot per platform property it reads (dil_sema's
// platform_slot()), compared against that version in sync(). A screen that
// reads none of it links none of this in, and a screen that reads one of them
// pays one uint32_t compare a frame.
//
// Units: every length here is **dp**, the unit a bare number in a .dil is
// written in, so `width: Screen.width` composes with `width: 100% - 40` with
// no conversion anywhere. The host divides by its own scale on the way in --
// see dil::android::push_screen() and the preview's equivalent.
#pragma once

#include <stdint.h>

#include <cstring>
#include <string>
#include <vector>

#include "dil/color/dil_color_roles.h"

namespace dil {

class Item;
struct WindowState;

//-----------------------------------------------------------------------------
// Screen: the display, as a .dil sees it
//-----------------------------------------------------------------------------
namespace screen {

enum class Orientation : uint8_t
{
    Portrait,
    Landscape,
};

// What a host pushes. Defaults are a plausible phone, so a screen built with
// no host at all (a unit test, a case runner) reads sane numbers rather than
// zeroes it would divide by.
struct Metrics
{
    float       width  = 360.0f;    // dp, the whole display
    float       height = 640.0f;    // dp
    Orientation orientation = Orientation::Portrait;

    // Physical dots per dp-inch / 160: Android's `density`, 1.0 at mdpi. A .dil
    // spells the physical one `pixelDensity` (dots per mm); this is the one a
    // layout actually wants, and `devicePixelRatio` is its name in a .dil.
    float       device_pixel_ratio = 3.0f;

    // Dots per millimetre, Screen.pixelDensity.
    float       pixel_density = 11.81f;

    // Android's system font-size setting, 1.0 at "Default". An `sp` length is
    // a dp length times this -- see dil_emit.cpp's Unit::Sp.
    float       font_scale = 1.0f;

    // The system's dark-mode setting (Android's uiMode night bit).
    bool        dark = false;

    // The system's "reduce motion" setting, Screen.reduceMotion: Windows'
    // "Animation effects" off, Android's "Remove animations", reduce motion
    // on iOS and macOS, GNOME's enable-animations off.
    bool        reduce_motion = false;

    // The system's accent colour as a packed dil::Color (0xAABBGGRR), or 0 when
    // the platform has none (a phone). Windows: the colour the person chose in
    // Settings > Personalisation. `Screen.accent`; a style opts in by binding
    // Theme's accent to it, none does by default.
    uint32_t    accent = 0;

    // The shades Windows derives from that accent (the registry's
    // AccentPalette), packed the same way: Light3, Light2, Light1, the accent,
    // Dark1, Dark2, Dark3. All 0 where the platform has none. Read through
    // accent_shade(), which works shades out when these are missing.
    uint32_t    accent_palette[7] = {};

    // Device pixels the system covers on each edge, in dp: the status bar, the
    // navigation bar, a cutout. What dil::android::safe_area() insets by.
    float       safe_left = 0.0f, safe_top = 0.0f, safe_right = 0.0f, safe_bottom = 0.0f;

    // How much of the display's bottom the soft keyboard covers, in dp,
    // counted from the display's edge (so it takes in the navigation bar it
    // sits over). 0 when there is none. The host lays the screen out above it:
    // `Screen.keyboardHeight` is for a screen that wants to know.
    float       keyboard_height = 0.0f;
};

// Replaces the lot. version() bumps only if something actually differs, so a
// host may call this every frame with the same numbers for free.
void set_metrics(const Metrics& m);

// The parts a host learns separately, each a no-op when unchanged.
void set_size(float width_dp, float height_dp);
void set_insets(float left_dp, float top_dp, float right_dp, float bottom_dp);
void set_density(float device_pixel_ratio, float pixel_density);
void set_font_scale(float scale);
// The app's own text size, on top of the phone's (set_font_scale is the
// host's): an in-app "font size" setting. font_scale() is the product of
// the two. 1 by default; 0.5..3 kept.
void set_app_font_scale(float scale);
float app_font_scale();
void set_dark(bool dark);
void set_reduce_motion(bool reduce);
void set_accent(uint32_t packed_color);
void set_accent_palette(const uint32_t shades[7]);
void set_keyboard(float height_dp);

// Material You's dynamic colour: the colours an Android 12+ phone makes from its
// wallpaper, as the host hands them over. Kept apart from Metrics because it is
// large and changes rarely -- once at start and when the person changes the
// wallpaper or its style. Colours are 0xAARRGGBB, Android's own packing (and
// dil::color's), not dil::Color's.
struct DynamicColors
{
    // 0 when the platform has none (Android 11 and older, Windows, the
    // preview); otherwise bumped each time the colours change, so a style can
    // tell one set from the next. `Screen.dynamicColors` reads it.
    uint32_t serial = 0;

    // accent1, accent2, accent3, neutral1, neutral2: Android's
    // system_<palette>_<step> for its 13 steps 0, 10, 50, 100, 200 .. 900, 1000
    // (tone 100 first, tone 0 last).
    uint32_t palettes[5][13] = {};

    // The roles the system names itself (Android 14 on: system_primary_light and
    // the rest), indexed by dil::color::Role (dil/color/dil_color_roles.h); 0
    // where it names none, and all 0 before Android 14.
    uint32_t light[color::kRoleCount] = {};
    uint32_t dark[color::kRoleCount]  = {};
};

// The host's: replaces what the system handed over; `serial` is set here
// (bumped when anything differs), whatever the argument says. A `palettes` of
// all zeroes is "none", and makes serial 0.
void set_dynamic_colors(const DynamicColors& colors);
const DynamicColors& dynamic_colors();

// Reading them costs a host a couple of hundred JNI calls, so it does so only
// for a program that asks: the Material You style asks from a static
// initialiser, before the host starts. A host reads wanted() when the
// configuration changes.
void want_dynamic_colors();
bool dynamic_colors_wanted();

// One shade of an accent colour, the way Windows names them: `step` 1..3 is
// Light1..Light3, -1..-3 Dark1..Dark3, 0 the colour itself. The system's own
// palette when `base` is the system accent and the host pushed one; for Windows'
// default blue (#0078D4, also what a `base` of 0 stands for) Windows' published
// shades; for any other colour, shades worked out in HSL to land where Windows'
// own do. The Fluent style reads its accent fills through this.
uint32_t accent_shade(uint32_t base, int step);

const Metrics& metrics();

// What the screen has to lay out in, vertically: the height, less the top
// inset and whichever is larger of the bottom inset and the keyboard.
float visible_height();

// Bumped whenever the keyboard's height changed, and only then: an editor
// that has to show itself above the keyboard watches this, not version(), so
// a rotation does not send it scrolling.
uint32_t keyboard_serial();

// Something a Screen.* binding reads changed outside Metrics (edge-to-edge).
void bump_version();

// "portrait" or "landscape": what `Screen.orientation` reads as. A reference
// to a constant rather than a const char*, so a .dil comparing it with a
// string literal costs no allocation.
const std::string& orientation_name();

// 16sp is 16dp times this. Its own accessor because dilc emits it into every
// `sp` length, and a length is the hottest thing this module is read from.
float font_scale();

// Bumped whenever any of the above changed. A component compares it against
// what it last saw -- see dil_emit.cpp's sync().
uint32_t version();

// The screens there are: a screen as a value, what
// `Application.screens` lists, `Screen.name` and its kin read for the screen
// an item's window is on, and a Window's `screen` is. A desktop has one per
// monitor, a phone the displays its DisplayManager reports. Lengths are dp
// (device-independent pixels), on the virtual desktop.
struct Info
{
    std::string name, manufacturer, model, serial_number;
    float x = 0.0f, y = 0.0f;                  // virtualX, virtualY
    float width = 0.0f, height = 0.0f;
    float avail_x = 0.0f, avail_y = 0.0f;      // its work area: less the taskbar, the menu bar
    float avail_width = 0.0f, avail_height = 0.0f;
    float device_pixel_ratio = 1.0f;
    float pixel_density = 0.0f;                // dots per mm
    // The whole desktop's work area (every screen's together): the screen's
    // desktopAvailableWidth/Height, the same in each; set by set_screens().
    float desktop_available_width = 0.0f, desktop_available_height = 0.0f;

    bool operator==(const Info& o) const
    {
        return name == o.name && manufacturer == o.manufacturer && model == o.model &&
               serial_number == o.serial_number && x == o.x && y == o.y && width == o.width &&
               height == o.height && avail_x == o.avail_x && avail_y == o.avail_y &&
               avail_width == o.avail_width && avail_height == o.avail_height &&
               device_pixel_ratio == o.device_pixel_ratio && pixel_density == o.pixel_density &&
               desktop_available_width == o.desktop_available_width &&
               desktop_available_height == o.desktop_available_height;
    }
    bool operator!=(const Info& o) const { return !(*this == o); }
};

// The host's: replaces the list (the first is the primary), and bumps
// version() when anything differs. With none reported, there is one screen,
// made from metrics().
void set_screens(const std::vector<Info>& screens);
const std::vector<Info>& screens();

// Which screen a window is on, and moving one there: the host's, for each of
// its windows (null: the app's own). Without them every window is on the
// first screen and stays where it is.
using WindowScreenHook = int (*)(const WindowState* window);
using MoveToScreenHook = void (*)(const WindowState* window, int screen);
void set_window_screen_hooks(WindowScreenHook of, MoveToScreenHook move);

// A window moved to another screen: what reads Screen.* there reads afresh.
void window_screen_changed();

// The screen `it`'s window is on (null: the app's own window's).
const Info& screen_of(const Item* it);

// Moves the window `it` is in to the screen of that name, if it is on
// another: what assigning a Window's `screen` does.
void move_to_screen(const Item* it, const std::string& name);

// A box inside which the system's insets are already kept clear: an
// ApplicationWindow's body in an edge-to-edge window, which the window pads by
// whatever of the safe area its own bars do not cover. A bar written inside
// such a box -- a Page's header ToolBar, a NavigationBar at a page's foot --
// asks inset_clear() and adds no inset of its own: it used to pad itself by
// Screen.safeTop wherever it sat, so the status bar's height was counted twice
// under a window with no header of its own (controls review 2026-12-25).
void inset_clear_mark(const Item* box);
void inset_clear_drop(const Item* box);
// Whether `it` is inside a marked box (the box itself is not).
bool inset_clear(const Item* it);

} // namespace screen

//-----------------------------------------------------------------------------
// Application: the lifecycle state, Dil.application.state
//-----------------------------------------------------------------------------
namespace app {

enum class State : uint8_t
{
    Active,      // on screen and taking input
    Inactive,    // visible but not focused (a dialog over it, a split-screen pane)
    Suspended,   // not visible; the process may be killed without warning
    Hidden,      // not visible, but still running (Android's onStop)
};

void  set_state(State s);
State state();

// "active", "inactive", "suspended", "hidden": what `Application.state` reads
// as, so a .dil compares it with a plain string the way it does everywhere
// else DIL has an enum-shaped value (echoMode, wrapMode, Accessible.role).
const std::string& state_name();

// state() == State::Active, which is what most screens actually want.
bool active();

// Whether the keyboard is what is in use: true from a key going down, and
// from anything taking the focus that no pointer gave it (a handler's
// forceActiveFocus(), `focus: true`: Item::set_focus); false from a press of
// a mouse, a finger or a pen (route_input() says which).
// `Dil.application.keyboardNavigation`, which is what a control's
// `visualFocus` asks besides its focus -- the ring is drawn for someone
// walking the screen with keys, not round whatever a click left the focus on
// -- and what a menu underlines its mnemonics by. A change bumps version().
bool keyboard_navigation();
void set_keyboard_navigation(bool on);

// Bumped when the state changed: what a binding reading Application.state
// runs off.
uint32_t version();

// The system asks for memory back (iOS's memory warning, Android's onTrimMemory). A module
// that holds a cache it can rebuild -- the glyph atlas's unused pages, the image cache, the layer pool -- adds a
// hook that drops it; the host calls low_memory() on the frame thread. Hooks run in the order they were added.
void add_low_memory_hook(void (*hook)());
void low_memory();

// How many times the app has become active, and how many times it has stopped
// being visible (suspended or hidden, from active or inactive). Counted rather
// than sampled because a host draws no frames while it is in the background:
// a component compares these against what it last saw and runs onSuspended /
// onActivated for transitions it never had a frame for. A host that wants
// onSuspended to run *before* the process may be killed builds one frame --
// no surface needed -- right after it sets the state; src/main.cpp does.
uint32_t activations();
uint32_t suspensions();

} // namespace app

//-----------------------------------------------------------------------------
// Clipboard
//-----------------------------------------------------------------------------
//
// Reading the system clipboard costs JNI on Android, and from Android 12 on
// shows the user a toast every time, so it is read lazily: text() asks the
// host only when something reads it after poll() said it may have changed.
// A host calls poll() when the clipboard may have moved under it -- the app
// coming back to the foreground -- and an app none of whose screens reads
// Clipboard.text never touches the system clipboard at all.
namespace clipboard {

// The host's own read and write. Either may be null, which makes the clipboard
// a process-local one -- what the preview would do with no window, and what a
// unit test gets for free.
void set_hooks(bool (*read)(std::string& out), void (*write)(const char* text));

// Whether the system clipboard holds text, WITHOUT reading it: iOS 16 and later ask the person "allow paste?" each time an
// app reads text another app put there, and an editor asks only whether there is something to offer to paste when it takes
// focus. A host with such a check (UIPasteboard.hasStrings) sets it; the editors use it for their Paste entry and read the
// text only when it is pasted. False from has_text_known() means no host check: the editors read as before.
// Header-only on purpose: the editors call it and a program may link them without dil_screen.cpp (a test harness).
inline bool (*&has_text_hook_slot())()
{
    static bool (*hook)() = nullptr;
    return hook;
}
inline void set_has_text_hook(bool (*has)()) { has_text_hook_slot() = has; }
inline bool has_text_known(bool& has)
{
    bool (*hook)() = has_text_hook_slot();
    if (!hook)
        return false;
    has = hook();
    return true;
}

// The system clipboard may have changed: dirties whatever reads it, and the
// next text() asks the host. Does nothing without a read hook.
void poll();

const std::string& text();

// Writes through to the system and updates the cache.
void set_text(const std::string& s);

uint32_t version();

// Beyond text: a picture and a list of files, in their own
// translation unit (dil_clipboard_rich.cpp, which says more) so an app that
// names none of Clipboard.hasImage/image/files/saveImage/setImage/setFiles
// links none of it.
bool                     has_image();
std::string              image();   // "image://clipboard/<n>", "" with no picture
bool                     save_image(const std::string& path);
bool                     set_image(const std::string& path);
std::vector<std::string> files();
bool                     set_files(const std::vector<std::string>& paths);

// HTML and any MIME type, the clipboard's data by its
// pieces: Clipboard.html / setHtml(html, plain), formats, hasFormat(mime),
// data(mime) / setData(mime, data). Their own translation unit too
// (dil_clipboard_mime.cpp). Bytes travel in a std::string.
std::string              html();
bool                     set_html(const std::string& html, const std::string& plain);
std::vector<std::string> formats();
bool                     has_format(const std::string& mime);
std::string              data(const std::string& mime);
bool                     set_data(const std::string& mime, const std::string& bytes);

} // namespace clipboard

//-----------------------------------------------------------------------------
// Opening a URL in the system's own handler: Dil.openUrlExternally()
//-----------------------------------------------------------------------------
namespace url {

// The host's own. Null means nothing can be opened, and open_external()
// returns false rather than pretending.
void set_open_hook(bool (*open)(const char* url));

// True when the system took it. A .dil may ignore the result -- dilc allows
// `Dil.openUrlExternally(u)` as a statement -- or test it.
bool open_external(const std::string& u);

} // namespace url

//-----------------------------------------------------------------------------
// Immersive fullscreen and keep-awake: ApplicationWindow's `visibility` and
// `Platform.setKeepAwake()` (dil_sema.cpp's builtin table)
//-----------------------------------------------------------------------------
//
// Cross-platform the way clipboard and url are: a host installs hooks (Android
// does, from dil::android::attach()); a host with none -- the preview -- takes
// the request and reports it back truthfully, so a screen built against this
// can still be driven and inspected without a real window to hide bars on.
namespace platform {

void set_hooks(void (*set_full_screen)(bool on), void (*set_keep_awake)(bool on));

void set_full_screen(bool on);
bool full_screen();

void set_keep_awake(bool on);
bool keep_awake();

// Edge to edge: ApplicationWindow { edgeToEdge: true }, the model of a
// window on a phone. The screen is laid out over the whole display -- under the
// status bar, the navigation bar and a camera cutout -- rather than inside the
// safe area, and what must stay clear pads itself by Screen.safeTop and its
// kin (a ToolBar at the window's top or bottom does, as it does through
// SafeArea). Off by default: every other app keeps the safe-area layout.
// Screen.edgeToEdge reads it back. The host hook, where there is one, lets the
// window draw into the cutout (Android: layoutInDisplayCutoutMode SHORT_EDGES).
// The Android host picks the status bar icons' black or white from what the
// frame paints under them (dil::solid_color_at(), dil_draw.h), since that is
// the app's own drawing here, not Theme.window.
void set_edge_to_edge_hook(void (*set_edge_to_edge)(bool on));
void set_edge_to_edge(bool on);
bool edge_to_edge();

// Only the navigation bar hidden: ApplicationWindow { hideNavigationBar: true }.
// Sticky like full screen (a swipe from the bottom edge shows it for a moment),
// but the status bar stays, its clock and icons over the top gap (topGapColor
// below applies). Full screen, which hides both, wins over it. Off by default;
// Screen.hideNavigationBar reads it back. The host hook, where there is one,
// applies it (Android: HIDE_NAVIGATION | IMMERSIVE_STICKY without FULLSCREEN).
void set_hide_navigation_hook(void (*set_hide_navigation)(bool on));
void set_hide_navigation(bool on);
bool hide_navigation();

// The top gap's colour while immersive: ApplicationWindow { topGapColor: c }.
// A full-screen window on a phone with a camera cutout keeps a band above the
// safe area, which the host fills with Theme.window; a colour with any alpha
// fills it with that instead (a toolbar's, so the bar seems to reach the top
// edge), and the status bar icons that peek over it go black or white,
// whichever reads better on it. Transparent (0, the default) is "not set".
// Only while full screen or with the navigation bar hidden (hide_navigation(),
// where the status bar shows over the band); otherwise the band stays
// Theme.window.
// 0xAABBGGRR, as dil::Color::u32(). Screen.topGapColor reads it back.
void     set_top_gap_color(uint32_t abgr);
uint32_t top_gap_color();

// A short haptic pulse: `Platform.vibrate(ms)`. Feedback for a touch, so it is
// clamped to 1..80 ms -- anything a person could take for the phone ringing is
// a bug, not a feature -- and 0 or less does nothing. On Android it is the
// system Vibrator (VibrationEffect from API 26, the older call below), which
// needs android.permission.VIBRATE in the app's manifest; a phone without a
// motor, or a host with no hook (the preview), does nothing. last_vibrate_ms()
// and vibrate_count() read back what was asked, for the preview and tests.
// The system's 12/24-hour clock setting, pushed by the host: 1 for 24-hour, 0
// for 12-hour, -1 (the default) for not known. Dil.locale().timeFormat() and
// Dil.formatTime() (dil_date.h) follow it.
void set_system_24_hour(int on);
int  system_24_hour();

// A host that shows another system's screen (the preview's `--os ios`) says which, so Dil.platform.os answers as
// that system would.
inline const char*& os_override()
{
    static const char* o = nullptr;
    return o;
}

// Dil.platform.os: which system this is, by its names.
inline const char* os_name()
{
    if (os_override())
        return os_override();
#if defined(__ANDROID__)
    return "android";
#elif defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
#if defined(DIL_IOS)
    return "ios";   // iOS and iPadOS: one name for both
#else
    return "osx";
#endif
#else
    return "linux";
#endif
}

// Dil.platform.*: what system the app runs on,
// beyond os_name(). Each string is empty where the system does not say. Asked
// of the system once, the first time any is read.
struct SystemInfo
{
    std::string name;          // "Windows 11 Pro", "Android 14", "macOS 15.1"
    std::string version;       // "10.0.26300", "14", "15.1"
    std::string product_type;  // "windows", "android", "macos", "ios", "ubuntu"
    std::string model;         // "Pixel 8", "MacBookPro18,3"
    std::string manufacturer;  // "Google", "Apple", "Dell Inc."
    std::string arch;          // "x86_64", "arm64", "i386", "arm"
    int         api_level = 0; // Android's Build.VERSION.SDK_INT; 0 elsewhere
    std::string host_name;     // the computer's network name
    std::string machine_id;    // Windows' MachineGuid, /etc/machine-id,
                               // the Mac's hardware UUID; empty on Android and iOS
};
// What the app runs on -- or, while a host shows another system's screen
// (os_override(), the preview's `--os ios`), that system as far as it can be
// known without one: its name and kind, nothing more. Defined by the platform
// backend (dil_platform_desktop.cpp, dil_platform_android.cpp, over
// dil/platform/dil_system_info.h), so a build that never reads it needs neither.
const SystemInfo& system_info();
// How far a press travels before it is a drag, in dp: what a list measures a
// scroll by (dil::drag_threshold(), which is this in pixels) and what a control
// that takes a drag of its own measures it by -- `Dil.platform.dragThreshold`.
inline float drag_threshold() { return 8.0f; }
// A phone or a tablet (Android, iOS, iPadOS), and anything else.
inline bool is_mobile()
{
    const char* os = os_name();
    return std::strcmp(os, "android") == 0 || std::strcmp(os, "ios") == 0;
}
inline bool is_desktop() { return !is_mobile(); }

// StandardPaths.standardLocations(kind), kind StandardLocation number
// (14 the downloads, 6 the pictures...): the folders of that kind, the one to
// use first. Empty where DIL knows none.
std::vector<std::string> standard_locations(int kind);

// A host that knows the folders better than the environment does (Windows: the
// Known Folders, which OneDrive moves) answers first; null is "no answer".
void set_standard_locations_hook(std::vector<std::string> (*hook)(int kind));

void set_vibrate_hook(void (*vibrate)(int ms));
void vibrate(int ms);
int  last_vibrate_ms();
int  vibrate_count();

// A pattern: milliseconds off, on, off, on ... from `pattern[0]`
// (off), as Android's Vibrator takes one, repeated from the index `repeat_from`
// (-1: once) until stop_vibration(). Not clamped: this is an alarm's ring, not a
// touch. The same permission and the same silences as vibrate(); on Android it
// works with no activity (a service), so an alarm rings in a process with no screen.
void set_vibrate_pattern_hooks(void (*pattern)(const std::vector<int>& ms, int repeat_from), void (*stop)());
void vibrate_pattern(const std::vector<int>& ms, int repeat_from);
void stop_vibration();

// Runtime permissions: `Platform.hasPermission(name)` and
// `Platform.requestPermission(name, ...)`, each name the manifest's own
// ("android.permission.BLUETOOTH_SCAN"). The manifest still has to declare
// them; asking for one it does not is answered "no" at once.
//
// has_permission() is reactive: a binding that reads it recomputes when
// permissions_version() moves, which the host bumps when a request it made
// comes back and whenever the app returns to the foreground (the person may
// have changed something in Settings meanwhile). request_permissions() asks
// the system, which may show its dialog; the answer arrives only as that
// version moving. A host with no hooks -- the preview -- has no permission
// model, so every permission reads as granted and a request is a no-op.
void set_permission_hooks(bool (*has)(const char* name),
                          void (*request)(const std::string* names, int count));
bool     has_permission(const std::string& name);
void     request_permissions(const std::string* names, int count);
uint32_t permissions_version();
void     permissions_changed();   // the host's: something may have been granted or revoked

// The local day (Date.today(), Calendar.days()'s `today`): dil_date.cpp's
// date_day_version() installs its counter the first time something reads the
// day, and from then on globals_epoch() adds it -- an app that never reads the
// day links none of the date code for it. clock_changed() is the host's: the
// system's clock or time zone was changed (WM_TIMECHANGE), so the day is looked
// at again on the next read rather than within the hour.
void set_day_hooks(uint32_t (*version)(), void (*recheck)());
void clock_changed();

} // namespace platform

} // namespace dil
