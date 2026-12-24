// DIL - what every host's frame loop does the same way.
//
// A host is a loop that sleeps until a frame is due, builds it, finds what it
// changed and shows that. How it sleeps and how it shows are the platform's --
// ALooper and EGL, a message wait and a swap chain -- and the rest was the
// same code written once per host: when a frame is due and how long the loop
// may sleep, what a frame's damage is and what a buffer of some age needs
// drawn, the once-a-second frame log, and the debug switches. It is here once,
// so a fix made for one host is made for all of them, and the same log lines
// and the same switch names mean the same thing on a phone and on a desktop.
//
//   FrameSchedule   dirty / next / at / hold: is a frame due, how long to sleep
//   FrameDamage     what the frame changed, what the target needs, DrawShared
//   FrameLog        the "dilframe" lines
//   Switches        the debug switches, by one name each
//
// Header-only and free of platform code: each host feeds it what it has. The
// Android and Windows hosts use all of it; pacing itself (FramePacer,
// FrameDivisor) is dil_pacing.h.
#pragma once

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "dil/render/dil_draw.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_pacing.h"

namespace dil {
namespace host {

//-----------------------------------------------------------------------------
// When a frame is due
//-----------------------------------------------------------------------------

// Render on demand. A frame is drawn when something marked the screen dirty --
// input, a lifecycle or configuration change, a new window, work finished on
// another thread -- or when the last frame asked for one: `next` as soon as
// the display can show it, or by frame time `at` (dil::kNever for no time at
// all). Otherwise the loop sleeps and nothing runs.
struct FrameSchedule
{
    bool   dirty = true;
    bool   next  = false;
    double at    = dil::kNever;

    // A frame that changed nothing on screen is not shown, and showing it is
    // what held the loop to the display: an animation nobody can see (a
    // spinner on a page out of view) then rebuilt the screen back to back, a
    // whole core. So a skipped frame that wants the next holds it -- until
    // this time, or until the display's next beat where the host hears them
    // (`beat`: a count the host moves on at each vsync it is told of; left
    // alone, only the time counts).
    double   hold_until = 0.0;
    uint32_t beat       = 0;
    uint32_t hold_beat  = 0;

    // Only fast animations asked for the next frame (dil.h, "Fast frames"),
    // and the size the last full frame was built for.
    bool fast_next = false;
    int  fast_w = 0, fast_h = 0;

    bool held(double now) const { return hold_until > 0.0 && beat == hold_beat && now < hold_until; }
    bool timed(double now) const { return at < dil::kNever && now >= at; }
    bool due(double now) const { return dirty || (next && !held(now)) || timed(now); }

    void hold(double until)
    {
        hold_until = until;
        hold_beat  = beat;
    }
    void release() { hold_until = 0.0; }

    // How long the loop may sleep, exactly, in seconds: 0 for not at all,
    // negative for no limit.
    double sleep_seconds(double now) const
    {
        if (dirty)
            return 0.0;
        // Held after a skipped frame: until the hold runs out, never past `at`.
        const double until = next ? (held(now) ? hold_until : 0.0) : at;
        if (next && until <= 0.0)
            return 0.0;
        if (until >= dil::kNever)
            return -1.0;
        const double s = (until < at ? until : at) - now;
        return s > 0.0 ? s : 0.0;
    }

    // The same in whole milliseconds, rounded up; -1 for no limit.
    int sleep_ms(double now) const
    {
        const double s = sleep_seconds(now);
        return s < 0.0 ? -1 : ms_until(now + s, now);
    }

    // From `now` to the time `until`, in whole milliseconds rounded up: 0 for a
    // time that has come, an hour at most.
    static int ms_until(double until, double now)
    {
        const double ms = (until - now) * 1000.0;
        return ms <= 0.0 ? 0 : ms > 3600000.0 ? 3600000 : (int)ceil(ms);
    }

    // Whether this frame may be a fast one: only fast animations asked for
    // it, nothing woke the loop or came due, and the target is the size the
    // list was built for. (`blocked`: whatever else of the host's rules it out
    // -- a per-frame callback, a scripted check.)
    bool may_fast(bool woken, bool due_now, int w, int h, bool blocked) const
    {
        return fast_next && !woken && !due_now && !blocked && w == fast_w && h == fast_h;
    }

    // What a full frame asked of the next (dil::take_frame_wants()), built
    // for a target of w x h.
    void take(const dil::FrameWants& wants, int w, int h)
    {
        next      = wants.next;
        at        = wants.at;
        fast_next = wants.fast_only;
        fast_w    = w;
        fast_h    = h;
    }

    // What a fast frame's animations asked: `at` stays the last full frame's,
    // unless something sooner was asked.
    void take_fast(const dil::FrameWants& wants)
    {
        next      = wants.next;
        fast_next = wants.fast_only;
        if (wants.at < at)
            at = wants.at;
    }

    // What the frame tasks asked for with nothing to draw into (a window
    // minimised, an activity off screen): "the next frame" is looked at again
    // `period` later, not at once -- returning with `next` set had the loop
    // spin a core for as long as the window was down.
    void take_idle(const dil::FrameWants& wants, double now, double period)
    {
        dirty      = false;
        next       = false;
        fast_next  = false;
        hold_until = 0.0;
        at         = wants.at;
        if (wants.next && now + period < at)
            at = now + period;
    }

    // Nothing to draw into and nothing run either: asked again by whatever
    // gives the target a size. (A past `at` left standing had the loop come
    // straight back, a wake a vsync for as long as it lasted.)
    void drop()
    {
        dirty      = false;
        next       = false;
        fast_next  = false;
        hold_until = 0.0;
        at         = dil::kNever;
    }

    // What was asked for between frames -- by code run from a message, a
    // command or a callback rather than from a frame: a frame as soon as may
    // be, or a time (dil::want_frame_in() counted from the last frame's time
    // there, so the wait that was meant is `asked - frame_time()`, from now).
    // Without it nothing drew what such code changed until something else
    // woke the loop.
    void asked_between_frames(double now)
    {
        if (dil::next_frame_wanted())
            next = true;
        if (const double asked = dil::take_frame_wanted_at(); asked < dil::kNever)
        {
            const double wait = asked - dil::frame_time();
            const double due_ = now + (wait > 0.0 ? wait : 0.0);
            if (due_ < at)
                at = due_;
        }
    }
};

// A present that failed, or showed nothing, for a reason the next frame may
// not mend: how long the next try waits, in seconds. The first is at once (a
// device made again is drawn with straight away), the next few a tenth of a
// second apart, and from then on a second -- never back to back, which spent
// a core for as long as it went on, and never given up on, since the window
// is still there to be drawn.
struct PresentRetry
{
    int fails = 0;

    void   shown() { fails = 0; }
    double failed()
    {
        ++fails;
        return fails <= 1 ? 0.0 : fails <= 4 ? 0.1 : 1.0;
    }
};

//-----------------------------------------------------------------------------
// What a frame changed (P14)
//-----------------------------------------------------------------------------

// One frame's damage, in the order every host asks for it:
//
//   begin()      what changed since the frame shown last. unchanged(): the
//                screen already shows this frame -- skipped(), and the host
//                neither draws nor shows it;
//   age()        what the target about to be drawn into is missing, from how
//                many frames ago it was last drawn (EGL's buffer age, a swap
//                chain's rotation; 0 for unknown): `need`, or `all`;
//   draw_begin() / draw_end() around the backend's render(): only `need` is
//                drawn when the target kept the rest;
//   dirty()      what to tell the compositor changed, null for all of it.
struct FrameDamage
{
    dil::ClipRect changed;
    dil::ClipRect need;
    bool          all = false;

    void begin(dil::DamageTracker& tracker, bool fast, const dil::DrawList& dl, int w, int h, uint32_t key)
    {
        all = false;
        // A fast frame knows what it changed; a full one hashes the list to find it.
        changed = fast ? tracker.known(dil::fast_frame_damage(), all) : tracker.frame(dl, w, h, key, all);
        need    = changed;
    }

    bool unchanged() const { return !all && changed.empty(); }

    // The frame worked out is not drawn or shown: it leaves the history.
    void skipped(dil::DamageTracker& tracker) const { tracker.not_shown(); }

    void age(const dil::DamageTracker& tracker, int buffer_age) { need = tracker.for_age(buffer_age, all); }

    // The share of a w x h target that is drawn, 0..1.
    double share(int w, int h) const
    {
        if (all || w <= 0 || h <= 0)
            return 1.0;
        return (double)((need.x1 - need.x0) * (need.y1 - need.y0)) / ((double)w * (double)h);
    }

    // `clear`: the colour the backend clears the damage to first (straight
    // RGBA, 0..1), or null when the host has cleared it itself.
    void draw_begin(const float* clear) const
    {
        dil::DrawShared& s = dil::draw_shared();
        s.partial       = !all;
        s.damage        = need;
        s.partial_clear = clear != nullptr;
        if (clear)
            for (int i = 0; i < 4; ++i)
                s.clear[i] = clear[i];
    }
    void draw_end() const
    {
        dil::DrawShared& s = dil::draw_shared();
        s.partial       = false;
        s.partial_clear = true;
    }

    const dil::ClipRect* dirty() const { return all ? nullptr : &changed; }
};

//-----------------------------------------------------------------------------
// The frame log
//-----------------------------------------------------------------------------

// Once a second in which frames were made, under "dilframe", what they did --
// the same lines from every host, so one script reads a phone's log and a
// desktop's:
//
//   caches:   the paint caches' counters over the second
//   marks:    relayout() calls and content revisions
//   built N (ms: post msg due asked) | fast N refused N | shown N (ms)
//             skipped N | paint fast damage draw ms
//       `built` is every screen built, with its time, and why: a posted task
//       woke the loop, a message or an input event did, a time came due, the
//       frame before asked. `fast` the fast frames drawn and `refused` those
//       tried and refused; `shown` the frames put on screen and `skipped`
//       those that changed nothing.
//   frames N slow N build avg max gpu max swap max cpu max | partial N
//             skipped N drawn P% of the screen | fast N | built N (ms) woke N
//             due N asked N refused N
//       the frames shown: `slow` those over 12 ms before the swap, the worst
//       build, submit and swap, how many were drawn only where they changed
//       and how much of the screen that was.
//   pace:     the divisor, and how far the frames' dts moved the animations
//   steps per build, phases per build
//
// Off (the `frames` switch), nothing is counted and no clock is read for it.
struct FrameLog
{
    enum Why { Post, Msg, Due, Asked };

    bool on    = false;
    // The `force` switch: every frame built, so a build's cost can be split
    // with nothing touched. 1 = as it is (caches kept, an unchanged frame not
    // drawn), 2 = and drawn whole, 3 = and every layout and recording thrown
    // away first (a build from scratch).
    int  force = 0;
    // Called with the lines of a second, for what only one host knows (the
    // Windows host's names of what asked for the next frame).
    void (*more)() = nullptr;

    void built(double ms, Why why)
    {
        const double paint = dil::paint_ms_take();   // (taken either way: it adds up until it is)
        if (!on)
            return;
        ++n_built;
        build_ms += ms;
        build_max = ms > build_max ? ms : build_max;
        ++why_[why];
        paint_ms += paint;
    }
    void fast_frame(double ms, bool taken)
    {
        if (!on)
            return;
        fast_ms += ms;
        ++(taken ? n_fast : n_refused);
    }
    void damage(double ms)
    {
        if (on)
            damage_ms += ms;
    }
    void skipped()
    {
        if (on)
            ++n_skipped;
    }
    // A frame shown: its build (0 for a fast one), its submit and its swap
    // or present, in ms; whether only its damage was drawn, and how much of
    // the screen that was.
    void shown(double build, double gpu, double present, bool partial, double share)
    {
        if (!on)
            return;
        ++n_shown;
        gpu_ms  += gpu;
        draw_ms += gpu + present;
        gpu_max  = gpu > gpu_max ? gpu : gpu_max;
        swap_max = present > swap_max ? present : swap_max;
        shown_build += build;
        shown_build_max = build > shown_build_max ? build : shown_build_max;
        const double cpu = build + gpu;
        cpu_max = cpu > cpu_max ? cpu : cpu_max;
        if (cpu > 12.0)
            ++n_slow;
        if (partial)
            ++n_partial;
        area += share;
    }
    void paced(int divisor, double dt_ms_)
    {
        if (!on)
            return;
        divisor_ = divisor;
        dt_ms += dt_ms_;
    }

    // Once a frame, at its end. `steps`: the table of the window whose frame
    // this is (dil::phase_steps_use).
    void tick(double now_ms, dil::PhaseSteps* steps)
    {
        if (!on)
        {
            window = 0.0;
            return;
        }
        if (window == 0.0)
            window = now_ms;
        if (now_ms - window < 1000.0)
            return;
        const bool any = n_built || n_fast || n_shown || n_skipped;
        const dil::PaintCacheCounters pc = dil::paint_cache_counters();
        if (any)
        {
            dil::log_info("dilframe",
                          "caches: replayed %llu recorded %llu culled %llu (again: stamp %llu context %llu watch %llu)",
                          pc.replayed - seen.replayed, pc.recorded - seen.recorded, pc.culled - seen.culled,
                          pc.miss_stamp - seen.miss_stamp, pc.miss_context - seen.miss_context,
                          pc.miss_watch - seen.miss_watch);
            dil::log_info("dilframe", "marks: relayout %llu, content revisions %u",
                          dil::relayout_count() - seen_relayouts, dil::content_revision() - seen_content);
        }
        seen           = pc;
        seen_relayouts = dil::relayout_count();
        seen_content   = dil::content_revision();
        if (more)
            more();
        if (any)
        {
            dil::log_info("dilframe",
                          "built %d (%.1f ms: post %d msg %d due %d asked %d) | fast %d refused %d | "
                          "shown %d (%.1f ms) skipped %d | paint %.1f fast %.1f damage %.1f draw %.1f ms",
                          n_built, build_ms, why_[Post], why_[Msg], why_[Due], why_[Asked], n_fast, n_refused, n_shown,
                          draw_ms, n_skipped, paint_ms, fast_ms, damage_ms, gpu_ms);
            dil::log_info("dilframe",
                          "frames %d slow %d build avg %.2f max %.2f gpu max %.2f swap max %.2f cpu max %.2f"
                          " | partial %d skipped %d drawn %.0f%% of the screen | fast %d | built %d (%.1f ms)"
                          " woke %d due %d asked %d refused %d",
                          n_shown, n_slow, shown_build / (n_shown > 0 ? n_shown : 1), shown_build_max, gpu_max,
                          swap_max, cpu_max, n_partial, n_skipped, n_shown > 0 ? 100.0 * area / n_shown : 0.0, n_fast,
                          n_built, build_ms, why_[Post] + why_[Msg], why_[Due], why_[Asked], n_refused);
            // (A line of its own: what reads the ones above goes on reading them.)
            dil::log_info("dilframe", "pace: every %d refresh(es), animations moved %.0f ms in %.0f ms", divisor_,
                          dt_ms, now_ms - window);
        }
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
        if (n_built)
            dil::log_info("dilframe",
                          "phases per build: build %.3f = input %.3f layout %.3f paint %.3f end %.3f other %.3f ms | "
                          "damage %.3f draw %.3f ms per shown | verts %llu cmds %llu per end",
                          build_ms / n_built, ph.input_ms / n_built, ph.layout_ms / n_built, paint_ms / n_built,
                          ph.end_ms / n_built,
                          (build_ms - ph.input_ms - ph.layout_ms - paint_ms - ph.end_ms) / n_built,
                          damage_ms / (n_built + n_fast), n_shown ? gpu_ms / n_shown : 0.0,
                          ph.ends ? ph.verts / ph.ends : 0ull, ph.ends ? ph.cmds / ph.ends : 0ull);
        // The second's counts from nothing; the switches and what was seen stay.
        n_built = n_fast = n_refused = n_shown = n_skipped = n_slow = n_partial = 0;
        why_[0] = why_[1] = why_[2] = why_[3] = 0;
        build_ms = build_max = draw_ms = paint_ms = damage_ms = gpu_ms = fast_ms = 0.0;
        gpu_max = swap_max = cpu_max = shown_build = shown_build_max = area = dt_ms = 0.0;
        window = now_ms;
    }

private:
    double window = 0.0;   // when this second began, ms
    int    n_built = 0, n_fast = 0, n_refused = 0, n_shown = 0, n_skipped = 0, n_slow = 0, n_partial = 0;
    int    why_[4] = {};
    int    divisor_ = 1;
    double dt_ms    = 0.0;
    double build_ms = 0.0, build_max = 0.0, draw_ms = 0.0;
    double paint_ms = 0.0, damage_ms = 0.0, gpu_ms = 0.0, fast_ms = 0.0;
    double gpu_max = 0.0, swap_max = 0.0, cpu_max = 0.0;
    double shown_build = 0.0, shown_build_max = 0.0;
    double area = 0.0;     // the share of the screen drawn, summed
    dil::PaintCacheCounters seen{};   // the counters at the last line
    unsigned long long      seen_relayouts = 0;
    unsigned                seen_content   = 0;
};

// One line a frame, under the host's own tag, while the `pace` switch is on:
// how long after the one before it began, its dt, whether the loop waited for
// the display first, what became of it (shown, fast, skipped) and how long
// its swap or present took.
struct PaceTrace
{
    bool   on   = false;
    double prev = 0.0;

    void frame(const char* tag, double start, float dt, bool waited, const char* what, double present_ms, bool next,
               bool held)
    {
        if (!on)
            return;
        dil::log_info(tag, "pace +%6.2f ms dt %6.2f %s %-7s present %5.2f ms%s%s", (start - prev) * 1000.0,
                      (double)dt * 1000.0, waited ? "waited" : "nowait", what, present_ms, next ? " next" : "",
                      held ? " held" : "");
        prev = start;
    }
};

//-----------------------------------------------------------------------------
// The debug switches
//-----------------------------------------------------------------------------

// What a device check or a measurement turns on and off, by one name each on
// every host. A host hands read() its way of asking for a value by name -- a
// system property `debug.dil.<name>` on Android (`adb shell setprop`, read
// while the app runs), an environment variable `DIL_<NAME>` on a desktop
// (read as the app starts) -- and gets the same thing done:
//
//   frames 1        the frame log, a few lines a second under "dilframe"
//   force 1|2|3     every frame built; 2 and drawn whole; 3 and every layout
//                   and recording thrown away first (FrameLog::force)
//   pace 1          a line a frame: how it was paced (PaceTrace)
//   partial 0       whole frames instead of only what changed (P14)
//   fast 0          every frame built, even a spinner's ("Fast frames")
//   divisor 0       a frame for every refresh whatever the frames cost
//                   (dil::FrameDivisor)
//   cache 0         every subtree painted every frame, none from a recording
//   dyncache 0      only the subtrees dilc proved static kept
//   layout 0        the whole tree laid out on every pass
//   flick 1         every Flickable's motion, to the host's `flick` sink
//   theme dark|light   Theme.dark from outside (`theme_changed`, for the host)
//   mem <anything>  a line of what DIL holds (`mem_changed`, for the host)
//
// A value is acted on when it changes, so read() may be called every frame.
struct Switches
{
    // Fills `out` (kValue bytes) with the switch's value, "" when it is not set.
    typedef void (*Get)(const char* name, char* out);
    static constexpr int kValue = 92;

    bool frames  = false;
    int  frames_level = 0;   // its number: 2 and 3 are the Windows host's probes
    int  force   = 0;
    bool pace    = false;
    bool partial = true;
    bool divisor = true;
    // Set by read() when the value moved; the host acts and clears them.
    bool theme_changed = false, mem_changed = false;
    char theme[kValue] = {};
    void (*flick)(const char* line) = nullptr;   // where `flick 1` sends its lines

    void read(Get get)
    {
        char v[kValue];
        if (moved(get, kFrames, "frames", v))
        {
            frames_level = atoi(v);
            frames       = v[0] != 0 && v[0] != '0';
        }
        if (moved(get, kForce, "force", v))
            force = atoi(v);
        if (moved(get, kPace, "pace", v))
            pace = v[0] != 0 && v[0] != '0';
        if (moved(get, kPartial, "partial", v))
            partial = v[0] != '0';
        if (moved(get, kDivisor, "divisor", v))
            divisor = v[0] != '0';
        if (moved(get, kFast, "fast", v) && v[0])
            dil::set_fast_frames(v[0] != '0');
        if (moved(get, kCache, "cache", v) && v[0])
            dil::set_paint_caching(v[0] != '0');
        if (moved(get, kDyncache, "dyncache", v) && v[0])
            dil::set_dynamic_paint_caching(v[0] != '0');
        if (moved(get, kLayout, "layout", v) && v[0])
            dil::set_incremental_layout(v[0] != '0');
        if (moved(get, kFlick, "flick", v))
            dil::set_flick_trace(v[0] && v[0] != '0' ? flick : nullptr);
        if (moved(get, kTheme, "theme", v) && (strcmp(v, "dark") == 0 || strcmp(v, "light") == 0))
        {
            memcpy(theme, v, sizeof theme);
            theme_changed = true;
        }
        if (moved(get, kMem, "mem", v) && v[0])
            mem_changed = true;
    }

private:
    enum { kFrames, kForce, kPace, kPartial, kDivisor, kFast, kCache, kDyncache, kLayout, kFlick, kTheme, kMem, kCount };
    char last_[kCount][kValue] = {};

    bool moved(Get get, int i, const char* name, char* v)
    {
        memset(v, 0, kValue);
        get(name, v);
        v[kValue - 1] = 0;
        if (strcmp(v, last_[i]) == 0)
            return false;
        memcpy(last_[i], v, kValue);
        return true;
    }
};

// The `mem` switch's line, under "dilmem": what DIL itself holds on the CPU
// side, besides what the system's own tools see from outside (GPU memory, the
// whole heap). `malloc_in_use`: the heap's bytes in use where the host can
// say, negative where it cannot.
inline int count_items(const dil::Item& it)
{
    int n = 1;
    if (const std::vector<dil::Item*>* kids = it.child_list())
        for (const dil::Item* k : *kids)
            n += count_items(*k);
    return n;
}

inline void log_memory(const dil::Item& root, long long malloc_in_use)
{
    const dil::DrawList&          dl = dil::draw_list();
    const dil::font::AtlasStats   a  = dil::font::atlas_stats();
    const dil::PaintCacheCounters pc = dil::paint_cache_counters();
    const size_t draw_bytes = dl.vertices().capacity() * sizeof(dil::DrawVert) +
                              dl.indices().capacity() * sizeof(dil::DrawIdx) +
                              dl.commands().capacity() * sizeof(dil::DrawCmd);
    const size_t atlas_bytes = (size_t)a.pages * (size_t)a.page_w * (size_t)a.page_h;
    char heap[48] = "";
    if (malloc_in_use >= 0)
        snprintf(heap, sizeof heap, " | malloc in use %lld B", malloc_in_use);
    dil::log_info("dilmem",
                  "items %d | draw list %zu B (%zu vtx, %zu idx, %zu cmds) | "
                  "atlas %d pages %dx%d = %zu B, %d glyphs, %d faces | recordings %zu B%s",
                  count_items(root), draw_bytes, dl.vertices().capacity(), dl.indices().capacity(),
                  dl.commands().capacity(), a.pages, a.page_w, a.page_h, atlas_bytes, a.glyphs, a.faces, pc.bytes, heap);
}

//-----------------------------------------------------------------------------
// Frames with nothing to draw into
//-----------------------------------------------------------------------------

// The frame tasks alone: what arrived off the frame thread -- a dil::net
// response, a dil::post from a worker, a dil::after timer -- run with no
// screen built, for a host whose window cannot take a frame (minimised, off
// screen, hidden). What they asked of the next frame is the answer.
inline dil::FrameWants run_tasks_only(double now)
{
    dil::set_frame_time(0.0f, now);
    dil::run_frame_tasks();
    return dil::take_frame_wants();
}

// When such tasks are looked at again: the time they asked for, or -- "the
// next frame" -- a refresh period from now, not at once.
inline double tasks_due_at(const dil::FrameWants& wants, double now, double period)
{
    return wants.next && now + period < wants.at ? now + period : wants.at;
}

// The whole of it for a host that draws nothing meanwhile (Android with no
// window, Windows minimised): the tasks, and the schedule left asleep until
// they are next due or something wakes the loop.
inline void idle_frame(FrameSchedule& schedule, double now, double period)
{
    schedule.take_idle(run_tasks_only(now), now, period);
}

//-----------------------------------------------------------------------------
// The divisor, as a host keeps it (dil_pacing.h, FrameDivisor)
//-----------------------------------------------------------------------------

// The display's period as this frame found it: on another rate (120 Hz to 60,
// a window moved to another monitor) what the frames cost is judged afresh.
inline void divisor_period(dil::FrameDivisor& divisor, double& refresh, double period)
{
    if (!(period > 0.0))
        return;
    if (refresh > 0.0 && fabs(period - refresh) > 0.05 * refresh)
        divisor.reset();
    refresh = period;
}

// Whether a frame begun `since_last` seconds after the one before it is one of
// a run -- an animation, a drag -- whose cost says whether frames keep up: a
// tenth of a second apart at most, or as far apart as the divisor itself puts
// them. (By the tenth alone, frames shown every third refresh of a 30 Hz
// display were never of a run, and the divisor, once there, never came down.)
inline bool frame_in_run(double since_last, double refresh, int divisor)
{
    const double apart = ((double)(divisor > 1 ? divisor : 1) + 1.5) * (refresh > 0.0 ? refresh : 0.0);
    return since_last < (apart > 0.1 ? apart : 0.1);
}

// A frame took `seconds` of the frame thread to make, without any wait for the
// display. Of a run of frames (`in_run`: an animation, a drag) the divisor is
// judged again -- a frame on its own, after a quiet spell, says nothing about
// whether frames can keep up -- and a change is logged under `tag`.
// `fits_part` is FrameDivisor::frame()'s: 1 for a host that starts each frame
// at a vsync and hands it straight to the display, negative for the default.
inline void note_frame_cost(dil::FrameDivisor& divisor, bool in_run, double refresh, double seconds,
                            double fits_part, const char* tag)
{
    if (!in_run || refresh <= 0.0)
        return;
    const int was = divisor.divisor();
    const int now = fits_part > 0.0 ? divisor.frame(seconds, refresh, fits_part) : divisor.frame(seconds, refresh);
    if (now != was)
        dil::log_info(tag, "frames are shown every %d refresh(es) now: they take %.1f ms, a refresh is %.1f ms", now,
                      divisor.average() * 1000.0, refresh * 1000.0);
}

//-----------------------------------------------------------------------------
// --shot
//-----------------------------------------------------------------------------

// A frame read back (RGB, 3 bytes a pixel, top row first) as a 24-bit BMP into
// `out`: the picture a host's --shot writes, the same bytes on every host.
// False when not all of it could be written.
inline bool write_bmp(FILE* out, const uint8_t* rgb, int w, int h)
{
    if (!out || !rgb || w <= 0 || h <= 0)
        return false;
    // Rows padded to four bytes, bottom row first, BGR.
    const size_t stride = ((size_t)w * 3 + 3) & ~(size_t)3;
    std::vector<uint8_t> bmp(stride * (size_t)h, 0);
    for (int y = 0; y < h; ++y)
    {
        const uint8_t* s = rgb + (size_t)y * (size_t)w * 3;
        uint8_t*       d = &bmp[(size_t)(h - 1 - y) * stride];
        for (int x = 0; x < w; ++x, s += 3, d += 3)
        {
            d[0] = s[2];
            d[1] = s[1];
            d[2] = s[0];
        }
    }
    const auto le32 = [](uint8_t* p, uint32_t v) {
        p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
    };
    uint8_t hdr[54] = {};
    hdr[0] = 'B';
    hdr[1] = 'M';
    le32(hdr + 2, (uint32_t)(sizeof hdr + bmp.size()));   // the file's size
    le32(hdr + 10, (uint32_t)sizeof hdr);                 // where the pixels start
    le32(hdr + 14, 40);                                   // BITMAPINFOHEADER
    le32(hdr + 18, (uint32_t)w);
    le32(hdr + 22, (uint32_t)h);
    hdr[26] = 1;                                          // planes
    hdr[28] = 24;                                         // bits a pixel
    le32(hdr + 34, (uint32_t)bmp.size());
    return fwrite(hdr, 1, sizeof hdr, out) == sizeof hdr && fwrite(bmp.data(), 1, bmp.size(), out) == bmp.size();
}

} // namespace host
} // namespace dil
