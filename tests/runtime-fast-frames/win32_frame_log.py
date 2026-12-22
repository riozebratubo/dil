# One-off edit (2026-10-20): a frame log for the Windows host, as Android's
# "dilframe" (DIL_FRAMES=1; with --log it lands in the app's log file, with
# --console on stderr). Run once from the repo root.
import sys

p = 'dil/app/dil_app_win32.cpp'
s = open(p, encoding='utf-8', newline='').read()
nl = '\r\n' if '\r\n' in s else '\n'


def rep(old, new, n=1):
    global s
    old = old.replace('\n', nl)
    new = new.replace('\n', nl)
    if s.count(old) != n:
        sys.exit('expected %d of: %s' % (n, old[:80]))
    s = s.replace(old, new)


# The log itself, after the log file's helpers.
rep('''} // namespace

//-----------------------------------------------------------------------------
// The loop's state''', '''// DIL_FRAMES=1: once a second, what the frames did -- as the Android host's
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
    double build_ms = 0.0, draw_ms = 0.0;

    void tick(double now_ms)
    {
        if (!on)
            return;
        if (window == 0.0)
            window = now_ms;
        if (now_ms - window < 1000.0)
            return;
        if (built || fast || shown || skipped)
            dil::log_info("dilframe",
                          "built %d (%.1f ms: post %d msg %d due %d asked %d) | fast %d refused %d | "
                          "shown %d (%.1f ms) skipped %d",
                          built, build_ms, post, msg, due, asked, fast, refused, shown, draw_ms, skipped);
        *this = FrameLog{};
        window = now_ms;
    }
};
FrameLog g_frames;

} // namespace

//-----------------------------------------------------------------------------
// The loop's state''')

# Why the window was woken: a post (wake_host) or a window message.
rep('''    double hold_until = 0.0;
''', '''    double hold_until = 0.0;
    bool   posted     = false;   // the wake was a posted task's (the frame log's `post`)
''')
rep('''            if (g_woken.exchange(false, std::memory_order_acq_rel))
                L->dirty = true;''', '''            if (g_woken.exchange(false, std::memory_order_acq_rel))
                L->dirty = L->posted = true;''')
rep('''        if (g_woken.exchange(false, std::memory_order_acq_rel))
            loop.dirty = true;''', '''        if (g_woken.exchange(false, std::memory_order_acq_rel))
            loop.dirty = loop.posted = true;''')

rep('''    const bool fast = fast_next && !woken && !due && !owner->per_frame_ && fb_w == fast_fb_w &&
                      fb_h == fast_fb_h && g_opt.clicks.empty() &&
                      g_opt.hovers.empty() && g_opt.shot.empty() && dil::fast_frame(dt);''',
    '''    const bool try_fast = fast_next && !woken && !due && !owner->per_frame_ && fb_w == fast_fb_w &&
                          fb_h == fast_fb_h && g_opt.clicks.empty() && g_opt.hovers.empty() &&
                          g_opt.shot.empty();
    const bool fast = try_fast && dil::fast_frame(dt);
    if (try_fast && !fast)
        ++g_frames.refused;''')

# The frame: count and time.
rep('''    else
    {
        build_frame(now, bg);
    }
''', '''    else
    {
        const double b0 = NowMs();
        build_frame(now, bg);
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
''')
rep('''        damage.not_shown();
        other_windows(now, fast);''', '''        damage.not_shown();
        other_windows(now, fast);
        ++g_frames.skipped;
        g_frames.tick(NowMs());''')
rep('''    w32::render_surface(surface, dil::draw_list(), fb_w, fb_h);''', '''    const double d0 = NowMs();
    w32::render_surface(surface, dil::draw_list(), fb_w, fb_h);''')
rep('''    other_windows(now, fast);

''', '''    g_frames.draw_ms += NowMs() - d0;
    ++g_frames.shown;
    g_frames.tick(NowMs());
    other_windows(now, fast);

''')
open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
