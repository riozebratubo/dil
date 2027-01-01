#include "dil_screen.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_i18n.h"   // i18n::version(), in globals_epoch()

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace dil {

namespace {

// A float comparison that treats "the host pushed the same number again" as
// unchanged without pretending two genuinely different dp values are equal:
// dp values here are small (a phone is ~400 dp wide), so an absolute epsilon
// well under half a device pixel at any sane density is exactly right.
bool same(float a, float b)
{
    const float d = a - b;
    return d > -0.001f && d < 0.001f;
}

} // namespace

//-----------------------------------------------------------------------------
// Screen
//-----------------------------------------------------------------------------
namespace screen {
namespace {

Metrics  g_metrics;
uint32_t g_version         = 1;
uint32_t g_keyboard_serial = 0;

} // namespace

void set_metrics(const Metrics& m)
{
    set_size(m.width, m.height);
    set_insets(m.safe_left, m.safe_top, m.safe_right, m.safe_bottom);
    set_keyboard(m.keyboard_height);
    set_density(m.device_pixel_ratio, m.pixel_density);
    set_font_scale(m.font_scale);
    set_dark(m.dark);
    set_reduce_motion(m.reduce_motion);
    set_accent(m.accent);
    set_accent_palette(m.accent_palette);
}

void set_size(float width_dp, float height_dp)
{
    // Orientation follows the size rather than being pushed separately: it is
    // the one fact a host would otherwise have to keep consistent with the
    // other two, and every platform that reports it agrees with its own
    // display size anyway. A square display reads as portrait.
    const Orientation o = width_dp > height_dp ? Orientation::Landscape : Orientation::Portrait;
    if (same(g_metrics.width, width_dp) && same(g_metrics.height, height_dp) &&
        g_metrics.orientation == o)
        return;
    g_metrics.width       = width_dp;
    g_metrics.height      = height_dp;
    g_metrics.orientation = o;
    ++g_version;
}

void set_insets(float left_dp, float top_dp, float right_dp, float bottom_dp)
{
    if (same(g_metrics.safe_left, left_dp) && same(g_metrics.safe_top, top_dp) &&
        same(g_metrics.safe_right, right_dp) && same(g_metrics.safe_bottom, bottom_dp))
        return;
    g_metrics.safe_left   = left_dp;
    g_metrics.safe_top    = top_dp;
    g_metrics.safe_right  = right_dp;
    g_metrics.safe_bottom = bottom_dp;
    ++g_version;
}

void set_density(float device_pixel_ratio, float pixel_density)
{
    if (same(g_metrics.device_pixel_ratio, device_pixel_ratio) &&
        same(g_metrics.pixel_density, pixel_density))
        return;
    g_metrics.device_pixel_ratio = device_pixel_ratio;
    g_metrics.pixel_density      = pixel_density;
    ++g_version;
}

void set_font_scale(float scale)
{
    // A host that reports nothing sensible must not collapse every `sp` length
    // to nothing; Android's own setting spans roughly 0.85 to 2.0.
    if (!(scale > 0.0f) || scale > 1.0e6f)   // NaN and infinity too
        scale = 1.0f;
    if (same(g_metrics.font_scale, scale))
        return;
    g_metrics.font_scale = scale;
    ++g_version;
}

namespace {
float g_app_font_scale = 1.0f;
} // namespace

void set_app_font_scale(float scale)
{
    if (!(scale == scale))
        scale = 1.0f;   // NaN: as if unset, not a scale that never compares equal
    scale = scale < 0.5f ? 0.5f : (scale > 3.0f ? 3.0f : scale);
    if (same(g_app_font_scale, scale))
        return;
    g_app_font_scale = scale;
    ++g_version;
}

float app_font_scale() { return g_app_font_scale; }

void set_accent(uint32_t packed_color)
{
    if (g_metrics.accent == packed_color)
        return;
    g_metrics.accent = packed_color;
    ++g_version;
}

void set_accent_palette(const uint32_t shades[7])
{
    bool same_shades = true;
    for (int i = 0; i < 7; ++i)
        same_shades = same_shades && g_metrics.accent_palette[i] == shades[i];
    if (same_shades)
        return;
    for (int i = 0; i < 7; ++i)
        g_metrics.accent_palette[i] = shades[i];
    ++g_version;
}

namespace {
DynamicColors g_dynamic;
uint32_t      g_dynamic_serials = 0;   // the last serial handed out
}

void set_dynamic_colors(const DynamicColors& colors)
{
    bool any = false;
    for (int p = 0; p < 5; ++p)
        for (int s = 0; s < 13; ++s)
            any = any || colors.palettes[p][s] != 0;

    DynamicColors next = colors;
    if (!any)
    {
        next = DynamicColors();   // "none" is none: no stray roles either
        if (g_dynamic.serial == 0)
            return;
        g_dynamic = next;
        ++g_version;
        return;
    }

    next.serial = g_dynamic.serial;
    if (g_dynamic.serial != 0 && memcmp(&next, &g_dynamic, sizeof next) == 0)
        return;
    next.serial = ++g_dynamic_serials;
    if (next.serial == 0)
        next.serial = ++g_dynamic_serials;   // 0 means "none"; skip it on wrap
    g_dynamic = next;
    ++g_version;
}

const DynamicColors& dynamic_colors() { return g_dynamic; }

namespace {
bool g_dynamic_wanted = false;
}

void want_dynamic_colors() { g_dynamic_wanted = true; }
bool dynamic_colors_wanted() { return g_dynamic_wanted; }

namespace {

// Windows' default accent, #0078D4, and the shades it publishes for it
// (SystemAccentColorLight3 .. Dark3), packed 0xAABBGGRR.
const uint32_t kDefaultAccent = 0xFFD47800u;
const uint32_t kDefaultPalette[7] = {
    0xFFFFEB99u,   // Light3 #99EBFF
    0xFFFFCD60u,   // Light2 #60CDFF
    0xFFF99300u,   // Light1 #0093F9
    0xFFD47800u,   // accent #0078D4
    0xFFB85F00u,   // Dark1  #005FB8
    0xFF923E00u,   // Dark2  #003E92
    0xFF681A00u,   // Dark3  #001A68
};

float channel(uint32_t c, int shift) { return (float)((c >> shift) & 0xFFu) / 255.0f; }

// A colour's shade by HSL lightness. The factors put #0078D4's shades within a
// few percent of the lightness of Windows' own; the hue and saturation are
// kept, which is where Windows' (a hue shift toward cyan in the lights) is not
// followed.
uint32_t derive_shade(uint32_t base, int step)
{
    const float r = channel(base, 0), g = channel(base, 8), b = channel(base, 16);
    const float mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    const float mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    float l = (mx + mn) * 0.5f;
    float h = 0.0f, s = 0.0f;
    const float d = mx - mn;
    if (d > 0.0f)
    {
        s = l > 0.5f ? d / (2.0f - mx - mn) : d / (mx + mn);
        if (mx == r)      h = (g - b) / d + (g < b ? 6.0f : 0.0f);
        else if (mx == g) h = (b - r) / d + 2.0f;
        else              h = (r - g) / d + 4.0f;
        h /= 6.0f;
    }
    static const float kLighten[3] = { 0.13f, 0.47f, 0.66f };
    static const float kDarken[3]  = { 0.87f, 0.69f, 0.49f };
    if (step > 0)
        l = l + (1.0f - l) * kLighten[step - 1];
    else
        l = l * kDarken[-step - 1];

    auto hue = [](float p, float q, float t) {
        if (t < 0.0f) t += 1.0f;
        if (t > 1.0f) t -= 1.0f;
        if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
        if (t < 0.5f)        return q;
        if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
        return p;
    };
    float nr = l, ng = l, nb = l;
    if (s > 0.0f)
    {
        const float q = l < 0.5f ? l * (1.0f + s) : l + s - l * s;
        const float p = 2.0f * l - q;
        nr = hue(p, q, h + 1.0f / 3.0f);
        ng = hue(p, q, h);
        nb = hue(p, q, h - 1.0f / 3.0f);
    }
    auto byte = [](float v) { return (uint32_t)(v <= 0.0f ? 0 : v >= 1.0f ? 255 : (int)(v * 255.0f + 0.5f)); };
    return (base & 0xFF000000u) | byte(nr) | (byte(ng) << 8) | (byte(nb) << 16);
}

} // namespace

uint32_t accent_shade(uint32_t base, int step)
{
    if (step < -3) step = -3;
    if (step > 3)  step = 3;
    if ((base >> 24) == 0)
        base = kDefaultAccent;
    if (step == 0)
        return base;
    const int i = 3 - step;   // Light3 first
    const uint32_t* sys = g_metrics.accent_palette;
    if (sys[3] != 0 && (sys[3] & 0xFFFFFFu) == (base & 0xFFFFFFu))
        return (sys[i] & 0xFFFFFFu) | (base & 0xFF000000u);
    if ((base & 0xFFFFFFu) == (kDefaultAccent & 0xFFFFFFu))
        return (kDefaultPalette[i] & 0xFFFFFFu) | (base & 0xFF000000u);
    return derive_shade(base, step);
}

void set_dark(bool dark)
{
    if (g_metrics.dark == dark)
        return;
    g_metrics.dark = dark;
    ++g_version;
}

void set_reduce_motion(bool reduce)
{
    if (g_metrics.reduce_motion == reduce)
        return;
    g_metrics.reduce_motion = reduce;
    ++g_version;
}

const std::string& orientation_name()
{
    static const std::string kPortrait  = "portrait";
    static const std::string kLandscape = "landscape";
    return g_metrics.orientation == Orientation::Landscape ? kLandscape : kPortrait;
}

void set_keyboard(float height_dp)
{
    if (height_dp < 0.0f)
        height_dp = 0.0f;
    if (same(g_metrics.keyboard_height, height_dp))
        return;
    g_metrics.keyboard_height = height_dp;
    ++g_version;
    ++g_keyboard_serial;
}

float visible_height()
{
    const float bottom = g_metrics.safe_bottom > g_metrics.keyboard_height ? g_metrics.safe_bottom
                                                                            : g_metrics.keyboard_height;
    const float h = g_metrics.height - g_metrics.safe_top - bottom;
    return h > 0.0f ? h : g_metrics.height;
}

const Metrics& metrics() { return g_metrics; }
float          font_scale() { return g_metrics.font_scale * g_app_font_scale; }
uint32_t       version() { return g_version; }
uint32_t       keyboard_serial() { return g_keyboard_serial; }
void           bump_version() { ++g_version; }

//-----------------------------------------------------------------------------
// The screens there are
//-----------------------------------------------------------------------------

} // namespace screen

// dil.h's window_of_hook: here rather than in dil.cpp, since this file reads it
// and is linked by programs that have no dil.cpp.
namespace {
WindowOfHook     g_window_of_hook     = nullptr;
WindowActiveHook g_window_active_hook = nullptr;
}

void         set_window_of_hook(WindowOfHook hook) { g_window_of_hook = hook; }
WindowOfHook window_of_hook() { return g_window_of_hook; }
void         set_window_active_hook(WindowActiveHook hook) { g_window_active_hook = hook; }
bool         item_window_active(const Item* it)
{
    if (!g_window_active_hook || !g_window_of_hook)
        return true;
    return g_window_active_hook(g_window_of_hook(it));
}

namespace screen {

namespace {
std::vector<Info> g_screens;
WindowScreenHook  g_screen_of = nullptr;
MoveToScreenHook  g_move_to   = nullptr;

// The one screen there is when the host reports none: the display metrics()
// describes.
const Info& lone_screen()
{
    static Info i;
    const Metrics& m       = metrics();
    i.width                = m.width;
    i.height               = m.height;
    i.avail_width          = m.width;
    i.avail_height         = m.height;
    i.device_pixel_ratio   = m.device_pixel_ratio;
    i.pixel_density        = m.pixel_density;
    i.desktop_available_width  = m.width;
    i.desktop_available_height = m.height;
    return i;
}

int index_of(const WindowState* w)
{
    if (g_screens.empty())
        return -1;
    const int i = g_screen_of ? g_screen_of(w) : 0;
    return i >= 0 && i < (int)g_screens.size() ? i : 0;
}

const WindowState* window_holding(const Item* it)
{
    const WindowOfHook of = window_of_hook();
    return of && it ? of(it) : nullptr;
}
} // namespace

void set_screens(const std::vector<Info>& screens)
{
    std::vector<Info> next = screens;
    // The desktop's work area: every screen's, together.
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    for (size_t i = 0; i < next.size(); ++i)
    {
        const Info& s = next[i];
        if (i == 0 || s.avail_x < x0) x0 = s.avail_x;
        if (i == 0 || s.avail_y < y0) y0 = s.avail_y;
        if (i == 0 || s.avail_x + s.avail_width > x1) x1 = s.avail_x + s.avail_width;
        if (i == 0 || s.avail_y + s.avail_height > y1) y1 = s.avail_y + s.avail_height;
    }
    for (Info& s : next)
    {
        s.desktop_available_width  = x1 - x0;
        s.desktop_available_height = y1 - y0;
    }
    if (next == g_screens)
        return;
    g_screens.swap(next);
    ++g_version;
}

const std::vector<Info>& screens()
{
    if (g_screens.empty())
    {
        static std::vector<Info> one(1);
        one[0] = lone_screen();
        return one;
    }
    return g_screens;
}

void set_window_screen_hooks(WindowScreenHook of, MoveToScreenHook move)
{
    g_screen_of = of;
    g_move_to   = move;
    ++g_version;
}

void window_screen_changed() { ++g_version; }

const Info& screen_of(const Item* it)
{
    const int i = index_of(window_holding(it));
    return i < 0 ? lone_screen() : g_screens[(size_t)i];
}

namespace {
std::vector<const Item*>& inset_boxes()
{
    static std::vector<const Item*> v;
    return v;
}
} // namespace

void inset_clear_mark(const Item* box)
{
    if (!box)
        return;
    std::vector<const Item*>& v = inset_boxes();
    for (const Item* b : v)
        if (b == box)
            return;
    v.push_back(box);
}

void inset_clear_drop(const Item* box)
{
    std::vector<const Item*>& v = inset_boxes();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == box)
        {
            v.erase(v.begin() + (long)i);
            return;
        }
}

bool inset_clear(const Item* it)
{
    const std::vector<const Item*>& v = inset_boxes();
    if (v.empty() || !it)
        return false;
    for (const Item* p = it->parent; p; p = p->parent)
        for (const Item* b : v)
            if (b == p)
                return true;
    return false;
}

void move_to_screen(const Item* it, const std::string& name)
{
    if (name.empty() || !g_move_to || g_screens.empty())
        return;
    const WindowState* w = window_holding(it);
    for (size_t i = 0; i < g_screens.size(); ++i)
        if (g_screens[i].name == name)
        {
            if ((int)i != index_of(w))
                g_move_to(w, (int)i);
            return;
        }
}

} // namespace screen

//-----------------------------------------------------------------------------
// Application
//-----------------------------------------------------------------------------
namespace app {
namespace {

State    g_state       = State::Active;
uint32_t g_version     = 1;
uint32_t g_activations = 0;
uint32_t g_suspensions = 0;

bool visible(State s) { return s == State::Active || s == State::Inactive; }

} // namespace

void set_state(State s)
{
    if (g_state == s)
        return;
    if (s == State::Active)
        ++g_activations;
    if (visible(g_state) && !visible(s))
        ++g_suspensions;
    g_state = s;
    ++g_version;
}

namespace {
void (*g_low_memory[8])() = {};
int g_low_memory_n        = 0;
} // namespace

void add_low_memory_hook(void (*hook)())
{
    for (int i = 0; i < g_low_memory_n; ++i)
        if (g_low_memory[i] == hook)
            return;
    if (hook && g_low_memory_n < 8)
        g_low_memory[g_low_memory_n++] = hook;
}

void low_memory()
{
    for (int i = 0; i < g_low_memory_n; ++i)
        g_low_memory[i]();
}

uint32_t activations() { return g_activations; }
uint32_t suspensions() { return g_suspensions; }

State state() { return g_state; }

const std::string& state_name()
{
    static const std::string kActive    = "active";
    static const std::string kInactive  = "inactive";
    static const std::string kSuspended = "suspended";
    static const std::string kHidden    = "hidden";
    switch (g_state)
    {
    case State::Inactive:  return kInactive;
    case State::Suspended: return kSuspended;
    case State::Hidden:    return kHidden;
    case State::Active:    break;
    }
    return kActive;
}

bool active() { return g_state == State::Active; }

namespace {
bool g_keyboard_navigation = false;
}

bool keyboard_navigation() { return g_keyboard_navigation; }

void set_keyboard_navigation(bool on)
{
    if (g_keyboard_navigation == on)
        return;
    g_keyboard_navigation = on;
    ++g_version;
}

uint32_t version() { return g_version; }

} // namespace app

//-----------------------------------------------------------------------------
// Clipboard
//-----------------------------------------------------------------------------
namespace {
std::atomic<uint32_t> g_globals_bumps{ 0 };
// platform::set_day_hooks(): the local day's counter and its recheck, once
// something has read the day (dil_date.cpp).
uint32_t (*g_day_version)() = nullptr;
void (*g_day_recheck)()     = nullptr;
}

// What a global's computed value can read beyond other globals: the screen
// (Screen.*, a scale, the dark mode), the app's state, the language, the
// clipboard, the permissions' answers and the local day. Their own counters,
// added to the setters' bumps: any of them moving moves this. A counter that lives in a
// module of its own (dil::notify's taps) calls bump_globals_epoch() instead.
// Every platform fact dilc lets a global or a component read has to reach this
// one way or the other: a computed global answers at once on an unmoved epoch,
// and a hidden component skips its sync (dilc review 2026-11-01: Clipboard.*
// and Notification.* stood still).
uint32_t globals_epoch()
{
    return g_globals_bumps.load(std::memory_order_relaxed) + screen::version() + app::version() +
           i18n::version() + clipboard::version() + platform::permissions_version() +
           (g_day_version ? g_day_version() : 0u);
}

void bump_globals_epoch()
{
    g_globals_bumps.fetch_add(1, std::memory_order_relaxed);
}

namespace clipboard {
namespace {

bool (*g_read)(std::string&)  = nullptr;
void (*g_write)(const char*)  = nullptr;
std::string g_text;
bool        g_stale   = false;
uint32_t    g_version = 1;

} // namespace

void set_hooks(bool (*read)(std::string& out), void (*write)(const char* text))
{
    g_read  = read;
    g_write = write;
    poll();
}

void poll()
{
    // Marks what is cached as possibly out of date and dirties whatever reads
    // it -- but does not read the system clipboard itself. text() does that,
    // so an app none of whose screens reads Clipboard.text never touches the
    // system clipboard at all (Android 12 and later show a toast every time
    // an app reads it).
    if (!g_read)
        return;
    g_stale = true;
    ++g_version;
}

const std::string& text()
{
    if (g_stale && g_read)
    {
        g_stale = false;
        std::string s;
        if (g_read(s))
            g_text = std::move(s);
    }
    return g_text;
}

void set_text(const std::string& s)
{
    if (g_write)
        g_write(s.c_str());
    g_stale = false;   // what was just written is what the system holds
    if (s == g_text)
        return;
    g_text = s;
    ++g_version;
}

uint32_t version() { return g_version; }

} // namespace clipboard

//-----------------------------------------------------------------------------
// Opening a URL
//-----------------------------------------------------------------------------
namespace url {
namespace {

bool (*g_open)(const char*) = nullptr;

} // namespace

void set_open_hook(bool (*open)(const char* url)) { g_open = open; }

bool open_external(const std::string& u)
{
    return g_open && !u.empty() && g_open(u.c_str());
}

} // namespace url

//-----------------------------------------------------------------------------
// Immersive fullscreen and keep-awake
//-----------------------------------------------------------------------------
namespace platform {
namespace {

void (*g_set_full_screen)(bool) = nullptr;
void (*g_set_keep_awake)(bool)  = nullptr;
bool g_full_screen = false;
bool g_keep_awake  = false;

} // namespace

void set_hooks(void (*set_full_screen)(bool), void (*set_keep_awake)(bool))
{
    g_set_full_screen = set_full_screen;
    g_set_keep_awake  = set_keep_awake;
}

void set_full_screen(bool on)
{
    // Screen.fullScreen reads this, F11 included: bindings on it see the
    // change through the screen version.
    if (on != g_full_screen)
    {
        g_full_screen = on;
        screen::bump_version();
    }
    if (g_set_full_screen)
        g_set_full_screen(on);
}

bool full_screen() { return g_full_screen; }

void set_keep_awake(bool on)
{
    g_keep_awake = on;
    if (g_set_keep_awake)
        g_set_keep_awake(on);
}

bool keep_awake() { return g_keep_awake; }

namespace {
void (*g_set_edge_to_edge)(bool) = nullptr;
bool g_edge_to_edge = false;
} // namespace

void set_edge_to_edge_hook(void (*set_edge_to_edge)(bool)) { g_set_edge_to_edge = set_edge_to_edge; }

namespace {
void (*g_vibrate)(int) = nullptr;
int g_last_vibrate_ms  = 0;
int g_vibrate_count    = 0;
} // namespace

void set_vibrate_hook(void (*vibrate_fn)(int)) { g_vibrate = vibrate_fn; }

namespace {
void (*g_vibrate_pattern)(const std::vector<int>&, int) = nullptr;
void (*g_stop_vibration)()                              = nullptr;
} // namespace

void set_vibrate_pattern_hooks(void (*pattern)(const std::vector<int>&, int), void (*stop)())
{
    g_vibrate_pattern = pattern;
    g_stop_vibration  = stop;
}

void vibrate_pattern(const std::vector<int>& ms, int repeat_from)
{
    if (ms.empty())
        return;
    if (g_vibrate_pattern)
        g_vibrate_pattern(ms, repeat_from);
}

void stop_vibration()
{
    if (g_stop_vibration)
        g_stop_vibration();
}

namespace {
int g_system_24_hour = -1;
} // namespace

void set_system_24_hour(int on) { g_system_24_hour = on < 0 ? -1 : (on ? 1 : 0); }
int  system_24_hour() { return g_system_24_hour; }

namespace {
std::vector<std::string> (*g_locations_hook)(int) = nullptr;
} // namespace

void set_standard_locations_hook(std::vector<std::string> (*hook)(int kind)) { g_locations_hook = hook; }

std::vector<std::string> standard_locations(int kind)
{
    if (g_locations_hook)
    {
        std::vector<std::string> hooked = g_locations_hook(kind);
        if (!hooked.empty())
            return hooked;
    }
    // StandardLocation numbers.
    enum { Desktop = 0, Documents = 1, Music = 4, Movies = 5, Pictures = 6, Temp = 7, Home = 8,
           Download = 14 };
#if defined(__ANDROID__)
    // The shared storage's folders, as this API names them.
    const std::string root = "/storage/emulated/0";
    switch (kind)
    {
    case Documents: return { root + "/Documents" };
    case Music:     return { root + "/Music" };
    case Movies:    return { root + "/Movies" };
    case Pictures:  return { root + "/Pictures" };
    case Download:  return { root + "/Download" };
    default:        return {};
    }
#else
#if defined(_WIN32)
    const char* home = getenv("USERPROFILE");
    const char* temp = getenv("TEMP");
    const char  sep  = '\\';
#else
    const char* home = getenv("HOME");
    const char* temp = "/tmp";
    const char  sep  = '/';
#endif
    if (!home || !*home)
        return {};
    const std::string h = home;
    switch (kind)
    {
    case Desktop:   return { h + sep + "Desktop" };
    case Documents: return { h + sep + "Documents" };
    case Music:     return { h + sep + "Music" };
    case Movies:    return { h + sep + "Videos" };
    case Pictures:  return { h + sep + "Pictures" };
    case Temp:      return temp ? std::vector<std::string>{ temp } : std::vector<std::string>{};
    case Home:      return { h };
    case Download:  return { h + sep + "Downloads" };
    default:        return {};
    }
#endif
}

void vibrate(int ms)
{
    if (ms <= 0)
        return;
    if (ms > 80)
        ms = 80;
    g_last_vibrate_ms = ms;
    ++g_vibrate_count;
    if (g_vibrate)
        g_vibrate(ms);
}

namespace {
bool (*g_has_permission)(const char*)                   = nullptr;
void (*g_request_permissions)(const std::string*, int)  = nullptr;
uint32_t g_permissions_version                           = 1;
} // namespace

void set_permission_hooks(bool (*has)(const char*), void (*request)(const std::string*, int))
{
    g_has_permission      = has;
    g_request_permissions = request;
    permissions_changed();
}

bool has_permission(const std::string& name)
{
    return g_has_permission ? g_has_permission(name.c_str()) : true;
}

void request_permissions(const std::string* names, int count)
{
    if (g_request_permissions && names && count > 0)
        g_request_permissions(names, count);
}

uint32_t permissions_version() { return g_permissions_version; }
void     permissions_changed() { ++g_permissions_version; }

void set_day_hooks(uint32_t (*version)(), void (*recheck)())
{
    g_day_version = version;
    g_day_recheck = recheck;
}

void clock_changed()
{
    if (g_day_recheck)
        g_day_recheck();
}

int last_vibrate_ms() { return g_last_vibrate_ms; }
int vibrate_count() { return g_vibrate_count; }

void set_edge_to_edge(bool on)
{
    if (on != g_edge_to_edge)
    {
        g_edge_to_edge = on;
        screen::bump_version();
    }
    if (g_set_edge_to_edge)
        g_set_edge_to_edge(on);
}

bool edge_to_edge() { return g_edge_to_edge; }

namespace {
void (*g_set_hide_navigation)(bool) = nullptr;
bool g_hide_navigation = false;
} // namespace

void set_hide_navigation_hook(void (*set_hide_navigation)(bool)) { g_set_hide_navigation = set_hide_navigation; }

void set_hide_navigation(bool on)
{
    if (on != g_hide_navigation)
    {
        g_hide_navigation = on;
        screen::bump_version();
    }
    if (g_set_hide_navigation)
        g_set_hide_navigation(on);
}

bool hide_navigation() { return g_hide_navigation; }

namespace {
uint32_t g_top_gap_color = 0;
} // namespace

void set_top_gap_color(uint32_t abgr)
{
    if (abgr >> 24 == 0)
        abgr = 0;   // any transparent colour is the one "not set"
    if (abgr != g_top_gap_color)
    {
        g_top_gap_color = abgr;
        screen::bump_version();
    }
}

uint32_t top_gap_color() { return g_top_gap_color; }

} // namespace platform

} // namespace dil
