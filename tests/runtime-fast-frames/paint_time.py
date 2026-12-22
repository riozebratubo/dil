# One-off edit (2026-10-20): how long the outermost Item::render() took --
# painting the tree into the draw list -- for the hosts' frame logs
# (dil::paint_ms_take()), and the Windows frame log's split of a frame:
# paint, damage, draw (CPU), present. Run once from the repo root.
import sys


def edit(p, pairs):
    s = open(p, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for old, new in pairs:
        old = old.replace('\n', nl)
        new = new.replace('\n', nl)
        if s.count(old) != 1:
            sys.exit('%s: expected one of: %s' % (p, old[:80]))
        s = s.replace(old, new)
    open(p, 'w', encoding='utf-8', newline='').write(s)


edit('dil/runtime/dil.h', [(
    '''FastCounters fast_counters();
''',
    '''FastCounters fast_counters();

// Milliseconds spent painting the tree into the draw list (the outermost
// Item::render()) since the last call: what a frame log splits a build by.
double paint_ms_take();
''')])

edit('dil/runtime/dil.cpp', [
    ('''#include <algorithm>
''', '''#include <algorithm>
#include <chrono>
'''),
    ('''void Item::render(const Ctx& c)
{''', '''namespace {
int    g_render_depth = 0;
double g_paint_ms     = 0.0;

// Times the outermost render(): the whole tree's painting, once a frame.
struct PaintTimer
{
    std::chrono::steady_clock::time_point t0;
    bool                                  outer;
    PaintTimer() : outer(g_render_depth++ == 0)
    {
        if (outer)
            t0 = std::chrono::steady_clock::now();
    }
    ~PaintTimer()
    {
        --g_render_depth;
        if (outer)
            g_paint_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
};
} // namespace

double paint_ms_take()
{
    const double ms = g_paint_ms;
    g_paint_ms      = 0.0;
    return ms;
}

void Item::render(const Ctx& c)
{
    const PaintTimer paint_timer;'''),
])

edit('dil/app/dil_app_win32.cpp', [
    ('''    double build_ms = 0.0, draw_ms = 0.0;''',
     '''    double build_ms = 0.0, draw_ms = 0.0;
    double paint_ms = 0.0, damage_ms = 0.0, gpu_ms = 0.0, fast_ms = 0.0;'''),
    ('''                          "shown %d (%.1f ms) skipped %d",
                          built, build_ms, post, msg, due, asked, fast, refused, shown, draw_ms, skipped);''',
     '''                          "shown %d (%.1f ms) skipped %d | paint %.1f fast %.1f damage %.1f draw %.1f ms",
                          built, build_ms, post, msg, due, asked, fast, refused, shown, draw_ms, skipped,
                          paint_ms, fast_ms, damage_ms, gpu_ms);'''),
    ('''    const bool fast = try_fast && dil::fast_frame(dt);''',
     '''    const double f0   = NowMs();
    const bool   fast = try_fast && dil::fast_frame(dt);
    g_frames.fast_ms += NowMs() - f0;'''),
    ('''    const dil::ClipRect changed = damage.frame(dil::draw_list(), fb_w, fb_h, bg, all);''',
     '''    const double        m0      = NowMs();
    const dil::ClipRect changed = damage.frame(dil::draw_list(), fb_w, fb_h, bg, all);
    g_frames.damage_ms += NowMs() - m0;
    g_frames.paint_ms += dil::paint_ms_take();'''),
    ('''    w32::render_surface(surface, dil::draw_list(), fb_w, fb_h);''',
     '''    w32::render_surface(surface, dil::draw_list(), fb_w, fb_h);
    g_frames.gpu_ms += NowMs() - d0;'''),
])
print('done')

# Second part (run with --caches): the paint caches' counters in the Windows
# frame log, per second.
if '--caches' in sys.argv:
    pass
