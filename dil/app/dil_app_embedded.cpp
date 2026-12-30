// DIL as a framework: the host of a device with a panel and no window system.
// See dil_app.h and dil/embedded/dil_embedded.h.
//
// One loop for every such device: it asks the board what happened, builds a
// frame when one is due (dil_host_loop.h's FrameSchedule: drawn on demand, and
// asleep otherwise), finds what changed on the screen from the draw list
// itself (DamageTracker), and has the software renderer draw only that --
// into the board's framebuffer, or, where there is none, a band at a time into
// a buffer of a few rows that goes straight out to the panel.
//
// Built into the app, like every host: the frame needs the controls' Theme,
// which is generated into the app's own namespace.

#include "dil/app/dil_app.h"

#include "dil/embedded/dil_embedded.h"
#include "dil/platform/dil_platform.h"
#include "dil/render/dil_draw.h"
#include "dil/render/dil_font.h"
#include "dil/render/dil_gpu.h"
#include "dil/render/dil_path.h"
#include "dil/render/dil_soft.h"
#include "dil/runtime/dil_host_loop.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_screen.h"
#include "dil/support/dil_desktop.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <string>
#include <vector>

// Theme, for the colour behind everything: generated into the app's namespace.
#include "theme.dil.h"
namespace app_ui = DIL_UI_NS;

// The app's faces (dil_embedded.cmake writes it): calls embedded::add_font() for each.
void dil_embedded_register_fonts();

#define LOGI(...) ::dil::log_info("dil", __VA_ARGS__)
#define LOGE(...) ::dil::log_error("dil", __VA_ARGS__)

namespace dil {

namespace {

struct BoardFont
{
    const char*          name;
    int                  weight;
    const unsigned char* data;
    size_t               size;
};

// No constructor to run before main(): a firmware's start-up code may run none.
constexpr int kMaxFonts = 8;
BoardFont   g_fonts[kMaxFonts];
int           g_font_count = 0;

const unsigned char* g_baked      = nullptr;
size_t               g_baked_size = 0;
bool                 g_baked_off  = false;

std::atomic<bool> g_woken{ false };

} // namespace

// The loop's state (dil_app.h names it a friend).
struct AppLoop : host::FrameSchedule
{
    embedded::Board   board;
    embedded::Display display;
    Application*      owner = nullptr;
    DamageTracker     damage;
    double            last  = 0.0;
    bool              quit  = false;
    int               exit_code = 0;
    bool              logged_first = false;
    // The mouse: where it is, and whether a button holds it.
    bool              mouse_held  = false;
    bool              mouse_hover = false;
    // The band buffer, for a display with no framebuffer.
    std::vector<uint8_t> band;
    // The mouse's arrow, which nothing else draws where there is no window
    // system: where it is, whether a mouse has been heard from at all, and
    // where it was drawn in the last two frames (a display that flips two
    // buffers shows the one before last, with the arrow where it was then).
    Vec2     cursor{};
    bool     cursor_on = false;
    ClipRect cursor_was[2];
    DrawList cursor_list;

    Component& screen() { return *owner->screen_; }

    // A panel mounted turned (Display::rotation): the size the app is laid out
    // in, and a point of the panel as the app sees it.
    int  turn() const { return display.pixels ? ((display.rotation % 360) + 360) % 360 / 90 : 0; }
    int  lw() const { return (turn() & 1) ? display.height : display.width; }
    int  lh() const { return (turn() & 1) ? display.width : display.height; }
    void to_app(float& x, float& y) const
    {
        const float px = x, py = y, W = (float)display.width, H = (float)display.height;
        switch (turn())
        {
        case 1: x = py;     y = W - px; break;
        case 2: x = W - px; y = H - py; break;
        case 3: x = H - py; y = px;     break;
        default: break;
        }
    }
    void copy_turned(int x, int y, int w, int h, uint8_t* app, bool to_panel);

    void take_events(double now);
    void draw_frame();
    void show(const DrawList& dl, uint32_t bg);
};

namespace {

AppLoop* g_loop = nullptr;

void wake_loop()
{
    g_woken.store(true, std::memory_order_release);
    if (g_loop && g_loop->board.wake)
        g_loop->board.wake();
}

} // namespace

void AppLoop::take_events(double now)
{
    embedded::Event e;
    while (board.poll && board.poll(e))
    {
        dirty = true;
        if (e.kind == embedded::Event::Down || e.kind == embedded::Event::Move || e.kind == embedded::Event::Up ||
            e.kind == embedded::Event::Wheel)
            to_app(e.x, e.y);
        switch (e.kind)
        {
        case embedded::Event::Down:
            if (e.mouse)
            {
                mouse_held  = true;
                mouse_hover = false;
            }
            input::press(e.id, e.x, e.y, now, e.mouse ? PointerDevice::Mouse : PointerDevice::Touch, e.button);
            break;
        case embedded::Event::Move:
            if (e.mouse)
            {
                cursor    = Vec2(e.x, e.y);
                cursor_on = true;
            }
            if (e.mouse && !mouse_held)
            {
                input::hover(e.x, e.y, now);
                mouse_hover = true;
            }
            else
                input::move(e.id, e.x, e.y, now, e.mouse ? PointerDevice::Mouse : PointerDevice::Touch);
            break;
        case embedded::Event::Up:
            if (e.mouse)
                mouse_held = false;
            input::release(e.id, e.x, e.y, now, e.mouse ? PointerDevice::Mouse : PointerDevice::Touch,
                           e.button);
            break;
        case embedded::Event::Wheel:
            input::wheel(e.x, e.y, 0.0f, e.wheel, now);
            break;
        case embedded::Event::KeyDown:
        case embedded::Event::KeyUp:
            input::key(e.kind == embedded::Event::KeyDown, e.key, e.mods, e.text[0] ? e.text : nullptr, e.repeat, now);
            break;
        case embedded::Event::Quit:
            quit = true;
            break;
        case embedded::Event::None:
            break;
        }
    }
}

// w x h pixels of the app's picture, their top-left at (x, y) there and their
// rows w pixels apart in `app`, to where a turned panel has them -- or back
// from it.
void AppLoop::copy_turned(int x, int y, int w, int h, uint8_t* app, bool to_panel)
{
    const int    bpp = soft::bytes_per_pixel(display.format);
    const int    W = display.width, H = display.height, t = turn();
    uint8_t*     fb = (uint8_t*)display.pixels;
    const size_t stride = (size_t)display.stride;
    for (int r = 0; r < h; ++r)
    {
        const int ly = y + r;
        uint8_t*  a  = app + (size_t)r * (size_t)w * (size_t)bpp;
        for (int c = 0; c < w; ++c, a += bpp)
        {
            const int lx = x + c;
            const int px = t == 1 ? W - 1 - ly : (t == 2 ? W - 1 - lx : ly);
            const int py = t == 1 ? lx : (t == 2 ? H - 1 - ly : H - 1 - lx);
            uint8_t*  f  = fb + (size_t)py * stride + (size_t)px * (size_t)bpp;
            if (to_panel)
                memcpy(f, a, (size_t)bpp);
            else
                memcpy(a, f, (size_t)bpp);
        }
    }
}

// The frame just built, onto the panel: only what changed.
void AppLoop::show(const DrawList& dl, uint32_t bg)
{
    const int   w = lw(), h = lh();
    DrawShared& ds = draw_shared();

    bool     full = false;
    ClipRect changed = damage.frame(dl, w, h, bg, full);
    // A buffer that holds an older frame than the last is missing what
    // changed in between as well; one that holds nothing known, everything.
    if (display.pixels && display.buffer_age != 1)
    {
        bool older = false;
        changed    = damage.for_age(display.buffer_age, older);
        full       = full || older;
    }
    if (full)
        changed = ClipRect{ 0.0f, 0.0f, (float)w, (float)h };
    // The arrow is drawn over the frame, in a framebuffer: where it was has to
    // be drawn again, and where it is now is part of what changed.
    const bool arrow = cursor_on && display.pixels;
    ClipRect   arrow_at{};
    if (arrow)
    {
        arrow_at = ClipRect{ floorf(cursor.x) - 1.0f, floorf(cursor.y) - 1.0f, floorf(cursor.x) + 14.0f,
                             floorf(cursor.y) + 20.0f };
        for (const ClipRect& r : { arrow_at, cursor_was[0], cursor_was[1] })
        {
            if (r.empty())
                continue;
            if (changed.empty())
                changed = r;
            else
                changed = ClipRect{ fminf(changed.x0, r.x0), fminf(changed.y0, r.y0), fmaxf(changed.x1, r.x1),
                                    fmaxf(changed.y1, r.y1) };
        }
        cursor_was[1] = cursor_was[0];
        cursor_was[0] = arrow_at;
    }
    if (changed.empty())
    {
        damage.not_shown();
        if (board.frame_end)
            board.frame_end(0, 0, 0, 0);
        return;
    }
    int x0 = (int)floorf(changed.x0), y0 = (int)floorf(changed.y0);
    int x1 = (int)ceilf(changed.x1), y1 = (int)ceilf(changed.y1);
    x0 = x0 < 0 ? 0 : x0;
    y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > w ? w : x1;
    y1 = y1 > h ? h : y1;

    ds.partial       = true;
    ds.partial_clear = true;
    ds.damage        = ClipRect{ (float)x0, (float)y0, (float)x1, (float)y1 };
    ds.clear[0] = (float)(bg & 0xFFu) / 255.0f;
    ds.clear[1] = (float)((bg >> 8) & 0xFFu) / 255.0f;
    ds.clear[2] = (float)((bg >> 16) & 0xFFu) / 255.0f;
    ds.clear[3] = 1.0f;

    soft::Target t;
    t.format = display.format;
    const int bpp = soft::bytes_per_pixel(display.format);
    soft::frame_begin(dl, w, h);
    if (display.pixels && turn() == 0)
    {
        t.pixels = display.pixels;
        t.width  = w;
        t.height = h;
        t.stride = display.stride;
        soft::draw_band(t);
    }
    else if (display.pixels || board.flush)
    {
        // A band at a time, as wide as what changed and no wider: to the
        // board, or turned into a turned panel's framebuffer.
        const int bw   = x1 - x0;
        const int rows = display.band_rows > 0 ? display.band_rows : 16;
        if (band.size() < (size_t)bw * (size_t)rows * (size_t)bpp)
            band.resize((size_t)w * (size_t)rows * (size_t)bpp);
        t.pixels = band.data();
        t.width  = bw;
        t.stride = bw * bpp;
        t.x0     = x0;
        for (int y = y0; y < y1; y += rows)
        {
            t.y0     = y;
            t.height = y + rows > y1 ? y1 - y : rows;
            soft::draw_band(t);
            if (display.pixels)
                copy_turned(x0, y, bw, t.height, band.data(), true);
            else
                board.flush(x0, y, bw, t.height, band.data());
        }
    }
    soft::frame_end();
    ds.partial = false;
    if (arrow)
    {
        // The usual arrow, black with a white edge, as a list of its own over
        // what was just drawn.
        const float x = floorf(cursor.x), y = floorf(cursor.y);
        const Vec2  p[7] = { Vec2(x, y),                 Vec2(x, y + 16.0f),         Vec2(x + 4.0f, y + 12.5f),
                             Vec2(x + 7.0f, y + 18.5f),  Vec2(x + 9.5f, y + 17.2f),  Vec2(x + 6.5f, y + 11.5f),
                             Vec2(x + 11.5f, y + 11.5f) };
        cursor_list.begin(ClipRect{ 0.0f, 0.0f, (float)w, (float)h });
        Path outline;
        outline.move_to(p[0]);
        for (int i = 1; i < 7; ++i)
            outline.line_to(p[i]);
        outline.close();
        fill_path(cursor_list, outline, 0xFF000000u, FillRule::Winding);
        StrokeStyle edge;
        edge.width = 1.2f;
        edge.join  = Join::Miter;
        stroke_path(cursor_list, outline, 0xFFFFFFFFu, edge);
        soft::Target ct;
        ct.format = display.format;
        if (turn() == 0)
        {
            ct.pixels = display.pixels;
            ct.width  = w;
            ct.height = h;
            ct.stride = display.stride;
            soft::draw(cursor_list, w, h, ct);
        }
        else
        {
            // On a turned panel: the few pixels under the arrow turned back
            // out of the framebuffer, the arrow drawn over them, and in again.
            int ax0 = (int)arrow_at.x0, ay0 = (int)arrow_at.y0, ax1 = (int)arrow_at.x1, ay1 = (int)arrow_at.y1;
            ax0 = ax0 < 0 ? 0 : ax0;
            ay0 = ay0 < 0 ? 0 : ay0;
            ax1 = ax1 > w ? w : ax1;
            ay1 = ay1 > h ? h : ay1;
            if (ax1 > ax0 && ay1 > ay0)
            {
                std::vector<uint8_t> under((size_t)(ax1 - ax0) * (size_t)(ay1 - ay0) * (size_t)bpp);
                copy_turned(ax0, ay0, ax1 - ax0, ay1 - ay0, under.data(), false);
                ct.pixels = under.data();
                ct.width  = ax1 - ax0;
                ct.height = ay1 - ay0;
                ct.stride = (ax1 - ax0) * bpp;
                ct.x0     = ax0;
                ct.y0     = ay0;
                soft::frame_begin(cursor_list, w, h);
                soft::draw_band(ct);
                soft::frame_end();
                copy_turned(ax0, ay0, ax1 - ax0, ay1 - ay0, under.data(), true);
            }
        }
    }
    if (board.frame_end)
    {
        // (what changed, as the panel has it)
        int       fx = x0, fy = y0, fw = x1 - x0, fh = y1 - y0;
        const int W = display.width, H = display.height;
        switch (turn())
        {
        case 1: fx = W - y1; fy = x0; fw = y1 - y0; fh = x1 - x0; break;
        case 2: fx = W - x1; fy = H - y1; break;
        case 3: fx = y0; fy = H - x1; fw = y1 - y0; fh = x1 - x0; break;
        default: break;
        }
        board.frame_end(fx, fy, fw, fh);
    }
}

void AppLoop::draw_frame()
{
    const bool woken = dirty;
    dirty            = false;

    if (board.frame_begin && !board.frame_begin(display))
    {
        // Nowhere to draw now: the tasks still run, and whatever next asks
        // for a frame finds out whether there is.
        const double now = board.now();
        dil::set_frame_time(0.0f, now);
        take_idle(host::run_tasks_only(now), now, 1.0 / 30.0);
        return;
    }

    const double now = board.now();
    float        dt  = last > 0.0 ? (float)(now - last) : 1.0f / 60.0f;
    dt               = dt < 0.0f ? 0.0f : (dt > 0.1f ? 0.1f : dt);
    last             = now;
    owner->dt_       = dt;
    owner->now_      = now;
    ++owner->frames_;

    dil::set_frame_time(dt, now);
    dil::run_frame_tasks();
    if (owner->per_frame_)
        owner->per_frame_(*owner, owner->per_frame_ctx_);

    const int w = lw(), h = lh();
    desktop::set_density(display.dpi);
    desktop::set_screen(Rect{ 0.0f, 0.0f, (float)w, (float)h });
    dil::set_display(Rect{ 0.0f, 0.0f, (float)w, (float)h });
    desktop::push_screen();

    Frame f = dil::begin_fullscreen(desktop::scale(), desktop::safe_area());
    screen().build(f.ctx);
    dil::end(f);
    take(dil::take_frame_wants(), w, h);
    (void)woken;

    const uint32_t bg = app_ui::Theme::window().u32();   // 0xAABBGGRR
    show(dil::draw_list(), bg);

    if (!logged_first)
    {
        logged_first = true;
        LOGI("first frame: %d x %d at %d dpi, %s, %.0f ms after start", w, h, display.dpi,
             display.pixels ? "a framebuffer" : "in bands", board.now() * 1000.0 - owner->started_ms_);
    }
}

//-----------------------------------------------------------------------------
// Application
//-----------------------------------------------------------------------------

Application::~Application() {}

float Application::scale() const { return desktop::scale(); }

Rect Application::safe_area() const { return desktop::safe_area(); }

void Application::request_frame() { wake_loop(); }

void Application::quit()
{
    if (g_loop)
        g_loop->quit = true;
    wake_loop();
}

int Application::run_(Factory create, FrameFn per_frame, void* per_frame_ctx)
{
    AppLoop& loop  = *g_loop;
    loop_          = &loop;
    per_frame_     = per_frame;
    per_frame_ctx_ = per_frame_ctx;

    // Built now: its `persist property`s are read back as it is, and the
    // settings store is open by here. Never destroyed.
    screen_    = create();
    loop.dirty = true;

    for (;;)
    {
        double now = loop.board.now();
        loop.take_events(now);
        if (g_woken.exchange(false, std::memory_order_acq_rel))
            loop.dirty = true;
        loop.asked_between_frames(now);
        if (loop.quit)
            break;
        // No sooner than the panel can show another: with no vsync to wait
        // on, an animation would otherwise be built as fast as the CPU goes.
        const double period  = 1.0 / (double)(loop.display.refresh_hz > 0 ? loop.display.refresh_hz : 60);
        const double earliest = loop.last + period;
        if (loop.due(now) && now >= earliest)
        {
            loop.draw_frame();
            continue;
        }
        double s = loop.due(now) ? earliest - now : loop.sleep_seconds(now);
        // With no way to be woken, a look every 20th of a second: a worker's
        // result is then that late at most.
        if (!loop.board.wake && (s < 0.0 || s > 0.05))
            s = 0.05;
        if (loop.board.wait)
            loop.board.wait(s);
    }

    screen_->dil_quit_(desktop::scale());
    loop_ = nullptr;
    return loop.exit_code;
}

// The host's entry (dil_app.h names it a friend, to make the Application).
struct AppHost
{
    static int enter(const embedded::Board& board)
    {
        static AppLoop loop;
        g_loop     = &loop;
        loop.board = board;
        if (!board.begin || !board.now)
        {
            LOGE("the board has no begin() or no now()");
            return 1;
        }
        const double t0 = board.now() * 1000.0;
        if (!board.begin(loop.display) || loop.display.width <= 0 || loop.display.height <= 0)
        {
            LOGE("the board has no display");
            return 1;
        }
        if (!loop.display.pixels && !board.flush)
        {
            LOGE("the board has neither a framebuffer nor a flush()");
            return 1;
        }

#ifdef DIL_EMBEDDED_APP_ID
        platform::set_app_id(DIL_EMBEDDED_APP_ID);
#endif
        desktop::install_platform_hooks();
        desktop::set_density(loop.display.dpi);
        desktop::set_zoom(1.0f);
        desktop::set_insets(0, 0, 0, 0);
#ifndef DIL_EMBEDDED_NO_SETTINGS
        // Where `persist property` keeps its values. A device with no file
        // system defines DIL_EMBEDDED_NO_SETTINGS and keeps them for the run.
        {
            const std::string files = platform::files_dir();
            if (!files.empty())
                desktop::open_settings(files + "/dil.settings");
        }
#endif

        gpu::init();
        soft::set_layer_budget(loop.display.layer_budget);

        // The app's own faces: the first regular one is the default.
        dil_embedded_register_fonts();
        font::Face* regular = nullptr;
#ifdef DIL_FONT_BAKED
        // No font files in this build: the faces are the baked file's own.
        if (!g_baked || !font::adopt_baked(g_baked, g_baked_size))
            LOGE("no baked glyphs: text draws as nothing (dil_embedded_app()'s GLYPHS)");
        for (int i = 0;; ++i)
        {
            int               weight = font::WeightNormal;
            font::Face* const f      = font::baked_face(i, &weight);
            if (!f)
                break;
            font::register_face("sans-serif", weight, false, f);
            if (weight == font::WeightNormal && !regular)
                regular = f;
        }
#else
        for (int i = 0; i < g_font_count; ++i)
        {
            const BoardFont& b = g_fonts[i];
            font::Face*        f = font::load_named(b.name, b.data, b.size, false);
            if (!f)
            {
                LOGE("font %s could not be read", b.name);
                continue;
            }
            font::register_face("sans-serif", b.weight, false, f);
            if (b.weight == font::WeightNormal && !regular)
                regular = f;
        }
#endif
        if (regular)
        {
            font::set_default_family("sans-serif");
            font::set_default(regular, 16.0f * desktop::scale());
        }
        else
            LOGE("no font: text draws as nothing (dil_embedded_app()'s FONTS)");
        // Glyphs made ahead of time, drawn from where the program carries them.
#ifndef DIL_FONT_BAKED
        if (g_baked && !g_baked_off)
            font::adopt_baked(g_baked, g_baked_size);
#endif

        dil::set_wake_hook(&wake_loop);
        desktop::set_lifecycle(app::State::Active);

        Application app;
        app.started_ms_ = t0;
        loop.owner      = &app;
        const int code  = dil_main(app);

        desktop::set_lifecycle(app::State::Suspended);
        if (board.end)
            board.end();
        return code;
    }
};

namespace embedded {

void add_font(const char* name, int weight, const unsigned char* data, size_t size)
{
    if (g_font_count < kMaxFonts && name && data && size)
        g_fonts[g_font_count++] = BoardFont{ name, weight, data, size };
}

void add_glyphs(const unsigned char* data, size_t size)
{
    g_baked      = data;
    g_baked_size = size;
}

void ignore_glyphs()
{
    g_baked_off = true;
}

int run(const Board& board, int, char**)
{
    return AppHost::enter(board);
}

} // namespace embedded
} // namespace dil
