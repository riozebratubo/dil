// dil::Application -- the Windows host, as dil_app_android.cpp
// is the phone's.
//
//   wWinMain -> a resizable, per-monitor DPI aware window -> Direct3D 11 (or
//   OpenGL) -> DIL
//
// The same model as the Android host: it draws only when something asks. A frame
// is due when a message changed something (input, a size, a focus change, the
// system theme), when work finished on another thread woke the loop, or when the
// last frame asked for one (`next`, or a time `at`); otherwise the loop sleeps in
// MsgWaitForMultipleObjectsEx() and the process does nothing at all.
//
// The window, its messages and input, the key map, the lifecycle mapping and the
// `Window` element's second windows are the win32 layer the preview shares
// (dil/support/dil_desktop_win32.h); the surface is dil_win32_surface.h. What is
// here is the app's: the loop, the identity from WindowsManifest.json (the
// generated dil_windows_app.h), the data directory, the remembered geometry,
// full screen and keep-awake, and the log.

#include "dil/runtime/dil_i18n.h"
#include "dil/debug/dil_inspect.h"
#include "dil/app/dil_app.h"
#include "dil/app/dil_debug_wait.h"

#include "dil/platform/dil_platform.h"
#include "dil/platform/dil_platform_win32.h"
#include "dil/render/dil_font.h"
#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_app_window.h"
#include "dil/runtime/dil_flick.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_local_path.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_pacing.h"
#include "dil/runtime/dil_settings.h"
#include "dil/runtime/dil_window.h"
#include "dil/runtime/dil_windows.h"
#include "dil/support/dil_desktop.h"
#include "dil/support/dil_desktop_win32.h"
#include "dil/support/dil_win32_surface.h"
#include "dil/support/dil_win32_theme.h"
#include "dil/support/dil_win32_uia.h"

// With dil_app()'s NOTIFICATIONS / BACKGROUND_WORK only.
#if DIL_FEATURE_NOTIFICATIONS
#include "dil/notify/dil_notify.h"
#include "dil/notify/dil_notify_win32.h"
#endif
#if DIL_FEATURE_WORK
#include "dil/work/dil_work_win32.h"
#endif
#if DIL_FEATURE_ALARMS
#include "dil/alarm/dil_alarm_win32.h"
#endif
#if DIL_INBOUND
#include "dil/platform/dil_inbound.h"
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <imm.h>
#include <ole2.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <string>
#include <vector>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The controls' Theme: the colour behind the window, generated into the app's
// own namespace (`ui` unless dil_app() was told otherwise).
#ifndef DIL_UI_NS
#define DIL_UI_NS ui
#endif
#include "theme.dil.h"
namespace app_ui = DIL_UI_NS;

// The app's identity, written by dil_app() from WindowsManifest.json.
#include "dil_windows_app.h"
#include "dil/support/dil_drop_win32.h"

#define LOGE(...) dil::log_error("dilapp", __VA_ARGS__)
#define LOGI(...) dil::log_info("dilapp", __VA_ARGS__)

namespace w32 = dil::desktop::win32;

namespace dil {

namespace {

double NowSeconds()
{
    static const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

double NowMs() { return NowSeconds() * 1000.0; }

// DIL_TRACE_START=1: where a launch's time goes, as "start" lines in the log,
// in ms since the process was created. Kept until the log is up
// (start_marks_flush), then logged as they come; the first frames are marked too.
const bool g_trace_start = getenv("DIL_TRACE_START") != nullptr;
std::vector<std::string> g_start_marks;
bool                     g_start_marks_live = false;

double ProcessMs()
{
    static const int64_t created = [] {
        FILETIME c{}, e{}, k{}, u{};
        ::GetProcessTimes(::GetCurrentProcess(), &c, &e, &k, &u);
        return (int64_t)(((uint64_t)c.dwHighDateTime << 32) | c.dwLowDateTime);
    }();
    FILETIME now{};
    ::GetSystemTimePreciseAsFileTime(&now);
    return (double)((int64_t)(((uint64_t)now.dwHighDateTime << 32) | now.dwLowDateTime) - created) / 10000.0;
}

void start_mark(const char* fmt, ...)
{
    if (!g_trace_start)
        return;
    char text[256];
    const int at = snprintf(text, sizeof text, "%9.1f  ", ProcessMs());
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text + at, sizeof text - (size_t)at, fmt, ap);
    va_end(ap);
    if (g_start_marks_live)
        dil::log_info("start", "%s", text);
    else
        g_start_marks.emplace_back(text);
}

void start_marks_flush()
{
    g_start_marks_live = true;
    for (const std::string& s : g_start_marks)
        dil::log_info("start", "%s", s.c_str());
    g_start_marks.clear();
}

// One class per app, so a second launch of the same app finds the first's window.
const wchar_t* const kClassName = L"DilApp." DIL_WIN_APP_ID;
const wchar_t* const kWinClass  = L"DilAppSecondaryWindow";

// The main window's timer while a border drag or a move holds the modal loop.
const UINT_PTR kModalFrameTimer = 0xD11F;
// ApplicationWindow's size limits moved: the window is put inside them, after
// the frame that saw it rather than inside it (a resize lays out and draws).
const UINT kClampSizeMsg = WM_APP + 0x41;
// The client area sized to the root item's written width and height
// (AppLoop::fit_to_root), outside the frame that saw them.
const UINT kFitRootMsg = WM_APP + 0x42;

// The wake event: signalled by request_frame() from any thread.
HANDLE            g_wake_event = nullptr;
std::atomic<bool> g_woken{ false };

void wake_loop()
{
    g_woken.store(true, std::memory_order_release);
    if (g_wake_event)
        ::SetEvent(g_wake_event);
}

// Command line, set once by wWinMain.
struct Options
{
    bool console   = false;   // --console: attach a console for stdout/stderr and the log
    bool log_file  = false;   // --log: also write %LOCALAPPDATA%\<id>\logs
    bool warp      = false;   // --warp: the software rasteriser
    bool gl        = false;   // --renderer gl
    bool hidden    = false;   // --hidden: never show the window (tests)
    std::string shot;         // --shot <file.bmp>: write the first settled frame and exit
    int  shot_frames = 6;
    std::vector<std::pair<float, float>> clicks;   // --click x,y: client px, one every few frames (tests)
    std::vector<std::pair<float, float>> hovers;   // --hover x,y: the pointer moved there, no button (tests)
    std::wstring ime_sim;      // --ime-sim <text>: compose it in the focused editor at frame 10 (tests)
    std::string test_capture;  // --test-capture <path under files>: take a picture at frame 5 (tests)
    std::string test_share;    // --test-share <path under files>[,<path>...]: open the share UI at frame 5 (tests)
    std::string test_share_text;   // --test-share-text <text>: and/or this text (share_files / share_text)
    bool unregister  = false;  // --unregister: take the file associations out and exit
    bool log_input   = false;  // --log-input: touch and pen events to the log
    int  lose_at     = 0;     // --lose-device <n>: the Direct3D device fails on frame n (tests recovery)
    std::string open_arg;     // a file passed on the command line (open-with)
    // What Task Scheduler, BITS and a toast's tap start the exe with.
    std::string task;          // --dil-task <name>: run it with no window, and exit
    std::string task_data;     // --dil-task-data <base64>
    std::string task_tag;      // --dil-task-tag <tag>
    bool        task_once = false;   // --dil-task-once: a one-shot, deleted once it ran
    std::string download_done; // --dil-download-done <BITS job guid>
    std::string notify_tap;    // --dil-notify-tap <uri>: a toast was tapped
    int         alarm_id = 0;  // --dil-alarm <id>: an alarm fell due (dil::alarm)
} g_opt;

} // namespace

//-----------------------------------------------------------------------------
// The log
//-----------------------------------------------------------------------------

namespace {

FILE* g_log_file = nullptr;

bool log_hook(LogLevel level, const char* tag, const char* text)
{
    static const char* const kNames[] = { "D", "I", "W", "E" };
    char line[1200];
    snprintf(line, sizeof line, "%s/%s: %s\n", kNames[(int)level], tag, text);
    ::OutputDebugStringA(line);
    if (g_log_file)
    {
        fputs(line, g_log_file);
        fflush(g_log_file);
    }
    if (g_opt.console)
        fputs(line, stderr);
    return true;
}

// %LOCALAPPDATA%\<id>\logs\<id>.log, rolled once it passes a megabyte: the
// previous run's lines survive as <id>.1.log.
void open_log_file()
{
    std::string dir = dil::platform::files_dir();
    const size_t cut = dir.find_last_of("\\/");
    dir = (cut == std::string::npos ? dir : dir.substr(0, cut)) + "\\logs";
    ::CreateDirectoryW(w32::widen(dir).c_str(), nullptr);
    const std::string path = dir + "\\" + DIL_WIN_APP_ID + ".log";
    const std::string old  = dir + "\\" + DIL_WIN_APP_ID + ".1.log";
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (::GetFileAttributesExW(w32::widen(path).c_str(), GetFileExInfoStandard, &a) && a.nFileSizeLow > (1u << 20))
        ::MoveFileExW(w32::widen(path).c_str(), w32::widen(old).c_str(), MOVEFILE_REPLACE_EXISTING);
    g_log_file = _wfopen(w32::widen(path).c_str(), L"ab");
}

void log_wanters();   // DIL_FRAMES=2's, below

// DIL_FRAMES=1: once a second, what the frames did -- as the Android host's
// "dilframe" log (debug.dil.frames). `built` is every screen built, with its
// time; `post`, `msg`, `due` and `asked` say why (a posted task woke the
// window, a window message did, a timer came due, the frame before asked);
// `fast` the fast frames drawn and `refused` those tried and refused;
// `shown` the frames presented and `skipped` those that changed nothing.
struct FrameLog
{
    bool   on      = getenv("DIL_FRAMES") != nullptr;
    double window  = 0.0;
    int    built = 0, post = 0, msg = 0, due = 0, asked = 0, fast = 0, refused = 0, shown = 0, skipped = 0;
    // How the frames were paced: the divisor (FrameDivisor) at the last one,
    // and how far their dts moved the animations.
    int    divisor = 1;
    double dt_ms   = 0.0;
    double build_ms = 0.0, draw_ms = 0.0;
    double paint_ms = 0.0, damage_ms = 0.0, gpu_ms = 0.0, fast_ms = 0.0;
    // DIL_FORCE_BUILD (tools/scene-graph-measure): every frame built, so a
    // build's cost can be split with no input. 1 = as it is (caches kept, an
    // unchanged frame not drawn), 2 = and drawn whole, 3 = and every layout
    // and recording thrown away first (a build from scratch).
    int    force = getenv("DIL_FORCE_BUILD") ? atoi(getenv("DIL_FORCE_BUILD")) : 0;
    dil::PaintCacheCounters seen{};   // the counters at the last line
    unsigned long long      seen_relayouts = 0;
    unsigned                seen_content   = 0;

    // `steps`: the table of the window whose frame this is (dil::phase_steps_use).
    void tick(double now_ms, dil::PhaseSteps* steps)
    {
        if (!on)
            return;
        if (window == 0.0)
            window = now_ms;
        if (now_ms - window < 1000.0)
            return;
        const dil::PaintCacheCounters pc = dil::paint_cache_counters();
        if (built || fast || shown || skipped)
            dil::log_info("dilframe",
                          "caches: replayed %llu recorded %llu culled %llu (again: stamp %llu context %llu watch %llu)",
                          pc.replayed - seen.replayed, pc.recorded - seen.recorded, pc.culled - seen.culled,
                          pc.miss_stamp - seen.miss_stamp, pc.miss_context - seen.miss_context,
                          pc.miss_watch - seen.miss_watch);
        seen = pc;
        if (built || fast || shown || skipped)
            dil::log_info("dilframe", "marks: relayout %llu, content revisions %u",
                          dil::relayout_count() - seen_relayouts, dil::content_revision() - seen_content);
        seen_relayouts = dil::relayout_count();
        seen_content   = dil::content_revision();
        log_wanters();
        if (built || fast || shown || skipped)
            dil::log_info("dilframe",
                          "built %d (%.1f ms: post %d msg %d due %d asked %d) | fast %d refused %d | "
                          "shown %d (%.1f ms) skipped %d | paint %.1f fast %.1f damage %.1f draw %.1f ms",
                          built, build_ms, post, msg, due, asked, fast, refused, shown, draw_ms, skipped,
                          paint_ms, fast_ms, damage_ms, gpu_ms);
        // (A line of its own: what reads the one above goes on reading it.)
        if (built || fast || shown || skipped)
            dil::log_info("dilframe", "pace: every %d refresh(es), animations moved %.0f ms in %.0f ms", divisor,
                          dt_ms, now_ms - window);
        const dil::PhaseTimes ph = dil::phase_times_take();
        // This window's steps (each window keeps its own table): per build of it.
        const dil::PhaseSteps st = steps ? dil::phase_steps_take(*steps) : dil::PhaseSteps{};
        if (st.builds > 0)
        {
            char line[512];
            int  at = snprintf(line, sizeof line, "steps per build (ms):");
            for (int k = 0; k < dil::kPhaseCount && at < (int)sizeof line; ++k)
                at += snprintf(line + at, sizeof line - at, " %s %.3f", dil::phase_name(k), st.ms[k] / st.builds);
            dil::log_info("dilframe", "%s", line);
        }
        if (built)
            dil::log_info("dilframe",
                          "phases per build: build %.3f = input %.3f layout %.3f paint %.3f end %.3f other %.3f ms | "
                          "damage %.3f draw %.3f ms per shown | verts %llu cmds %llu per end",
                          build_ms / built, ph.input_ms / built, ph.layout_ms / built, paint_ms / built,
                          ph.end_ms / built,
                          (build_ms - ph.input_ms - ph.layout_ms - paint_ms - ph.end_ms) / built,
                          damage_ms / (built + fast), shown ? gpu_ms / shown : 0.0,
                          ph.ends ? ph.verts / ph.ends : 0ull, ph.ends ? ph.cmds / ph.ends : 0ull);
        const dil::PaintCacheCounters keep = seen;
        const unsigned long long      kr   = seen_relayouts;
        const unsigned                kc   = seen_content;
        const int                     kf   = force;
        *this = FrameLog{};
        force          = kf;
        seen           = keep;
        seen_relayouts = kr;
        seen_content   = kc;
        window = now_ms;
    }
};
FrameLog g_frames;

// DIL_FRAMES=2: who called want_next_frame() this second, by return address,
// named through dbghelp (loaded here, so nothing links it) -- a -Debug build
// carries the symbols.
struct Wanter
{
    void* at[4] = {};
    int   n     = 0;
};
std::vector<Wanter> g_wanters;

void want_probe(void*)
{
    // The probe, want_next_frame(), then the four above.
    Wanter w;
    ::RtlCaptureStackBackTrace(2, 4, w.at, nullptr);
    for (Wanter& o : g_wanters)
        if (memcmp(o.at, w.at, sizeof w.at) == 0)
        {
            ++o.n;
            return;
        }
    w.n = 1;
    g_wanters.push_back(w);
}

void log_wanters()
{
    if (g_wanters.empty())
        return;
    std::sort(g_wanters.begin(), g_wanters.end(), [](const Wanter& a, const Wanter& b) { return a.n > b.n; });
    const char* const base = (const char*)::GetModuleHandleW(nullptr);
    for (size_t i = 0; i < g_wanters.size() && i < 8; ++i)
    {
        const Wanter& w = g_wanters[i];
        dil::log_info("dilframe", "  next asked %d x by exe+0x%llx < 0x%llx < 0x%llx < 0x%llx", w.n,
                      (unsigned long long)((const char*)w.at[0] - base), (unsigned long long)((const char*)w.at[1] - base),
                      (unsigned long long)((const char*)w.at[2] - base), (unsigned long long)((const char*)w.at[3] - base));
    }
    g_wanters.clear();
}

} // namespace

//-----------------------------------------------------------------------------
// The loop's state
//-----------------------------------------------------------------------------

struct AppLoop
{
    dil::PhaseSteps  steps_;   // this window's build steps, while the frame log is on
    Application*     owner   = nullptr;
    HWND             hwnd    = nullptr;
    w32::Surface*    surface = nullptr;
    int              fb_w = 0, fb_h = 0;
    int              dpi = 96;

    bool   dirty = true;
    bool   next  = false;
    double at    = dil::kNever;
    double last  = 0.0;
    // A frame that changed nothing on screen is not presented, and presenting
    // is what held the loop to the display: an animation nobody can see then
    // rebuilt the screen back to back. So a skipped frame that wants the next
    // holds it for a refresh period (see the Android host).
    double hold_until = 0.0;
    bool   posted     = false;   // the wake was a posted task's (the frame log's `post`)
    bool   held() const { return hold_until > 0.0 && NowSeconds() < hold_until; }
    // Only fast animations asked for the next frame (dil.h, "Fast frames"),
    // and the size the last full frame was built for.
    bool   fast_next = false;
    int    fast_fb_w = 0, fast_fb_h = 0;
    dil::FramePacer pacer;   // dt snapped to DWM's period (dil_pacing.h, P13)
    // Frames that cannot keep up with the display are shown for two refreshes
    // each (or three, or four), evenly, and the animations stepped by as much
    // (dil_pacing.h, FrameDivisor): the presents take the divisor as their
    // sync interval, and the pacer snaps the steps to as many periods (its
    // period stays the display's own: told the divisor's multiple it snapped
    // a frame a fifth of *that* off, and a frame past the last divisor ran
    // its animations 11% slow).
    // DIL_NO_DIVISOR=1: every refresh whatever the frames cost, as before.
    dil::FrameDivisor divisor;
    bool   divisor_on = getenv("DIL_NO_DIVISOR") == nullptr;
    double refresh    = 0.0;     // the display's own period, last read
    double prev_start = 0.0;     // when the frame before this one began
    bool   in_run     = false;   // this frame follows another closely: one of a run (an animation, a drag)
    // DIL_FRAME_COST_MS=<ms>: every frame takes this much longer (a busy loop),
    // to see how a slow app is paced without having one (tests).
    double test_cost  = getenv("DIL_FRAME_COST_MS") ? atof(getenv("DIL_FRAME_COST_MS")) / 1000.0 : 0.0;
    // DIL_TRACE_PACE=1: a log line a frame -- how long after the one before
    // it began, its dt, whether the loop waited for the display first, what
    // became of it (shown, skipped) and how long its present took.
    bool   trace_pace = getenv("DIL_TRACE_PACE") != nullptr;
    bool   waited     = false;   // the loop waited for the display before this frame
    double trace_prev = 0.0;
    void   trace_frame(double start, float dt, const char* what, double present_ms);
    void   note_cost(double seconds);
    // What changed from one frame to the next (P14), and whether only that
    // may be drawn (DIL_NO_PARTIAL=1 turns it off: whole frames, as before).
    dil::DamageTracker damage;
    bool partial_ok = getenv("DIL_NO_PARTIAL") == nullptr;
    bool   in_frame = false;
    bool   sizing   = false;   // inside the border-drag modal loop
    bool   menu_loop = false;  // inside another loop not ours: the system menu's, OLE's drag
    // The main window presented nothing this frame (nothing changed in it, or
    // it is minimised): the first other window presented waits for the
    // display instead (present_surface's `sync`), and says so. Without it,
    // what moved only in a window of its own was stepped by hold_until -- a
    // wait of a refresh period that the system's 15.6 ms tick rounded up to
    // two, about 32 frames a second on a 60 Hz display.
    bool   pace_others  = false;
    bool   others_paced = false;
    // Waiting for the display before a frame (surface_frame_handle): since
    // when, 0 for not; and not again before this time, once a wait ran out
    // (a window the display takes no frames from: covered, the screen locked).
    double frame_wait_since = 0.0;
    double frame_wait_off   = 0.0;

    double started_ms  = 0.0;
    bool   first_shown = false;
    int    frames_shot = 0;

    // The root item's own width and height, when it was written one (a plain
    // `height: 300`, bound or not -- not `fill`, a percentage or its content):
    // the client area is sized to them, in px, as ApplicationWindow
    // sizes its window. 0 is "not written": the window stays the user's and
    // the manifest's, as before. Sized only when the written value changes
    // (fit_w/fit_h against root_w/root_h), so a user's drag afterwards stays.
    int    root_w = 0, root_h = 0;   // what the root asked for, last seen
    int    fit_w  = 0, fit_h  = 0;   // what kFitRootMsg sizes to
    bool   fit_pending = false;      // posted, not done: the first show waits for it
    void   fit_to_root();

    // Pointer input from the window's messages, held for the frame.
    w32::PointerInput mouse;
    uint8_t           mouse_held  = 0;       // the button that pressed the point, 0 for none
    bool              tracking    = false;   // TrackMouseEvent is armed
    bool              hovering    = false;
    dil::Vec2         mouse_at{};

    // Full screen (borderless), and the placement to go back to.
    bool            full = false;
    WINDOWPLACEMENT placement{};
    LONG_PTR        style_before = 0;

    // The system theme, last read.
    w32::SystemTheme theme{};

    bool   keep_awake = false;
    bool   quit       = false;
    int    exit_code  = 0;

    dil::Component& screen() const { return *owner->screen_; }
    void draw_frame();
    void after_messages();
    void modal_tick();
    HANDLE frame_handle() const;
    void build_frame(double now, uint32_t& bg);
    int  sleep_ms() const;
    double sleep_seconds() const;
    bool frame_due() const;
    void feed_pointer(double t);
    void draw_windows(double now);
    void other_windows(double now, bool fast);
    void read_theme(bool force);
    void apply_execution_state();
    void set_full_screen(bool on);
    void save_geometry();
    bool restore_geometry(RECT& outer, bool& maximised);
};

namespace {

AppLoop* g_loop = nullptr;
// Application::quit() or dil::app_window::quit(): the WM_CLOSE that follows
// ends the app even when closing only hides the window.
bool g_really_quit = false;

//-----------------------------------------------------------------------------
// Geometry (decision 17)
//-----------------------------------------------------------------------------

// The settings keys; the store is the one `persist property` uses.
const char* const kGeoX   = "dil.window.x";
const char* const kGeoY   = "dil.window.y";
const char* const kGeoW   = "dil.window.w";
const char* const kGeoH   = "dil.window.h";
const char* const kGeoMax = "dil.window.max";

} // namespace

void AppLoop::save_geometry()
{
    // A window never shown (an alarm's hidden launch) has no place to remember.
    if (!hwnd || full || ::IsIconic(hwnd) || !::IsWindowVisible(hwnd))
        return;
    WINDOWPLACEMENT wp{};
    wp.length = sizeof wp;
    if (!::GetWindowPlacement(hwnd, &wp))
        return;
    // rcNormalPosition is the restored rectangle even while maximised, but in
    // workspace coordinates (offset by a taskbar on the top or left); a window
    // in its normal state simply says where it is.
    RECT r = wp.rcNormalPosition;
    if (wp.showCmd == SW_SHOWNORMAL)
        ::GetWindowRect(hwnd, &r);
    else
    {
        MONITORINFO mi{ sizeof mi };
        ::GetMonitorInfoW(::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        ::OffsetRect(&r, mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top);
    }
    settings::set_autoflush(false);
    settings::set_int(kGeoX, r.left);
    settings::set_int(kGeoY, r.top);
    settings::set_int(kGeoW, r.right - r.left);
    settings::set_int(kGeoH, r.bottom - r.top);
    settings::set_bool(kGeoMax, wp.showCmd == SW_SHOWMAXIMIZED);
    settings::flush();
    settings::set_autoflush(true);
}

// The remembered rectangle, if there is one and it is still on a monitor.
bool AppLoop::restore_geometry(RECT& outer, bool& maximised)
{
    const int w = settings::get_int(kGeoW, 0);
    const int h = settings::get_int(kGeoH, 0);
    if (w <= 0 || h <= 0)
        return false;
    outer.left   = settings::get_int(kGeoX, 0);
    outer.top    = settings::get_int(kGeoY, 0);
    outer.right  = outer.left + w;
    outer.bottom = outer.top + h;
    maximised    = settings::get_bool(kGeoMax, false);

    // On a visible monitor: at least a title-bar's worth of the top edge must
    // be on one, or the window could not be dragged back.
    RECT probe = outer;
    probe.bottom = probe.top + 48;
    HMONITOR mon = ::MonitorFromRect(&probe, MONITOR_DEFAULTTONULL);
    if (!mon)
        return false;
    MONITORINFO mi{ sizeof mi };
    ::GetMonitorInfoW(mon, &mi);
    const RECT& wa = mi.rcWork;
    // Clamp the size to the work area, then the position so it sits inside.
    int ow = outer.right - outer.left, oh = outer.bottom - outer.top;
    if (ow > wa.right - wa.left) ow = wa.right - wa.left;
    if (oh > wa.bottom - wa.top) oh = wa.bottom - wa.top;
    if (outer.left < wa.left) outer.left = wa.left;
    if (outer.top < wa.top) outer.top = wa.top;
    if (outer.left + ow > wa.right) outer.left = wa.right - ow;
    if (outer.top + oh > wa.bottom) outer.top = wa.bottom - oh;
    outer.right  = outer.left + ow;
    outer.bottom = outer.top + oh;
    return true;
}

//-----------------------------------------------------------------------------
// System theme, keep-awake, full screen
//-----------------------------------------------------------------------------

void AppLoop::read_theme(bool force)
{
    const w32::SystemTheme now = w32::read_system_theme();
    bool same_palette = true;
    for (int i = 0; i < 7; ++i)
        same_palette = same_palette && now.accent_palette[i] == theme.accent_palette[i];
    if (!force && now.dark == theme.dark && now.text_scale == theme.text_scale && now.accent == theme.accent &&
        same_palette)
        return;
    theme = now;
    LOGI("system theme: %s, text %.2f, accent #%06x", now.dark ? "dark" : "light", (double)now.text_scale,
         (unsigned)(now.accent & 0xFFFFFFu));
    dil::desktop::set_dark(now.dark);
    dil::desktop::set_font_scale(now.text_scale);
    dil::desktop::set_accent(now.accent);
    dil::desktop::set_accent_palette(now.accent_palette);
    w32::set_title_bar_dark(hwnd, now.dark);
    // ...and each Window element's, up now (a later one is made in this variant) -- unless the
    // app has set theirs itself (an app with a theme of its own).
    w32::follow_system_titles_dark(now.dark);
    dirty = true;
}

void AppLoop::apply_execution_state()
{
    // Held only while both asked for and in the foreground, the rule the
    // Android host applies: a backgrounded app cannot keep the display awake.
    const bool hold = keep_awake && dil::app::state() == dil::app::State::Active;
    ::SetThreadExecutionState(hold ? (ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED) : ES_CONTINUOUS);
}

void AppLoop::set_full_screen(bool on)
{
    if (!hwnd || on == full)
        return;
    if (on)
    {
        placement.length = sizeof placement;
        ::GetWindowPlacement(hwnd, &placement);
        style_before = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
        MONITORINFO mi{ sizeof mi };
        ::GetMonitorInfoW(::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        ::SetWindowLongPtrW(hwnd, GWL_STYLE, style_before & ~(LONG_PTR)WS_OVERLAPPEDWINDOW);
        ::SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                       mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    else
    {
        ::SetWindowLongPtrW(hwnd, GWL_STYLE, style_before);
        ::SetWindowPlacement(hwnd, &placement);
        ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    full  = on;
    dirty = true;
}

namespace {

void hook_full_screen(bool on)
{
    if (g_loop)
        g_loop->set_full_screen(on);
}

void hook_keep_awake(bool on)
{
    if (!g_loop)
        return;
    g_loop->keep_awake = on;
    g_loop->apply_execution_state();
}

//-----------------------------------------------------------------------------
// The window procedure
//-----------------------------------------------------------------------------

LRESULT WINAPI wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    AppLoop* L = g_loop;
    if (!L)
        return ::DefWindowProcW(hwnd, msg, wp, lp);

    // The shell made this window's taskbar button (again): a progress bar on
    // it is put back (dil::taskbar_progress).
    if (w32::taskbar_button_message(hwnd, msg))
        return 0;

    // An Automatic drag leaving the app, run here and not in
    // the frame that asked for it. OLE's loop takes the pointer and the release
    // never reaches us, so what DIL held ends as a cancel; frames go on by the
    // timer, as in a border drag, so a DropArea of ours shows it passing over.
    if (msg == w32::drag_out_message())
    {
        if (L->mouse_held)
        {
            dil::input::cancel(NowSeconds());
            L->mouse_held = 0;
        }
        L->mouse.changes.clear();
        L->mouse.left_down = false;
        w32::release_window_pointers();
        L->menu_loop = true;   // (the timer's handler keeps it while this is set)
        w32::modal_frames_start(hwnd, kModalFrameTimer);
        w32::run_drag_out();
        w32::modal_frames_stop(hwnd, kModalFrameTimer);
        L->menu_loop = false;
        L->dirty     = true;
        return 0;
    }

    if (w32::pointer_message(hwnd, msg, wp, lp, L->mouse))
    {
        L->dirty = true;
        // Enter/leave for hover: ask Windows to tell us when the pointer goes.
        if (msg == WM_MOUSEMOVE && !L->tracking)
        {
            TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, hwnd, 0 };
            L->tracking = ::TrackMouseEvent(&t) != FALSE;
        }
        return 0;
    }

    if (g_opt.log_input && ((msg >= 0x0240 && msg <= 0x0250) || msg == WM_TOUCH || msg == WM_GESTURE))
        LOGI("message 0x%04x", (unsigned)msg);

    // UI Automation: Narrator, Inspect and the like ask the window for its tree.
    if (msg == WM_GETOBJECT)
    {
        bool       handled = false;
        const LRESULT r    = w32::uia::on_getobject(hwnd, wp, lp, handled);
        if (handled)
            return r;
    }

    // A second launch handing over a file (single instance).
    if (msg == WM_COPYDATA && dil::platform::win32::on_copydata(lp))
    {
        L->dirty = true;
        return TRUE;
    }
#if DIL_FEATURE_NOTIFICATIONS
    // A launch by a toast's tap, handing the tap to this instance.
    if (msg == WM_COPYDATA)
    {
        const COPYDATASTRUCT* cds = (const COPYDATASTRUCT*)lp;
        if (cds && cds->dwData == dil::notify::win32::kCopyDataTap && cds->lpData && cds->cbData)
        {
            dil::notify::win32::deliver_tap_uri(std::string((const char*)cds->lpData, (size_t)cds->cbData - 1));
            L->dirty = true;
            return TRUE;
        }
    }
#endif
#if DIL_FEATURE_ALARMS
    // Task Scheduler's launch for an alarm (dil::alarm), handing it to this instance.
    if (msg == WM_COPYDATA)
    {
        const COPYDATASTRUCT* cds = (const COPYDATASTRUCT*)lp;
        if (cds && cds->dwData == dil::alarm::win32::kCopyDataFire && cds->lpData && cds->cbData)
        {
            dil::alarm::win32::on_copydata_fire((const char*)cds->lpData, (size_t)cds->cbData - 1);
            L->dirty = true;
            return TRUE;
        }
    }
#endif

    // Touch and pen contacts (the mouse keeps the legacy messages above).
    if (w32::touch_message(hwnd, msg, wp, lp, NowSeconds(),
                           g_opt.log_input ? +[](const char* line) { LOGI("%s", line); } : nullptr))
    {
        L->dirty = true;
        return 0;
    }

    // The input method: an editor's pre-edit and result, inline.
    {
        LRESULT r = 0;
        if (w32::ime_message(hwnd, msg, wp, lp, r))
        {
            L->dirty = true;
            return r;
        }
        if (msg == WM_IME_SETCONTEXT)
            return ::DefWindowProcW(hwnd, msg, wp, lp & ~(LPARAM)ISC_SHOWUICOMPOSITIONWINDOW);
    }

    switch (msg)
    {
    case WM_SETCURSOR:
        if (w32::cursor_message(hwnd, lp))
            return TRUE;
        break;
    case WM_MOUSELEAVE:
        L->tracking = false;
        if (L->hovering)
        {
            dil::input::leave(NowSeconds());
            L->hovering = false;
        }
        L->dirty = true;
        return 0;

    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
        if (w32::back_button_message(msg, wp, NowSeconds()))
        {
            if (g_opt.log_input)
                LOGI("mouse X1 %s -> Key_Back", msg == WM_XBUTTONDOWN ? "down" : "up");
            L->dirty = true;
            return TRUE;   // the documented result for handled XBUTTON messages
        }
        break;

    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
        {
            L->fb_w = LOWORD(lp);
            L->fb_h = HIWORD(lp);
            w32::resize_surface(L->surface, L->fb_w, L->fb_h);
        }
        w32::size_lifecycle(hwnd, wp);
        L->apply_execution_state();
        L->dirty = true;
        // Inside the border-drag modal loop nothing else runs: draw now, or the
        // window would show stretched pixels until the button is let go.
        // A resize usually wants a frame or two more to settle -- a size read
        // by a binding is seen a pass behind, so a SwipeView puts its page
        // back and a row takes the new width only then -- and a window that
        // showed the unsettled one first jittered at every step of the drag.
        // A frame costs about a millisecond, so the settling ones are drawn
        // here; something that animates is left to the timer below.
        if (L->sizing && wp != SIZE_MINIMIZED && !L->in_frame)
        {
            L->draw_frame();
            for (int extra = 0; L->next && extra < 3; ++extra)
                L->draw_frame();
        }
        return 0;

    case WM_ENTERSIZEMOVE:
        L->sizing = true;
        w32::dismiss_popup_windows();
        // The modal loop of a border drag or a title-bar move runs instead of
        // run_()'s, so what the frame loop does between messages stops: the
        // frame after a resize that settles what it moved (a SwipeView putting
        // its page back, rows taking the new width), animations, timers, a
        // worker's post. WM_SIZE alone draws only as the mouse moves, a frame
        // behind. A timer the modal loop dispatches keeps the loop going.
        w32::modal_frames_start(hwnd, kModalFrameTimer);
        return 0;

    case WM_EXITSIZEMOVE:
        w32::modal_frames_stop(hwnd, kModalFrameTimer);
        L->sizing = false;
        L->save_geometry();
        L->dirty = true;
        return 0;

    // The system menu (a right click on the title bar, Alt+Space): another
    // loop of Windows', with the same timer.
    case WM_ENTERMENULOOP:
        L->menu_loop = true;
        w32::modal_frames_start(hwnd, kModalFrameTimer);
        break;
    case WM_EXITMENULOOP:
        L->menu_loop = false;
        if (!L->sizing)
            w32::modal_frames_stop(hwnd, kModalFrameTimer);
        L->dirty = true;
        break;

    case WM_TIMER:
        if (wp == kModalFrameTimer)
        {
            // Started by a press on the frame that no loop followed (or whose
            // loop is over): done once nothing is held any more.
            if (!L->sizing && !L->menu_loop && w32::mouse_buttons_up())
            {
                w32::modal_frames_stop(hwnd, kModalFrameTimer);
                return 0;
            }
            L->modal_tick();
            return 0;
        }
        break;

    case kClampSizeMsg:
    {
        if (L->full || ::IsZoomed(hwnd) || ::IsIconic(hwnd))
            return 0;
        MINMAXINFO mm{};
        mm.ptMaxTrackSize.x = ::GetSystemMetrics(SM_CXMAXTRACK);
        mm.ptMaxTrackSize.y = ::GetSystemMetrics(SM_CYMAXTRACK);
        ::SendMessageW(hwnd, WM_GETMINMAXINFO, 0, (LPARAM)&mm);
        RECT wr;
        ::GetWindowRect(hwnd, &wr);
        const LONG w  = wr.right - wr.left, h = wr.bottom - wr.top;
        const LONG nw = std::min(std::max(w, mm.ptMinTrackSize.x), mm.ptMaxTrackSize.x);
        const LONG nh = std::min(std::max(h, mm.ptMinTrackSize.y), mm.ptMaxTrackSize.y);
        if (nw != w || nh != h)
            ::SetWindowPos(hwnd, nullptr, 0, 0, nw, nh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }

    case kFitRootMsg:
        L->fit_to_root();
        return 0;

    case WM_GETMINMAXINFO:
    {
        // The manifest's minimum size (dp of 1/96 in), or ApplicationWindow's
        // minimumWidth/Height when larger, and its maximumWidth/Height -- the
        // UI's dp, 1/96 in times Theme.desktopScale -- at the window's own
        // DPI, plus the frame around the client area.
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        const float s  = (float)L->dpi / 96.0f;
        const float ui = s * dil::desktop::desktop_factor();
        const dil::WindowState& mw = dil::main_window();
        const float min_w = std::max((float)DIL_WIN_MIN_W * s, (float)mw.min_width * ui);
        const float min_h = std::max((float)DIL_WIN_MIN_H * s, (float)mw.min_height * ui);
        const DWORD style = (DWORD)::GetWindowLongPtrW(hwnd, GWL_STYLE);
        const DWORD ex    = (DWORD)::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        RECT r = { 0, 0, (LONG)(min_w + 0.5f), (LONG)(min_h + 0.5f) };
        ::AdjustWindowRectEx(&r, style, FALSE, ex);
        mm->ptMinTrackSize.x = r.right - r.left;
        mm->ptMinTrackSize.y = r.bottom - r.top;
        if (mw.max_width > 0 || mw.max_height > 0)
        {
            RECT m = { 0, 0, (LONG)((float)mw.max_width * ui + 0.5f), (LONG)((float)mw.max_height * ui + 0.5f) };
            ::AdjustWindowRectEx(&m, style, FALSE, ex);
            if (mw.max_width > 0)
                mm->ptMaxTrackSize.x = std::max(m.right - m.left, mm->ptMinTrackSize.x);
            if (mw.max_height > 0)
                mm->ptMaxTrackSize.y = std::max(m.bottom - m.top, mm->ptMinTrackSize.y);
        }
        return 0;
    }

    case WM_DPICHANGED:
    {
        L->dpi = HIWORD(wp);
        const RECT* r = (const RECT*)lp;
        ::SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                       SWP_NOZORDER | SWP_NOACTIVATE);
        L->dirty = true;
        return 0;
    }

    case WM_ACTIVATE:
        w32::activate_lifecycle(wp, lp);
        L->apply_execution_state();
        L->dirty = true;
        if (LOWORD(wp) == WA_INACTIVE)
            L->save_geometry();
        return ::DefWindowProcW(hwnd, msg, wp, lp);

    case WM_KILLFOCUS:
        // A release that would go to another window: let go of what is held.
        if (L->mouse_held)
        {
            dil::input::cancel(NowSeconds());
            L->mouse_held = 0;
        }
        w32::touch_reset(NowSeconds());
        break;

    // What is open over the app in windows of its own closes when the app
    // loses the foreground, when its window is moved, and on a press outside
    // its client area -- as a native menu does.
    case WM_ACTIVATEAPP:
        // A bar's menus are up while the app is not active anyway (the bar
        // never takes the foreground): its losing it is no reason to close
        // them -- a bar's menu opened as the app's own window (an app's apps
        // menu) closed, the app lost the foreground, and the new menu went
        // with it (2026-12-14; the Mac's applicationDidResignActive, 2026-12-03).
        // A press elsewhere still closes them (popup_mouse_proc).
        if (!wp && !w32::only_bar_popups())
        {
            w32::dismiss_popup_windows();
            L->dirty = true;
        }
        break;

    case WM_NCLBUTTONDOWN:
    case WM_NCRBUTTONDOWN:
    case WM_MOVE:
        w32::dismiss_popup_windows();
        if (msg == WM_MOVE)
            w32::screens_check(false);   // on another monitor now?
        // A press on the frame: Windows holds the thread from here until it
        // knows what the press is (a drag begun, a click on a title bar's
        // button let go) -- frames by the timer meanwhile, where that loop
        // dispatches it; its handler stops it when nothing is held any more.
        else
            w32::modal_frames_start(hwnd, kModalFrameTimer);
        L->dirty = true;
        break;

    case WM_DISPLAYCHANGE:
        w32::screens_check(true);       // monitors came, went or changed
        // (...and a device drawing in software for want of a hardware one
        // looks for it again.)
        w32::displays_changed(L->surface);
        L->dirty = true;
        break;

    // The clock or the time zone set (a zone change can come as either): the
    // local day is looked at again now, not at its next hourly look.
    case WM_TIMECHANGE:
        dil::platform::clock_changed();
        L->dirty = true;
        return 0;

    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        if (msg == WM_SETTINGCHANGE)
            dil::platform::clock_changed();
        L->read_theme(false);
        dil::platform::locale_changed();
        L->dirty = true;
        return 0;

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
    {
        const bool repeat = (lp & (1 << 30)) != 0;
        if (!repeat && wp == VK_F11)
        {
            dil::platform::set_full_screen(!dil::platform::full_screen());
            L->dirty = true;
            return 0;
        }
        w32::KeyOptions opt;
        opt.back_keys = true;
        int sent = 0;
        w32::key_message(hwnd, msg, wp, lp, NowSeconds(), opt, &sent);
        if (g_opt.log_input && !repeat)
            LOGI("key down vk 0x%02x -> DIL key 0x%x", (unsigned)wp, (unsigned)sent);
        L->dirty = true;
        // Alt+F4 and the system menu keys still reach DefWindowProc.
        if (msg == WM_SYSKEYDOWN && (wp == VK_F4 || wp == VK_SPACE))
            break;
        return 0;
    }

    case WM_CHAR:
        // Text no key-down typed (SendInput's unicode, Alt+Numpad, a pair of
        // surrogates); what a key-down typed is swallowed here.
        w32::char_message(msg, wp, NowSeconds());
        L->dirty = true;
        return 0;

    case WM_KEYUP:
    case WM_SYSKEYUP:
    {
        w32::KeyOptions opt;
        opt.back_keys = true;
        if (wp == VK_F11)
            return 0;
        w32::key_message(hwnd, msg, wp, lp, NowSeconds(), opt);
        L->dirty = true;
        return 0;
    }

    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_KEYMENU)   // no ALT menu
            return 0;
        break;

    case WM_NULL:   // "look again": UI Automation has something for the next frame
        L->dirty = true;
        return 0;

    case WM_ERASEBKGND:
        return 1;   // the frame paints every pixel

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        ::BeginPaint(hwnd, &ps);
        ::EndPaint(hwnd, &ps);
        L->dirty = true;
        return 0;
    }

    case WM_CLOSE:
        L->save_geometry();
        // A tray icon is up and asked for it (dil_app_window.h): the user's
        // close hides the window; only a quit ends the app.
        if (!g_really_quit && dil::app_window::close_hides())
        {
            ::ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        // ...and of each Window up that is kept between runs (rememberAs),
        // before closing the app's window takes them down.
        dil::windows::save_all();
        break;

    case WM_DESTROY:
        w32::modal_frames_stop(hwnd, kModalFrameTimer);
        w32::uia::detach(hwnd);
        ::PostQuitMessage(0);
        return 0;
    }

    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

//-----------------------------------------------------------------------------
// The frame
//-----------------------------------------------------------------------------

// The pointer as the transitions the window saw: a press, a move, a release,
// each in order and each with its button, then a hover if nothing is held.
void AppLoop::feed_pointer(double t)
{
    w32::feed_pointer(mouse, mouse_held, mouse_at, hovering, t);
}

// Every window of a Window element or a popup, each in a frame of its own
// after the main one -- which is where each popup was placed, and where what
// a Window shows was worked out. A window whose frame came out as it was last
// presented is not presented again. Walked by index: a frame may open another.
void AppLoop::other_windows(double now, bool fast)
{
    // A fast frame changed nothing in them: anything moving in one refuses
    // fast frames ("Fast frames" in dil.h), and input to one wakes a full one.
    if (fast)
        return;
    if (w32::native_windows().empty())
    {
        draw_windows(now);   // reaps what closed
        return;
    }
    // Each one's frame begins the draw list again. The screen's list is kept
    // aside meanwhile, so the next fast frame still has it to rewrite: with a
    // popup menu open, a spinner's frames were full builds of the screen and
    // of the popup (2026-10-20).
    static dil::DrawList kept;
    std::swap(kept, dil::draw_list());
    draw_windows(now);
    std::swap(kept, dil::draw_list());
}

// dil::set_window_layout_hook: every other window's tree laid out from inside
// the screen's build, as draw_windows() will lay it out (its scale, its size,
// its session), so the build's geometry re-sync settles what bindings read of
// it -- in the frame, not a frame or two after, which drew a page just shown
// in a Window with its button's label above the button (Files, 2026-11-17).
// draw_windows() lays them out again and paints; that pass finds nothing left.
void lay_out_other_windows(const dil::Ctx& c)
{
    if (w32::native_windows().empty())
        return;
    for (size_t i = 0; i < w32::native_windows().size(); ++i)
    {
        w32::NativeWin* nw = w32::native_windows()[i];
        if (nw->dead || !nw->hwnd || nw->fb_w <= 0 || nw->fb_h <= 0 || ::IsIconic(nw->hwnd))
            continue;
        const dil::Rect r{ 0.0f, 0.0f, (float)nw->fb_w, (float)nw->fb_h };
        dil::Ctx        wc = c;
        wc.scale   = w32::native_scale(*nw);
        wc.px      = 1.0f;
        wc.bounds  = r;
        wc.session = nw->session;
        dil::set_display(r);
        dil::overlay::layout(wc);
    }
    dil::set_display(c.bounds);
}

void AppLoop::draw_windows(double now)
{
    // (As draw_frame: not while the device is still being made; its thread wakes the loop.)
    if (w32::main_device_pending())
        return;
    const uint32_t bg = app_ui::Theme::window().u32();   // 0xAABBGGRR
    const float    cr = (float)(bg & 0xFF) / 255.0f, cg = (float)((bg >> 8) & 0xFF) / 255.0f,
                   cb = (float)((bg >> 16) & 0xFF) / 255.0f;
    for (size_t i = 0; i < w32::native_windows().size(); ++i)
    {
        w32::NativeWin* nw = w32::native_windows()[i];
        w32::prepare_native_window(*nw);
        if (nw->dead || !nw->hwnd || !nw->backend || nw->fb_w <= 0 || nw->fb_h <= 0 || ::IsIconic(nw->hwnd))
            continue;
        const dil::Rect r{ 0.0f, 0.0f, (float)nw->fb_w, (float)nw->fb_h };
        dil::set_display(r);
        w32::feed_native_window(*nw, now);
        // The pointer left it this frame: what that changes shows in the next.
        if (nw->left_fed)
        {
            nw->left_fed = false;
            next         = true;
        }
        dil::Frame wf = dil::begin_region(r, w32::native_scale(*nw), nw->session);
        wf.ctx.px     = 1.0f;
        wf.app_screen = false;   // a window of its own: no toast drawn here too
        dil::route_input(wf.ctx, nw->root);
        dil::overlay::layout(wf.ctx);
        dil::end(wf);
        // Its frame changed the size it declares (worked out only now -- a
        // width bound to something that changed while it was hidden): applied
        // before the next frame, which nothing else might ask for (an app's
        // apps menu kept the old layout's width until the pointer moved).
        if (w32::native_window_size_pending(*nw))
            next = true;
        // The shape its hover pass found (MouseArea.cursorShape).
        if (nw->hwnd)
            w32::show_cursor(nw->hwnd, dil::input::cursor_shape(nw->session));
        // A Window's own UI Automation tree, and the taps a client asked of it;
        // popups are read in their opener's tree.
        if (nw->kind == w32::NativeWin::Kind::Window && nw->w && nw->w->root)
        {
            w32::uia::update(const_cast<dil::Item&>(*nw->w->root), nw->hwnd);
            for (const dil::Vec2& tp : w32::uia::take_taps(nw->hwnd))
            {
                nw->in.changes.push_back({ true, tp.x, tp.y });
                nw->in.changes.push_back({ false, tp.x, tp.y });
                next = true;
            }
        }
        const dil::FrameWants fw = dil::take_frame_wants();
        next = next || fw.next;
        if (fw.next)
            fast_next = false;   // what moves in it is drawn by full frames
        if (fw.at < at)
            at = fw.at;
        // Closed by its own frame -- a menu item chosen, a Window's button.
        if (nw->dead || !nw->hwnd || !nw->backend)
            continue;
        // Not up yet, and the app holds new windows (dil::windows::hold_first_show): built, not drawn
        // or shown, until the hold ends -- then drawn whole (stale), with what it waited for.
        if (!nw->shown && nw->kind == w32::NativeWin::Kind::Window)
            if (const int held = dil::windows::first_show_held_ms(nw); held > 0)
            {
                nw->stale = true;
                if (now + held / 1000.0 < at)
                    at = now + held / 1000.0;
                start_mark("a new window held %d ms more", held);
                continue;
            }
        if (!w32::native_window_changed(*nw, dil::draw_list()))
        {
            if (w32::trace_leave_on())
                w32::trace_leave("frame hwnd %p unchanged", (void*)nw->hwnd);
            w32::native_window_presented(*nw);
            continue;
        }
        if (w32::trace_leave_on())
            w32::trace_leave("frame hwnd %p drawn", (void*)nw->hwnd);
        w32::Surface* sf = (w32::Surface*)nw->backend;
        if (!w32::begin_surface(sf, nw->fb_w, nw->fb_h, cr, cg, cb))
        {
            nw->stale = true;
            next      = true;
            continue;
        }
        w32::render_surface(sf, dil::draw_list(), nw->fb_w, nw->fb_h);
        // The main window presented nothing this frame: this one waits for
        // the display in its place (pace_others), the rest do not.
        const bool pace = pace_others && !others_paced;
        if (!w32::present_surface(sf, nullptr, pace ? divisor.divisor() : -1))
        {
            // The device was lost here (the main window's own present finds
            // it first, when it presents): drawn again once it is made again.
            // Before, nothing asked for that frame.
            w32::native_window_not_presented(*nw);
            next = true;
            continue;
        }
        if (pace)
            others_paced = true;
        w32::native_window_presented(*nw);
    }
    w32::reap_native_windows();
    dil::set_display(dil::Rect{ 0.0f, 0.0f, (float)fb_w, (float)fb_h });
}

// A full frame's work, up to what it drew: the frame tasks, the app's own
// callback, the scripted checks, the screen built, and what it asks of the
// next frame. `bg` comes back as the window colour the frame is drawn on.
void AppLoop::build_frame(double now, uint32_t& bg)
{
    // The build's steps into this window's table, only while the frame log
    // is on (off, a mark reads no clock).
    dil::phase_steps_use(g_frames.on ? &steps_ : nullptr);
    dil::phase_begin();
    dil::run_frame_tasks();

    if (owner->per_frame_)
        owner->per_frame_(*owner, owner->per_frame_ctx_);

    // The style's dp (Theme.desktopScale) from the first frame on, not from the
    // second: a Window shown by the first frame's onCompleted was made at the
    // default factor's size and kept it when the app's own window was laid
    // out again at the style's (Files, 2026-11-16).
    static bool factor_known = false;
    if (!factor_known)
    {
        factor_known = true;
        dil::desktop::set_desktop_factor((float)app_ui::Theme::desktopScale());
    }

    // The monitor: its DPI is the scale, the client area is the screen.
    dpi = w32::dpi_for_window(hwnd);
    dil::desktop::set_real_display(dpi);
    dil::desktop::set_screen(dil::Rect{ 0.0f, 0.0f, (float)fb_w, (float)fb_h });
    dil::set_display(dil::Rect{ 0.0f, 0.0f, (float)fb_w, (float)fb_h });
    dil::desktop::push_screen();

    // --click: a scripted press and release, through the same path the window's
    // own mouse messages take, one per two frames from the third.
    if (!g_opt.clicks.empty() && owner->frames_ >= 3 && owner->frames_ % 2 == 1)
    {
        const std::pair<float, float> c = g_opt.clicks.front();
        g_opt.clicks.erase(g_opt.clicks.begin());
        mouse.changes.push_back({ true, c.first, c.second });
        mouse.changes.push_back({ false, c.first, c.second });
        mouse.x = c.first;
        mouse.y = c.second;
        mouse.valid = true;
        next = true;
    }

    // --hover: the pointer moved over the window with no button held, after
    // any --click, through the same path WM_MOUSEMOVE takes -- what a hover
    // looks like, which --click cannot show (its pointer never moves).
    if (g_opt.clicks.empty() && !g_opt.hovers.empty() && owner->frames_ >= 3)
    {
        const std::pair<float, float> h = g_opt.hovers.front();
        g_opt.hovers.erase(g_opt.hovers.begin());
        mouse.x = h.first;
        mouse.y = h.second;
        mouse.valid = true;
        next = true;
    }

    if (owner->frames_ == 5 && !g_opt.test_capture.empty())
    {
        const bool started = dil::platform::capture_photo(g_opt.test_capture, [](const dil::platform::PickResult& r) {
            LOGI("test-capture: %s %s %s", r.ok ? "ok" : "failed", r.path.c_str(), r.error.c_str());
        });
        LOGI("test-capture: %s", started ? "started" : "refused");
    }
    if (owner->frames_ == 5 && (!g_opt.test_share.empty() || !g_opt.test_share_text.empty()))
    {
        std::vector<std::string> paths;
        for (size_t at = 0; at < g_opt.test_share.size();)
        {
            size_t comma = g_opt.test_share.find(',', at);
            if (comma == std::string::npos)
                comma = g_opt.test_share.size();
            paths.push_back(g_opt.test_share.substr(at, comma - at));
            at = comma + 1;
        }
        bool shown;
        if (paths.size() == 1 && g_opt.test_share_text.empty())
            shown = dil::platform::share_file(paths[0], "application/octet-stream", "DIL test");
        else if (paths.empty())
            shown = dil::platform::share_text(g_opt.test_share_text, "DIL test");
        else
            shown = dil::platform::share_files(paths, "application/octet-stream", g_opt.test_share_text, "DIL test");
        LOGI("test-share: %s", shown ? "shown" : "refused");
    }

    // --ime-sim: what an input method does, through the real IMM32 entry
    // (ImmSetCompositionString), so the window's own IME messages carry it.
    if (!g_opt.ime_sim.empty() && owner->frames_ == 10)
    {
        if (HIMC ctx = ::ImmGetContext(hwnd))
        {
            ::ImmSetOpenStatus(ctx, TRUE);
            const BOOL ok = ::ImmSetCompositionStringW(ctx, SCS_SETSTR, (LPVOID)g_opt.ime_sim.c_str(),
                                                      (DWORD)(g_opt.ime_sim.size() * sizeof(wchar_t)), nullptr, 0);
            LOGI("ime-sim: ImmSetCompositionString %s", ok ? "accepted" : "refused");
            ::ImmReleaseContext(hwnd, ctx);
        }
        else
            LOGI("ime-sim: the window has no input method context");
    }

    feed_pointer(now);

    bg = app_ui::Theme::window().u32();   // 0xAABBGGRR

    dil::Frame f = dil::begin_fullscreen(dil::desktop::scale(), dil::desktop::safe_area());
    dil::phase_mark(dil::kPhaseHostBefore);
    screen().build(f.ctx);
    dil::end(f);
    dil::phase_mark(dil::kPhaseEnd);
    // The shape this frame's hover pass found (MouseArea.cursorShape).
    w32::show_cursor(hwnd, dil::input::cursor_shape());

    // Accessible.name and .description, worked out once a client has asked
    // for the tree (dil::a11y::names_wanted()): the next frame has them all.
    {
        // active() stays true once a client has asked, and takes a lock: asked
        // once a frame only until then.
        static bool asked = false;
        if (!asked)
            asked = w32::uia::active();
        if (asked != dil::a11y::names_wanted())
        {
            dil::a11y::set_names_wanted(asked);
            if (asked)
                dil::want_next_frame();
        }
    }

    // The accessibility snapshot, once a client has asked for it; and the taps a
    // client made (Invoke, Toggle) become the next frame's press and release.
    w32::uia::update(screen().root());
    bool tapped = false;
    for (const dil::Vec2& tp : w32::uia::take_taps())
    {
        mouse.changes.push_back({ true, tp.x, tp.y });
        mouse.changes.push_back({ false, tp.x, tp.y });
        mouse.x     = tp.x;
        mouse.y     = tp.y;
        mouse.valid = true;
        tapped      = true;
    }

    // A client's tap is pressed in the next frame, which it must get: setting
    // `next` above and then this was what left one waiting for whatever woke
    // the window next.
    dil::phase_mark(dil::kPhaseHostAfter);
    dil::phase_steps_use(nullptr);   // this window's table: no one else's marks
    const dil::FrameWants w = dil::take_frame_wants();
    next      = w.next || tapped;
    at        = w.at;
    fast_next = w.fast_only && !tapped;
    fast_fb_w = fb_w;
    fast_fb_h = fb_h;

    // --check-layout: every item this frame's incremental pass placed
    // differently from a whole-tree pass, to the log (the first 200).
    if (dil::layout_check())
    {
        static int logged = 0;
        for (const dil::LayoutMismatch& x : dil::layout_mismatches())
            if (logged++ < 200)
                LOGI("layout check: item %p: incremental %.1f,%.1f %.1fx%.1f  whole tree %.1f,%.1f %.1fx%.1f",
                     (const void*)x.item, (double)x.incremental.x, (double)x.incremental.y,
                     (double)x.incremental.w, (double)x.incremental.h, (double)x.full.x, (double)x.full.y,
                     (double)x.full.w, (double)x.full.h);
        dil::clear_layout_mismatches();
    }

    // Theme.desktopScale: how large a dp is against the Windows scale factor.
    // A change (a handler writing it this frame) takes effect from the next
    // frame's set_real_display(), which lays the window out again as a move to
    // a monitor of another DPI does.
    // Compared with what was asked, not with the clamped factor, so a value
    // out of range does not ask for a frame forever.
    static float asked_factor = -1.0f;
    const float  factor       = (float)app_ui::Theme::desktopScale();
    if (factor != asked_factor)
    {
        asked_factor = factor;
        dil::desktop::set_desktop_factor(factor);
        next = true;
    }

    // ApplicationWindow's minimumWidth and the rest (WM_GETMINMAXINFO reads
    // them): when they move, the window is put inside them once the frame is
    // done. The user's own drags then stop at them.
    static int seen_limits[4] = { 0, 0, 0, 0 };
    const dil::WindowState& mw = dil::main_window();
    const int limits[4] = { mw.min_width, mw.min_height, mw.max_width, mw.max_height };
    if (!std::equal(limits, limits + 4, seen_limits))
    {
        std::copy(limits, limits + 4, seen_limits);
        ::PostMessageW(hwnd, kClampSizeMsg, 0, 0);
    }

    // The root's written width and height (see root_w): the window follows
    // when they change -- written, rebound, or the same dp at another scale.
    // `fill`, a percentage (`100% - 40` reads the window's own size) and a
    // size from the content are not written ones: those leave the window be.
    {
        const dil::Item& r = screen().root();
        const auto written = [](dil::SizeMode m, float frac, float off) {
            return m == dil::SizeMode::Affine && frac == 0.0f && off >= 1.0f ? (int)(off + 0.5f) : 0;
        };
        const int want_w = written(r.w_mode, r.w_frac, r.w_off);
        const int want_h = written(r.h_mode, r.h_frac, r.h_off);
        if (want_w != root_w || want_h != root_h)
        {
            root_w = want_w;
            root_h = want_h;
            if ((want_w && want_w != fb_w) || (want_h && want_h != fb_h))
            {
                fit_w       = want_w;
                fit_h       = want_h;
                fit_pending = true;
                ::PostMessageW(hwnd, kFitRootMsg, 0, 0);
            }
        }
    }

    // ApplicationWindow's title: the caption, and what Narrator names the
    // window; "" is the manifest's name again (review 2026-11-22c #4). A
    // Window { }'s own goes through win_changed() instead.
    static std::string seen_title;
    if (mw.title != seen_title)
    {
        seen_title = mw.title;
        const std::wstring t = w32::widen(mw.title.empty() ? std::string(DIL_WIN_APP_NAME) : mw.title);
        ::SetWindowTextW(hwnd, t.c_str());
        w32::uia::attach(hwnd, t.c_str());
    }
}

// The client area made fit_w by fit_h px (0: that side as it is), the frame
// around it kept, and the window kept on its monitor's work area. Not while
// full screen, maximised or minimised: the size is the system's then.
void AppLoop::fit_to_root()
{
    fit_pending = false;
    dirty       = true;
    // Not shown yet (draw_frame's first show waited for this): the next
    // frame is drawn and presented whole, so it reaches that show even when
    // nothing below changes the size -- a frame that changed nothing is
    // skipped before it.
    if (!first_shown)
        damage.reset();
    if (full || ::IsZoomed(hwnd) || ::IsIconic(hwnd))
        return;
    RECT cr, wr;
    if (!::GetClientRect(hwnd, &cr) || !::GetWindowRect(hwnd, &wr))
        return;
    const LONG cw = fit_w > 0 ? fit_w : cr.right - cr.left;
    const LONG ch = fit_h > 0 ? fit_h : cr.bottom - cr.top;
    if (cw == cr.right - cr.left && ch == cr.bottom - cr.top)
        return;
    // The frame as it is now, at this DPI: what the window is past its client area.
    LONG w = cw + (wr.right - wr.left) - (cr.right - cr.left);
    LONG h = ch + (wr.bottom - wr.top) - (cr.bottom - cr.top);
    LONG x = wr.left, y = wr.top;
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    if (::GetMonitorInfoW(::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi))
    {
        const RECT& wa = mi.rcWork;
        w = std::min(w, wa.right - wa.left);
        h = std::min(h, wa.bottom - wa.top);
        if (x + w > wa.right)  x = wa.right - w;
        if (y + h > wa.bottom) y = wa.bottom - h;
        x = std::max(x, wa.left);
        y = std::max(y, wa.top);
    }
    // WM_GETMINMAXINFO still holds: the manifest's min_size and the
    // ApplicationWindow's limits win over a written size.
    ::SetWindowPos(hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

void AppLoop::draw_frame()
{
    if (in_frame)
        return;
    // Minimised -- but with a window of its own still up that is owned by
    // nothing (an independent Window): the frames go on, built and not drawn
    // for the app's window (`main_down` below), drawn for the others. What a
    // Window shows is worked out in the screen's build, so that is not skipped.
    const bool iconic    = ::IsIconic(hwnd) != FALSE;
    const bool main_down = iconic && surface && fb_w > 0 && fb_h > 0 && w32::native_windows_need_frames();
    if (!surface || fb_w <= 0 || fb_h <= 0 || (iconic && !main_down))
    {
        // Nothing to draw into (minimised). Returning with `dirty` (or `next`,
        // or a past `at`) still set made sleep_ms() 0 and the loop spun a core
        // for as long as the window was down (2026-11-04: ~100% of a core).
        // What arrived off the frame thread still runs -- a server's sockets,
        // dil::after timers, a work task's posts -- and the loop then sleeps
        // until the soonest of those is due or a post wakes it; the screen is
        // built again once the window is back (WM_SIZE marks it dirty).
        dirty  = false;
        posted = false;
        in_frame = true;
        const double now = NowSeconds();
        dil::set_frame_time(0.0f, now);
        dil::run_frame_tasks();
        const dil::FrameWants w = dil::take_frame_wants();
        fast_next  = false;
        hold_until = 0.0;
        // A task asking for "the next frame" (a response handled, a screen to
        // redraw) is looked at again a refresh period later, not at once.
        next = false;
        at   = w.at;
        if (w.next)
        {
            const double p = pacer.period() > 0.0 ? pacer.period() : 1.0 / 60.0;
            if (now + p < at)
                at = now + p;
        }
        in_frame = false;
        return;
    }
    in_frame         = true;
    const bool woken = dirty;
    dirty            = false;

    const double now = NowSeconds();
    // The wall clock snapped to DWM's refresh period (dil_pacing.h, P13). Not
    // DWM's vblank time: DWM updates it only when it composes, so it can be
    // ~100 ms old on a high-refresh screen, and frames stepped by it stall and
    // then jump (tools/dil-pacing/win_vsync_probe.cpp: 48% of frames off by
    // the vblank, 0.4% by the snapped wall clock).
    // The period is the window's own monitor's: DWM's figure is the primary
    // display's, and a window on a monitor of another rate was snapped to the
    // wrong one -- not at all, that is.
    double period = 0.0;
    if (dil::desktop::win32::window_refresh_period(hwnd, &period))
    {
        // (Another display, another rate: what the frames cost is judged afresh.)
        if (refresh > 0.0 && fabs(period - refresh) > 0.05 * refresh)
            divisor.reset();
        refresh = period;
        pacer.set_period(period);
    }
    float dt = pacer.step(now);
    last     = now;
    in_run   = prev_start > 0.0 && now - prev_start < 0.1;
    // A frame of a run begun sooner than a refresh after the one before it is
    // still shown a refresh after that one, whenever it was built -- so that
    // is how far its animations move. (The frame that puts the loop a frame
    // ahead of the display again after a pause begins right after the one
    // before it, and the one after that part of a refresh later: by the clock
    // they moved next to nothing, and showed nearly the same picture again.)
    // With a divisor, `divisor` refreshes. Never less than the clock says: a
    // frame that came late moved as far as it took.
    if (in_run && refresh > 0.0 && now - prev_start < refresh * divisor.divisor())
        dt = (float)(refresh * divisor.divisor());
    prev_start = now;
    g_frames.dt_ms += (double)dt * 1000.0;
    g_frames.divisor = divisor.divisor();
    if (test_cost > 0.0)
        for (const double until = NowSeconds() + test_cost; NowSeconds() < until;) {}
    // The size this frame is built for: a resize from inside it (full screen
    // asked for by a handler, the window moved to a monitor of another scale)
    // arrives as a WM_SIZE before the frame is drawn.
    const int built_w = fb_w, built_h = fb_h;
    pace_others  = false;
    others_paced = false;

    owner->dt_  = dt;
    owner->now_ = now;
    ++owner->frames_;

    dil::set_frame_time(dt, now);
    // Only fast animations asked for this frame -- a spinner turning -- and
    // nothing woke the window or came due: last frame's draw list, with what
    // they move rewritten, instead of building the screen ("Fast frames" in
    // dil.h). Not with a scripted check running. Refused, the screen is
    // built as any other frame.
    const bool due  = at < dil::kNever && now >= at;
    const bool try_fast = fast_next && !woken && !due && !owner->per_frame_ && fb_w == fast_fb_w &&
                          fb_h == fast_fb_h && g_opt.clicks.empty() && g_opt.hovers.empty() &&
                          g_opt.shot.empty();
    const double f0   = NowMs();
    const bool   fast = try_fast && dil::fast_frame(dt);
    g_frames.fast_ms += NowMs() - f0;
    if (try_fast && !fast)
        ++g_frames.refused;
    uint32_t bg = 0;
    if (fast)
    {
        // What the fast animations asked of the next frame; `at` stays the
        // last full frame's.
        const dil::FrameWants w = dil::take_frame_wants();
        next      = w.next;
        fast_next = w.fast_only;
        if (w.at < at)
            at = w.at;
        bg = app_ui::Theme::window().u32();
    }
    else
    {
        if (g_frames.force >= 3)
        {
            dil::relayout_all();
            dil::repaint_all();
        }
        const double b0 = NowMs();
        build_frame(now, bg);
        if (g_trace_start && owner->frames_ <= 8)
            start_mark("frame %d built in %.2f ms", owner->frames_, NowMs() - b0);
        if (g_frames.on)
        {
            ++g_frames.built;
            g_frames.build_ms += NowMs() - b0;
            ++(woken ? (posted ? g_frames.post : g_frames.msg) : due ? g_frames.due : g_frames.asked);
        }
    }
    posted = false;
    if (fast)
        ++g_frames.fast;
    if (g_frames.force)
    {
        next      = true;
        fast_next = false;
        if (g_frames.force >= 2)
            damage.reset();
    }

    // P14: what changed since the frame shown last. Nothing: the window
    // already shows this frame -- nothing is drawn and nothing presented. A
    // change: the swap chain's buffer keeps an older frame (its age), so only
    // what changed since then is drawn, and presented as the dirty part.
    bool              all     = false;
    const double        m0      = NowMs();
    const dil::ClipRect changed = fast ? damage.known(dil::fast_frame_damage(), all)
                                       : damage.frame(dil::draw_list(), fb_w, fb_h, bg, all);
    g_frames.damage_ms += NowMs() - m0;
    g_frames.paint_ms += dil::paint_ms_take();
    const bool        shooting = !g_opt.shot.empty();
    const bool unchanged =
        !all && changed.empty() && !shooting && !(g_opt.lose_at && owner->frames_ == g_opt.lose_at);
    // Resized from inside the frame (see built_w): the list is laid out for
    // the old size, and drawn into the new one it showed for a frame as the
    // old picture in a corner of the new window. Not drawn; the WM_SIZE has
    // asked for the frame that is built for the new size.
    const bool resized = fb_w != built_w || fb_h != built_h;
    if (unchanged || main_down || resized)
    {
        if (unchanged)
        {
            damage.not_shown();
            dil::note_frame_shown();   // the window shows this frame already (dil.h)
        }
        else
            damage.reset();   // worked out and not shown: nothing to compare the next with
        // Nothing of the app's window is presented: what paces the loop is the
        // first other window that presents, if one does.
        const double c1 = NowSeconds();
        pace_others = true;
        other_windows(now, fast);
        pace_others = false;
        // (A window that waited for the display in there: its wait is no cost.)
        note_cost((c1 - now) + (others_paced ? 0.0 : NowSeconds() - c1));
        trace_frame(now, dt, main_down ? "down" : resized ? "resized" : "skipped", 0.0);
        ++g_frames.skipped;
        g_frames.tick(NowMs(), &steps_);
        hold_until = 0.0;
        if (next && !others_paced)
        {
            const double p = pacer.period() > 0.0 ? pacer.period() : 1.0 / 60.0;
            hold_until     = now + p;
        }
        in_frame = false;
        return;
    }
    hold_until = 0.0;
    // The graphics device still being made on its thread (start_main_device): this frame is not
    // drawn, nor its windows', and the loop goes on meanwhile -- posted work (a folder's first
    // read) is done, not left waiting behind a frame stuck on the device. That thread wakes the
    // loop when it is done, and the next frame is drawn whole.
    if (w32::main_device_pending())
    {
        damage.reset();
        in_frame = false;
        // Not again until something wakes the loop (that thread, posted work, input): what this
        // frame asked of the next is asked again by the frame that is drawn (its build).
        next      = false;
        fast_next = false;
        at        = dil::kNever;
        static bool said = false;
        if (!said)
            start_mark("frame %d not drawn: the device is still being made", owner->frames_);
        said = true;
        return;
    }
    const dil::ClipRect need = damage.for_age(partial_ok ? w32::surface_buffer_age(surface) : 0, all);

    // Lost device: the target cannot be drawn into this frame. Ask for another.
    const float cr = (float)(bg & 0xFF) / 255.0f, cg = (float)((bg >> 8) & 0xFF) / 255.0f,
                cb = (float)((bg >> 16) & 0xFF) / 255.0f;
    // A device begin_surface() had to make again (a lost one) is lost for this frame
    // too: it was built against the old one's textures -- the atlas pages are made
    // again at the next frame's top -- and the partial frames after it never repainted
    // the text it drew as blocks (windows-suite's device-loss check, found by rdil R9).
    const int  generation = dil::graphics_generation();
    const bool begun      = w32::begin_surface(surface, fb_w, fb_h, cr, cg, cb, !all);
    if (!begun || dil::graphics_generation() != generation)
    {
        damage.reset();   // nothing was shown: the next frame is drawn whole
        in_frame = false;
        next     = true;
        // Nothing to draw into, and no telling for how long (no device could
        // be made again, no swap chain for the window): tried again in a
        // while, not at once -- `next` alone had the loop try without a pause,
        // a core spent for as long as it went on. (A device that was made
        // again is drawn with at once: that is the other half of the test.)
        if (!begun)
            hold_until = now + 0.1;
        return;
    }
    dil::DrawShared& shared = dil::draw_shared();
    shared.partial  = !all;
    shared.damage   = need;
    shared.clear[0] = cr;
    shared.clear[1] = cg;
    shared.clear[2] = cb;
    shared.clear[3] = 1.0f;
    const double d0 = NowMs();
    w32::render_surface(surface, dil::draw_list(), fb_w, fb_h);
    g_frames.gpu_ms += NowMs() - d0;
    shared.partial = false;

    static bool first_logged = false;   // once: the first show may wait a frame (fit_to_root)
    if (!first_logged && (first_logged = true))
        LOGI("first frame drawn %.1f ms after the app started (%s)", NowMs() - started_ms,
             w32::surface_description(surface));

    // --shot: an idle app draws nothing, so keep drawing until the settled
    // frame that is the picture.
    if (!g_opt.shot.empty())
        next = true;
    if (!g_opt.shot.empty() && ++frames_shot >= g_opt.shot_frames)
    {
        std::vector<uint8_t> rgb;
        bool ok = w32::read_surface(surface, 0, 0, fb_w, fb_h, rgb);
        if (ok)
        {
            // A 24-bit BMP, top row last as the format wants.
            const int stride = (fb_w * 3 + 3) & ~3;
            std::vector<uint8_t> bmp((size_t)stride * (size_t)fb_h, 0);
            for (int y = 0; y < fb_h; ++y)
                for (int x = 0; x < fb_w; ++x)
                {
                    const uint8_t* s = &rgb[((size_t)y * (size_t)fb_w + (size_t)x) * 3];
                    uint8_t*       d = &bmp[(size_t)(fb_h - 1 - y) * (size_t)stride + (size_t)x * 3];
                    d[0] = s[2]; d[1] = s[1]; d[2] = s[0];
                }
            BITMAPFILEHEADER fh{};
            BITMAPINFOHEADER ih{};
            ih.biSize = sizeof ih; ih.biWidth = fb_w; ih.biHeight = fb_h; ih.biPlanes = 1; ih.biBitCount = 24;
            ih.biCompression = BI_RGB; ih.biSizeImage = (DWORD)bmp.size();
            fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + ih.biSizeImage;
            if (FILE* out = dil::open_local(g_opt.shot, "wb"))   // UTF-8, as --shot was read
            {
                fwrite(&fh, sizeof fh, 1, out);
                fwrite(&ih, sizeof ih, 1, out);
                fwrite(bmp.data(), 1, bmp.size(), out);
                fclose(out);
                LOGI("wrote %s (%d x %d px, %s)", g_opt.shot.c_str(), fb_w, fb_h, w32::surface_description(surface));
            }
            else
                ok = false;
        }
        if (!ok)
            exit_code = 1;
        quit = true;
        ::PostQuitMessage(0);
    }

    if (g_opt.lose_at && owner->frames_ == g_opt.lose_at)
    {
        LOGI("simulating a lost device on frame %d", owner->frames_);
        w32::simulate_device_loss(surface);
    }

    // Show the main window's frame first; a Window element's own windows
    // are drawn after it, each in a frame of its own.
    // (Shown for `divisor` refreshes when the frames cannot keep up with one.)
    const double c1 = NowSeconds();
    const bool   presented =
        w32::present_surface(surface, all ? nullptr : &changed, divisor.divisor() > 1 ? divisor.divisor() : -1);
    const double c2 = NowSeconds();
    if (!presented)
    {
        next = true;   // device lost: draw again once it has been made again
        damage.reset();
    }
    else
        dil::note_frame_shown();   // frames on screen (dil.h)

    g_frames.draw_ms += NowMs() - d0;
    ++g_frames.shown;
    g_frames.tick(NowMs(), &steps_);
    const double o0 = NowMs();
    other_windows(now, fast);
    // What the frame cost this thread: all of it but the present, which may
    // have waited for the display.
    note_cost((c1 - now) + (NowSeconds() - c2));
    trace_frame(now, dt, fast ? "fast" : "shown", (c2 - c1) * 1000.0);
    if (g_trace_start && owner->frames_ <= 8)
        start_mark("frame %d: main window shown, its windows drawn in %.2f ms", owner->frames_, NowMs() - o0);
    if (g_trace_start && owner->frames_ == 1 && w32::main_device_note()[0])
        start_mark("%s", w32::main_device_note());

    // The first show waits for a size the root asked for: this frame was
    // drawn at the old one, the next at the new (fit_to_root marks it dirty).
    if (!first_shown && !fit_pending)
    {
        first_shown = true;
        // A file on the command line ("Open with", a double-click): the app's hook.
        if (!g_opt.open_arg.empty())
        {
            wchar_t full[MAX_PATH] = {};
            const std::wstring w   = w32::widen(g_opt.open_arg);
            // Past MAX_PATH the call answers the size it needs, not 0, and `full` is empty.
            const DWORD got = ::GetFullPathNameW(w.c_str(), MAX_PATH, full, nullptr);
            std::string abs = got > 0 && got < MAX_PATH ? w32::narrow(full) : g_opt.open_arg;
            dil::platform::deliver_open_file(abs);
            g_opt.open_arg.clear();
        }
        if (!g_opt.hidden && !dil::app_window::start_hidden() && !::IsWindowVisible(hwnd))
            ::ShowWindow(hwnd, SW_SHOW);
    }
    in_frame = false;
}

// How long the loop may sleep, exactly, in seconds: 0 for not at all, negative
// for no limit (sleep_ms() is this in whole milliseconds, rounded up).
double AppLoop::sleep_seconds() const
{
    if (dirty)
        return 0.0;
    const double until = next ? (held() ? hold_until : 0.0) : at;
    if (next && until <= 0.0)
        return 0.0;
    if (until >= dil::kNever)
        return -1.0;
    const double s = (until < at ? until : at) - NowSeconds();
    return s > 0.0 ? s : 0.0;
}

int AppLoop::sleep_ms() const
{
    if (dirty)
        return 0;
    // Held after a skipped frame: until the period runs out, never past `at`.
    const double until = next ? (held() ? hold_until : 0.0) : at;
    if (next && until <= 0.0)
        return 0;
    if (until >= dil::kNever)
        return -1;
    const double soonest = until < at ? until : at;
    const double ms      = (soonest - NowSeconds()) * 1000.0;
    if (ms <= 0.0)
        return 0;
    return ms > 3600000.0 ? 3600000 : (int)ceil(ms);
}

// A frame took `seconds` of this thread to make. Of a run of frames (an
// animation, a drag): the divisor is judged again -- a frame on its own, after
// a quiet spell, says nothing about whether frames can keep up.
void AppLoop::trace_frame(double start, float dt, const char* what, double present_ms)
{
    if (!trace_pace)
        return;
    LOGI("pace +%6.2f ms dt %6.2f %s %-7s present %5.2f ms%s%s", (start - trace_prev) * 1000.0, (double)dt * 1000.0,
         waited ? "waited" : "nowait", what, present_ms, next ? " next" : "", held() ? " held" : "");
    trace_prev = start;
}

void AppLoop::note_cost(double seconds)
{
    if (!divisor_on || !in_run || refresh <= 0.0)
        return;
    const int was = divisor.divisor();
    const int now = divisor.frame(seconds, refresh);
    if (now != was)
        LOGI("frames are shown every %d refresh(es) now: they take %.1f ms, a refresh is %.1f ms", now,
             divisor.average() * 1000.0, refresh * 1000.0);
}

bool AppLoop::frame_due() const
{
    return dirty || (next && !held()) || (at < dil::kNever && NowSeconds() >= at);
}

// What the loop looks at once the waiting messages are dispatched, before it
// asks whether a frame is due -- run_()'s loop, and the timer that stands in
// for it inside a loop of Windows' own (modal_tick), which looked only at the
// wake: what a message's handler asked for outside a frame waited there for
// the drag to end.
void AppLoop::after_messages()
{
    if (g_woken.exchange(false, std::memory_order_acq_rel))
        dirty = posted = true;
    // Something those messages ran wants a frame (a model changed from a
    // WinEvent hook, a global set from WM_COPYDATA): asked for outside a
    // frame, nothing else would draw it until a timer did -- up to a
    // second later (an app's active-window colour, after the clock's tick).
    if (dil::next_frame_wanted())
        next = true;
    // And a time asked for from them (a dil::after() or a Timer started
    // in a handler): the loop sleeps until then, not until its old `at`
    // -- which left an app's refresh after a WinEvent waiting for the
    // next wake, a second or the clock's minute later (2026-11-26).
    // Counted from the last frame's time there (want_frame_in), so the
    // wait meant is `asked - frame_time()`, from now.
    if (const double asked = dil::take_frame_wanted_at(); asked < dil::kNever)
    {
        const double wait = asked - dil::frame_time();
        const double due  = NowSeconds() + (wait > 0.0 ? wait : 0.0);
        if (due < at)
            at = due;
    }
}

// The frame loop's turn from inside a loop of Windows' own (a border or title
// bar dragged, the system menu, a drag going out), by the timer that loop
// dispatches. A frame when one is due -- and, while frames go on being asked
// for and nothing waits in the queue, the next ones too, each held to the
// display by its own present: the timer alone comes 10 ms apart at best, 100
// frames a second where the display may show 144.
void AppLoop::modal_tick()
{
    if (in_frame)
        return;
    after_messages();
    for (int n = 0; n < 4 && frame_due(); ++n)
    {
        draw_frame();
        if (HIWORD(::GetQueueStatus(QS_ALLINPUT)) != 0)
            break;
    }
}

// The handle to wait on before the frame that is due (surface_frame_handle),
// or null: none, the window not in sight (the display takes no frames from a
// window that is hidden or minimised, so the wait would only run out), or a
// wait ran out a moment ago.
HANDLE AppLoop::frame_handle() const
{
    if (!surface || !first_shown || NowSeconds() < frame_wait_off || !::IsWindowVisible(hwnd) || ::IsIconic(hwnd))
        return nullptr;
    return w32::surface_frame_handle(surface);
}

//-----------------------------------------------------------------------------
// Application
//-----------------------------------------------------------------------------

Application::~Application() {}

float Application::scale() const { return dil::desktop::scale(); }

Rect Application::safe_area() const { return dil::desktop::safe_area(); }

void Application::request_frame() { wake_loop(); }

void Application::quit()
{
    g_really_quit = true;
    if (g_loop && g_loop->hwnd)
        ::PostMessageW(g_loop->hwnd, WM_CLOSE, 0, 0);
}

int Application::run_(Factory create, FrameFn per_frame, void* per_frame_ctx)
{
    AppLoop& loop = *g_loop;
    loop_          = &loop;
    per_frame_     = per_frame;
    per_frame_ctx_ = per_frame_ctx;

    // The app's screen, built now: building it is when its `persist property`s
    // are read back, and the settings store is open by here. Never destroyed.
    screen_ = create();
#if defined(DIL_INSPECT)
    dil::inspect::start(screen_);   // the live inspector
#endif
#if DIL_FEATURE_ALARMS
    // The alarm this launch is for (--dil-alarm): its task, now that the
    // screen exists to show its ring.
    if (g_opt.alarm_id)
        dil::alarm::win32::start_in_app(g_opt.alarm_id);
#endif

    // The window is shown by the first frame it draws, so it never flashes
    // blank; a window that will never draw (--hidden) is simply never shown.
    loop.dirty = true;
    // DIL_FRAMES=2: the frame log names what asks for the next frame.
    if (const char* f = getenv("DIL_FRAMES"))
    {
        if (f[0] == '2')
            dil::set_want_probe(&want_probe);
        if (f[0] == '3')   // the same stacks, for relayout() instead
            dil::set_relayout_probe(&want_probe);
    }
    // DIL_NO_FAST=1: every frame built in full ("Fast frames" in dil.h).
    if (getenv("DIL_NO_FAST"))
        dil::set_fast_frames(false);
    // This loop runs the frame tasks: a dil::work runner on another thread (an
    // alarm's task) waits for them instead of pumping them itself.
    dil::set_host_pumping(true);
    dil::host_notes_frames_shown();   // draw_frame() says so as it presents (dil.h)

    for (;;)
    {
        int timeout = loop.sleep_ms();
        // A frame is due now: the display is waited for first, here, along
        // with the messages -- not inside the frame's present, which held the
        // thread with the frame already built (its input a frame old by the
        // time it showed) and the pump asleep. The swap chain keeps one frame
        // waiting at most, and its handle says when it can take another. It
        // is signalled already when nothing was presented lately, so a frame
        // after a quiet spell waits for nothing. A wait that does not come
        // through in kFrameWaitMs is given up on for a second (frame_handle).
        const double kFrameWaitMs = 50.0;
        // (The display's handle goes first: of several that are signalled the
        // wait answers the first, and a worker's wakes coming one after
        // another would otherwise hide it for good.)
        HANDLE       handles[2]   = { g_wake_event, nullptr };
        DWORD        count        = 1;
        bool         for_display  = false;
        if (timeout == 0)
            if (const HANDLE fh = loop.frame_handle())
            {
                if (loop.frame_wait_since <= 0.0)
                    loop.frame_wait_since = NowSeconds();
                const double left = kFrameWaitMs - (NowSeconds() - loop.frame_wait_since) * 1000.0;
                if (left > 0.0)
                {
                    handles[0]  = fh;
                    handles[1]  = g_wake_event;
                    count       = 2;
                    for_display = true;
                    timeout          = (int)ceil(left);
                }
                else
                {
                    loop.frame_wait_off   = NowSeconds() + 1.0;
                    loop.frame_wait_since = 0.0;
                }
            }
        // A short sleep -- a frame held a refresh because the one before it
        // changed nothing, a timer due in a moment -- is by a timer finer than
        // the system's tick: the wait's own timeout is in whole ticks of 15.6
        // ms, so "a refresh" (5.6 ms at 180 Hz, 16.7 at 60) came out as one to
        // three of them, and every frame of an animation that moved less than
        // a pixel was followed by a pause the eye could see.
        static const HANDLE fine_timer =
            ::CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */,
                                     TIMER_ALL_ACCESS);
        bool fine = false;
        if (!for_display && fine_timer && timeout > 0 && timeout <= 40)
        {
            const double s = loop.sleep_seconds();
            if (s > 0.0)
            {
                LARGE_INTEGER due;
                due.QuadPart = -(LONGLONG)(s * 1e7);   // (relative, in 100 ns)
                if (due.QuadPart > -1)
                    due.QuadPart = -1;
                if (::SetWaitableTimer(fine_timer, &due, 0, nullptr, nullptr, FALSE))
                {
                    handles[count++] = fine_timer;
                    timeout += 16;   // (should the timer not come)
                    fine = true;
                }
            }
        }
        const DWORD r = ::MsgWaitForMultipleObjectsEx(count, handles, timeout < 0 ? INFINITE : (DWORD)timeout,
                                                      QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (fine)
            ::CancelWaitableTimer(fine_timer);
        // The display is ready (the frame is built now), or only messages or
        // a wake came: those are seen to, and the wait goes on next time round.
        bool display_ready = !for_display;
        if (for_display && r == WAIT_OBJECT_0)
        {
            w32::surface_frame_waited(loop.surface);
            display_ready = true;
        }
        MSG msg;
        while (::PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
            {
                // The screen is never destroyed: its onDestruction runs now.
                screen_->dil_quit_(dil::desktop::scale());
                loop.save_geometry();
                dil::set_host_pumping(false);
                loop_ = nullptr;
                return loop.exit_code;
            }
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        loop.after_messages();
        if (display_ready && loop.frame_due())
        {
            loop.frame_wait_since = 0.0;
            loop.waited           = for_display;
            loop.draw_frame();
            loop.waited = false;
        }
    }
}

//-----------------------------------------------------------------------------
// The entry
//-----------------------------------------------------------------------------

struct AppHost
{
    static int enter(HINSTANCE inst, int show)
    {
        (void)show;
        static AppLoop loop;
        g_loop = &loop;
        dil::set_window_layout_hook(&lay_out_other_windows);
        // The mouse settings' "lines to scroll at a time", for an app whose wheel
        // follows the system's (dil::WheelScroll); read at each notch, so a change
        // there applies at once. "One screen at a time" is a page.
        dil::set_wheel_lines_hook(+[]() -> float {
            UINT n = 3;
            if (!::SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &n, 0))
                return 3.0f;
            return n == WHEEL_PAGESCROLL ? -1.0f : (float)n;
        });

        w32::enable_dpi_awareness();

        // A second launch of a single-instance app hands its file to the first
        // and goes (decision 16).
#if DIL_FEATURE_NOTIFICATIONS
        dil::notify::win32::configure(DIL_WIN_APP_ID, DIL_WIN_APP_NAME);
        // A toast's tap with the app already running: hand it over and go.
        if (!g_opt.notify_tap.empty())
        {
            if (HWND first = ::FindWindowW(kClassName, nullptr))
            {
                COPYDATASTRUCT cds{};
                cds.dwData = dil::notify::win32::kCopyDataTap;
                cds.cbData = (DWORD)g_opt.notify_tap.size() + 1;
                cds.lpData = (PVOID)g_opt.notify_tap.c_str();
                ::SendMessageW(first, WM_COPYDATA, (WPARAM)nullptr, (LPARAM)&cds);
                // A tap on a toast shows the app, an alarm's hidden launch
                // included; a button's action leaves it as it is.
                if (g_opt.notify_tap.find(":act?") == std::string::npos)
                {
                    if (!::IsWindowVisible(first))
                        ::ShowWindow(first, SW_SHOW);
                    if (::IsIconic(first))
                        ::ShowWindow(first, SW_RESTORE);
                    ::AllowSetForegroundWindow(ASFW_ANY);
                    ::SetForegroundWindow(first);
                }
                return 0;
            }
            // None running: a button of an alarm toast whose ring is over has
            // nothing to act on -- out, with no window. A tap is the app, and
            // waits for its hook.
            if (g_opt.notify_tap.find(":act?") != std::string::npos)
                return 0;
            dil::notify::win32::deliver_tap_uri(g_opt.notify_tap);
        }
#endif
#if DIL_FEATURE_ALARMS
        // dil::alarm: a launch with no window for an alarm
        // quits when its ring is over, unless a tap showed the window meanwhile.
        dil::alarm::win32::set_task_over_hook([] {
            if (g_loop && g_loop->hwnd && !::IsWindowVisible(g_loop->hwnd))
                ::PostMessageW(g_loop->hwnd, WM_CLOSE, 0, 0);
        });
        // Task Scheduler started the exe for an alarm: its toast goes up and
        // the running instance rings it; with none, this launch is the app,
        // with no window shown until a tap on the toast asks for one.
        if (g_opt.alarm_id)
        {
            dil::platform::set_app_id(DIL_WIN_APP_ID);
            if (g_opt.log_file)
                open_log_file();
            dil::set_log_hook(&log_hook);
            // The main thread's apartment as the window wants it (OLE, for
            // drops), before the toast's WinRT calls would pick the other.
            ::OleInitialize(nullptr);
            if (dil::alarm::win32::fire_command(g_opt.alarm_id, kClassName))
                return 0;
            g_opt.hidden = true;
        }
#endif
#if DIL_INBOUND
        // LINKS: the schemes, so a "myapp:..." argument is told from a file.
        // One with the app already running goes to it, single instance or not:
        // a link means the app, not another window of it.
        dil::platform::inbound_host_start();
        if (!g_opt.unregister && dil::platform::is_link(g_opt.open_arg))
        {
            if (dil::platform::win32::forward_link(kClassName, g_opt.open_arg))
                return 0;
        }
#endif
        if (g_opt.unregister)
        {
#if DIL_INBOUND
            dil::platform::win32::unregister_schemes(DIL_WIN_APP_ID);
#endif
            dil::platform::win32::unregister_associations(DIL_WIN_APP_ID,
                reinterpret_cast<const dil::platform::win32::Association*>(kDilWinAssociations),
                DIL_WIN_ASSOCIATION_COUNT);
#if DIL_FEATURE_NOTIFICATIONS
            dil::notify::win32::unregister();
#endif
#if DIL_FEATURE_ALARMS
            dil::platform::set_app_id(DIL_WIN_APP_ID);
            dil::alarm::win32::unregister();
#endif
            return 0;
        }
#if DIL_FEATURE_WORK
        // Task Scheduler or BITS started the exe for dil::work: no window, no
        // single-instance check (the app itself may well be open), the task,
        // and out.
        if (!g_opt.task.empty() || !g_opt.download_done.empty())
        {
            dil::platform::set_app_id(DIL_WIN_APP_ID);
            open_log_file();
            dil::set_log_hook(&log_hook);
            dil::desktop::install_platform_hooks();
            const int rc = !g_opt.task.empty()
                               ? dil::work::win32::run_task_command(g_opt.task, g_opt.task_data, g_opt.task_tag,
                                                                    g_opt.task_once)
                               : dil::work::win32::download_done_command(g_opt.download_done);
            if (g_log_file)
                fflush(g_log_file);
            return rc;
        }
#endif
#if DIL_WIN_SINGLE_INSTANCE
        if (!dil::platform::win32::Instance::acquire(kClassName, DIL_WIN_APP_ID, g_opt.open_arg))
            return 0;
#endif

        // The graphics device, begun on a thread now: it is made while the
        // window, the fonts and the app's first frame are (55-65 ms of a ~120 ms
        // launch was spent waiting for it here).
        w32::SurfaceOptions so;
#ifdef DIL_NO_GL
        so.api  = w32::GraphicsApi::D3D11;   // no OpenGL in this app (OPENGL_FALLBACK): --renderer gl is not heard
#else
        so.api  = g_opt.gl ? w32::GraphicsApi::OpenGL : w32::GraphicsApi::D3D11;
#endif
        so.warp = g_opt.warp;
        // DIL_NO_EARLY_DEVICE: made where the window is, as before (a check, a driver it upsets).
        if (!getenv("DIL_NO_EARLY_DEVICE"))
            w32::start_main_device(so, &wake_loop);   // (it wakes the loop for the frame it held up)
        start_mark("graphics device begun on a thread");

        // The identity, before anything asks for a directory.
        dil::platform::set_app_id(DIL_WIN_APP_ID);

        Application self;
        self.started_ms_ = NowMs();
        loop.owner       = &self;
        loop.started_ms  = self.started_ms_;
        self.native_     = inst;

        g_wake_event = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        dil::set_wake_hook(&wake_loop);

        if (g_opt.log_file)
            open_log_file();
        dil::set_log_hook(&log_hook);
        start_marks_flush();

        // The data directory and the settings store `persist property` keeps its
        // values in.
        const std::string files = dil::platform::files_dir();
        dil::desktop::open_settings(files + "\\dil.settings");

        // The assets, from the exe itself.
        {
            HRSRC   res = ::FindResourceW(nullptr, L"DILASSETS", MAKEINTRESOURCEW(10) /* RT_RCDATA */);
            HGLOBAL h   = res ? ::LoadResource(nullptr, res) : nullptr;
            if (h)
                dil::desktop::set_embedded_assets(::LockResource(h), ::SizeofResource(nullptr, res));
        }

        dil::desktop::install_platform_hooks();
        dil::desktop::install_pick_hooks();
        dil::platform::set_hooks(&hook_full_screen, &hook_keep_awake);

        // The window: the manifest's default size (dp) at the monitor's DPI, or
        // the remembered rectangle.
        WNDCLASSEXW wc{ sizeof wc };
        wc.style         = CS_OWNDC;
        wc.lpfnWndProc   = wnd_proc;
        wc.hInstance     = inst;
        wc.hCursor       = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512) /* IDC_ARROW */);
        wc.hIcon         = (HICON)::LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
        wc.hIconSm       = wc.hIcon;
        wc.lpszClassName = kClassName;
        ::RegisterClassExW(&wc);

        const int dpi0 = w32::dpi_for_window(nullptr);
        loop.dpi       = dpi0;
        RECT outer{};
        bool maximised = false;
        const bool restored = loop.restore_geometry(outer, maximised);
        if (!restored)
        {
            RECT work{ 0, 0, 1280, 800 };
            ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            const float s = (float)dpi0 / 96.0f;
            int cw = (int)(DIL_WIN_DEFAULT_W * s + 0.5f), ch = (int)(DIL_WIN_DEFAULT_H * s + 0.5f);
            // Q4: at most 80 % of the work area.
            const int maxw = (int)((work.right - work.left) * 0.8f), maxh = (int)((work.bottom - work.top) * 0.8f);
            if (cw > maxw) cw = maxw;
            if (ch > maxh) ch = maxh;
            outer = { 0, 0, cw, ch };
            ::AdjustWindowRectEx(&outer, WS_OVERLAPPEDWINDOW, FALSE, 0);
            const int ow = outer.right - outer.left, oh = outer.bottom - outer.top;
            outer.left   = work.left + ((work.right - work.left) - ow) / 2;
            outer.top    = work.top + ((work.bottom - work.top) - oh) / 2;
            outer.right  = outer.left + ow;
            outer.bottom = outer.top + oh;
        }

        loop.hwnd = ::CreateWindowExW(0, kClassName, w32::widen(DIL_WIN_APP_NAME).c_str(), WS_OVERLAPPEDWINDOW,
                                      outer.left, outer.top, outer.right - outer.left, outer.bottom - outer.top,
                                      nullptr, nullptr, inst, nullptr);
        if (!loop.hwnd)
        {
            LOGE("cannot create the window");
            return 1;
        }
        loop.dpi = w32::dpi_for_window(loop.hwnd);
        {
            // The app's window for a tray icon (dil_app_window.h).
            dil::app_window::Hooks hk;
            hk.show = [] {
                if (!g_loop || !g_loop->hwnd)
                    return;
                ::ShowWindow(g_loop->hwnd, ::IsIconic(g_loop->hwnd) ? SW_RESTORE : SW_SHOW);
                ::SetForegroundWindow(g_loop->hwnd);
                g_loop->dirty = true;
                wake_loop();
            };
            hk.hide = [] {
                if (g_loop && g_loop->hwnd)
                    ::ShowWindow(g_loop->hwnd, SW_HIDE);
            };
            hk.shown = [] {
                return g_loop && g_loop->hwnd && ::IsWindowVisible(g_loop->hwnd) && !::IsIconic(g_loop->hwnd);
            };
            hk.quit = [] {
                g_really_quit = true;
                if (g_loop && g_loop->hwnd)
                    ::PostMessageW(g_loop->hwnd, WM_CLOSE, 0, 0);
            };
            dil::app_window::install(hk);
        }
        RECT client{};
        ::GetClientRect(loop.hwnd, &client);
        loop.fb_w = client.right - client.left;
        loop.fb_h = client.bottom - client.top;

        start_mark("window made; its surface");
        loop.surface = w32::create_main_surface(loop.hwnd, so);
        start_mark("surface made");
        if (!loop.surface)
        {
            LOGE("no graphics device could be made");
            ::MessageBoxW(nullptr, L"No graphics device could be created.", w32::widen(DIL_WIN_APP_NAME).c_str(),
                          MB_OK | MB_ICONERROR);
            return 1;
        }

        // Windows of `Window` elements, and popups in windows of their own,
        // owned by this one: the same surface family. A popup's is
        // see-through, so its shape is the style's (a menu's rounded corners);
        // so is an AppBarWindow's that says seeThrough (a translucent bar).
        w32::install_window_elements(kWinClass, nullptr,
            w32::WindowBackend{
                [](w32::NativeWin& nw) {
                    nw.backend = w32::create_surface(g_loop->surface, nw.hwnd,
                                                     nw.kind == w32::NativeWin::Kind::Popup || nw.see_through);
                },
                [](w32::NativeWin& nw) { w32::destroy_surface((w32::Surface*)nw.backend); nw.backend = nullptr; },
                [](w32::NativeWin& nw) { w32::resize_surface((w32::Surface*)nw.backend, nw.fb_w, nw.fb_h); },
                []() { if (g_loop) g_loop->dirty = true; },
                []() { return NowSeconds(); },
                w32::transparent_window_ex_style(loop.surface),
                // A Window's border dragged (Windows' modal loop runs, not
                // run_()'s): as the app's own window does in its WM_SIZE and
                // its modal timer -- a resize drawn at once with the frames it
                // takes to settle, and otherwise a frame whenever one is due.
                [](bool resized) {
                    AppLoop* L = g_loop;
                    if (!L || L->in_frame)
                        return;
                    if (resized)
                    {
                        L->after_messages();
                        L->dirty = true;
                        L->draw_frame();
                        for (int extra = 0; L->next && extra < 3; ++extra)
                            L->draw_frame();
                    }
                    else
                        L->modal_tick();
                } },
            loop.hwnd, true);
        loop.mouse.all_buttons = true;
        start_mark("window elements installed");

        dil::desktop::use_system_fonts(16.0f * dil::desktop::scale());
        start_mark("system fonts");
        dil::font::set_default_scale(dil::desktop::scale());   // ...and with the monitor from here on
        dil::load_bundled_fonts();
        start_mark("fonts set up");

        w32::ime_install(loop.hwnd);
        w32::uia::attach(loop.hwnd, w32::widen(DIL_WIN_APP_NAME).c_str());
        start_mark("ime + uia");
        dil::platform::win32::install(loop.hwnd);
        // Files and text dragged in from other apps, onto a DropArea.
        dil::desktop::win32::install_drop_target(loop.hwnd);
        start_mark("platform + drop target");

        // The file types the manifest names: once per version, per user.
        if (DIL_WIN_ASSOCIATION_COUNT > 0 && settings::get_string("dil.assoc.version", "") != DIL_WIN_VERSION)
        {
            wchar_t exe[MAX_PATH] = {};
            ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
            dil::platform::win32::register_associations(
                DIL_WIN_APP_ID, DIL_WIN_APP_NAME,
                reinterpret_cast<const dil::platform::win32::Association*>(kDilWinAssociations),
                DIL_WIN_ASSOCIATION_COUNT, exe);
            settings::set_string("dil.assoc.version", DIL_WIN_VERSION);
        }
#if DIL_INBOUND
        // The schemes LINKS names, the same way: once per version, per user.
        if (!dil::platform::link_schemes().empty() && settings::get_string("dil.links.version", "") != DIL_WIN_VERSION)
        {
            wchar_t exe[MAX_PATH] = {};
            ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
            dil::platform::win32::register_schemes(DIL_WIN_APP_ID, DIL_WIN_APP_NAME, exe);
            settings::set_string("dil.links.version", DIL_WIN_VERSION);
        }
        // A link on the command line is what started the app: delivered now,
        // so launch_url() has it before the first screen is built.
        if (dil::platform::is_link(g_opt.open_arg))
        {
            dil::platform::deliver_link(g_opt.open_arg, true);
            g_opt.open_arg.clear();
        }
#endif
        if (g_opt.log_input)
            loop.mouse.on_button = [](bool down, float x, float y) {
                LOGI("mouse %s at %.0f,%.0f", down ? "down" : "up", (double)x, (double)y);
            };
        loop.read_theme(true);
        if (maximised && !g_opt.hidden && !dil::app_window::start_hidden())
            ::ShowWindow(loop.hwnd, SW_SHOWMAXIMIZED);   // shows it: the remembered state wins over a flash
        dil::desktop::set_lifecycle(dil::app::State::Active);

        // The system's language, followed unless the app chooses one.

        dil::i18n::host_start();

        start_mark("dil_main");
        const int rc = dil_main(self);

        // Teardown: the settings are on disk, the key/pointer state is dropped.
        ::SetThreadExecutionState(ES_CONTINUOUS);
        dil::settings::flush();
        return rc;
    }
};

} // namespace dil

//-----------------------------------------------------------------------------
// wWinMain
//-----------------------------------------------------------------------------

namespace {

// "120,48.5": two numbers with a comma between (--click, --hover). By hand:
// swscanf, and wcstod after it, each brought a part of the C runtime's
// formatted input into every app for the sake of these two test switches.
bool one_number(const wchar_t*& at, float& out)
{
    const wchar_t* p    = at;
    const bool     neg  = *p == L'-';
    if (*p == L'-' || *p == L'+')
        ++p;
    const wchar_t* from = p;
    double         v    = 0.0;
    while (*p >= L'0' && *p <= L'9')
        v = v * 10.0 + (*p++ - L'0');
    if (*p == L'.')
    {
        ++p;
        for (double place = 0.1; *p >= L'0' && *p <= L'9'; place *= 0.1)
            v += (*p++ - L'0') * place;
    }
    if (p == from)
        return false;
    out = (float)(neg ? -v : v);
    at  = p;
    return true;
}

bool two_numbers(const wchar_t* text, float& a, float& b)
{
    if (!one_number(text, a) || *text != L',')
        return false;
    ++text;
    return one_number(text, b);
}

void parse_command_line()
{
    int      argc = 0;
    LPWSTR*  argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    if (!argv)
        return;
    for (int i = 1; i < argc; ++i)
    {
        const std::wstring a = argv[i];
        if (a == L"--console")      dil::g_opt.console = true;
        else if (a == L"--log")     dil::g_opt.log_file = true;
        else if (a == L"--warp")    dil::g_opt.warp = true;
        else if (a == L"--hidden")  dil::g_opt.hidden = true;
        else if (a == L"--unregister") dil::g_opt.unregister = true;
        else if (a == L"--test-capture" && i + 1 < argc) dil::g_opt.test_capture = w32::narrow(argv[++i]);
        else if (a == L"--test-share" && i + 1 < argc)   dil::g_opt.test_share = w32::narrow(argv[++i]);
        else if (a == L"--test-share-text" && i + 1 < argc) dil::g_opt.test_share_text = w32::narrow(argv[++i]);
        else if (a == L"--dil-task" && i + 1 < argc)       dil::g_opt.task = w32::narrow(argv[++i]);
        else if (a == L"--dil-task-data" && i + 1 < argc)  dil::g_opt.task_data = w32::narrow(argv[++i]);
        else if (a == L"--dil-task-tag" && i + 1 < argc)   dil::g_opt.task_tag = w32::narrow(argv[++i]);
        else if (a == L"--dil-task-once")                  dil::g_opt.task_once = true;
        else if (a == L"--dil-download-done" && i + 1 < argc) dil::g_opt.download_done = w32::narrow(argv[++i]);
        else if (a == L"--dil-notify-tap" && i + 1 < argc) dil::g_opt.notify_tap = w32::narrow(argv[++i]);
        else if (a == L"--dil-alarm" && i + 1 < argc)      dil::g_opt.alarm_id = _wtoi(argv[++i]);
        else if (a == L"--renderer" && i + 1 < argc)
        {
            dil::g_opt.gl = std::wstring(argv[++i]) == L"gl";
#ifdef DIL_NO_GL
            if (dil::g_opt.gl)
                dil::log_warning("dil", "--renderer gl: this app was built without the OpenGL renderer "
                                        "(OPENGL_FALLBACK); using Direct3D 11");
#endif
        }
        else if (a == L"--shot" && i + 1 < argc)
            dil::g_opt.shot = w32::narrow(argv[++i]);
        else if (a == L"--ime-sim" && i + 1 < argc)
            dil::g_opt.ime_sim = argv[++i];
        else if (a == L"--click" && i + 1 < argc)
        {
            float cx = 0, cy = 0;
            if (two_numbers(argv[++i], cx, cy))
                dil::g_opt.clicks.push_back({ cx, cy });
        }
        else if (a == L"--hover" && i + 1 < argc)
        {
            float hx = 0, hy = 0;
            if (two_numbers(argv[++i], hx, hy))
                dil::g_opt.hovers.push_back({ hx, hy });
        }
        else if (a == L"--log-input")
        {
            dil::g_opt.log_input = true;
            dil::g_opt.log_file  = true;
        }
        else if (a == L"--no-incremental-layout") dil::set_incremental_layout(false);
        else if (a == L"--check-layout")          dil::set_layout_check(true);
        else if (a == L"--lose-device" && i + 1 < argc)
            dil::g_opt.lose_at = _wtoi(argv[++i]);
        else if (a == L"--shot-frames" && i + 1 < argc)
            dil::g_opt.shot_frames = _wtoi(argv[++i]);
        else if (a.size() && a[0] != L'-')
            dil::g_opt.open_arg = w32::narrow(a.c_str());
    }
    ::LocalFree(argv);
}

// A crash leaves module+offset frames in the log: enough to name the culprit with
// the map or a disassembler, with no debugger installed.
LONG WINAPI crash_filter(EXCEPTION_POINTERS* ep)
{
    LOGE("crash: exception 0x%08lX at %p", ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2)
        LOGE("  %s address 0x%llx", ep->ExceptionRecord->ExceptionInformation[0] ? "write to" : "read of",
             (unsigned long long)ep->ExceptionRecord->ExceptionInformation[1]);
    void* frames[32];
    const USHORT n = ::RtlCaptureStackBackTrace(0, 32, frames, nullptr);
    for (USHORT i = 0; i < n; ++i)
    {
        HMODULE m = nullptr;
        wchar_t path[MAX_PATH] = L"?";
        if (::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                 (LPCWSTR)frames[i], &m))
            ::GetModuleFileNameW(m, path, MAX_PATH);
        LOGE("  #%u %s + 0x%llx", (unsigned)i, w32::narrow(path).c_str(),
             (unsigned long long)((char*)frames[i] - (char*)m));
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show)
{
    dil::start_mark("wWinMain");
    ::SetUnhandledExceptionFilter(&crash_filter);
    parse_command_line();
#if defined(DIL_DEBUG_BUILD)
    dil::debug_wait::hold();   // --dil-wait-debugger
#endif

    if (dil::g_opt.console)
    {
        if (::AttachConsole(ATTACH_PARENT_PROCESS) || ::AllocConsole())
        {
            FILE* f = nullptr;
            freopen_s(&f, "CONOUT$", "w", stdout);
            freopen_s(&f, "CONOUT$", "w", stderr);
        }
    }
#if defined(DIL_GLYPH_SMOOTHING)
    // dil_app(... GLYPH_SMOOTHING UNHINTED|GASP) (dil_windows_optin.cmake): which
    // faces DirectWrite smooths both ways, before any glyph is drawn.
    dil::font::set_smoothing(DIL_GLYPH_SMOOTHING == 2 ? dil::font::Smoothing::Gasp
                                                      : dil::font::Smoothing::Unhinted);
#endif
    return dil::AppHost::enter(inst, show);
}
