# One-off edit (2026-10-20): the Windows frame log also says what the paint
# caches did each second -- subtrees replayed and recorded, and why recordings
# were made again. Run once from the repo root.
import sys

p = 'dil/app/dil_app_win32.cpp'
s = open(p, encoding='utf-8', newline='').read()
nl = '\r\n' if '\r\n' in s else '\n'


def rep(old, new):
    global s
    old = old.replace('\n', nl)
    new = new.replace('\n', nl)
    if s.count(old) != 1:
        sys.exit('expected one of: ' + old[:80])
    s = s.replace(old, new)


rep('''        if (built || fast || shown || skipped)
            dil::log_info("dilframe",''', '''        const dil::PaintCacheCounters pc = dil::paint_cache_counters();
        if (built || fast || shown || skipped)
            dil::log_info("dilframe",
                          "caches: replayed %llu recorded %llu culled %llu (again: stamp %llu context %llu watch %llu)",
                          pc.replayed - seen.replayed, pc.recorded - seen.recorded, pc.culled - seen.culled,
                          pc.miss_stamp - seen.miss_stamp, pc.miss_context - seen.miss_context,
                          pc.miss_watch - seen.miss_watch);
        seen = pc;
        if (built || fast || shown || skipped)
            dil::log_info("dilframe",''')
rep('''        *this = FrameLog{};
        window = now_ms;''', '''        const dil::PaintCacheCounters keep = seen;
        *this = FrameLog{};
        seen   = keep;
        window = now_ms;''')
rep('''    double paint_ms = 0.0, damage_ms = 0.0, gpu_ms = 0.0, fast_ms = 0.0;''',
    '''    double paint_ms = 0.0, damage_ms = 0.0, gpu_ms = 0.0, fast_ms = 0.0;
    dil::PaintCacheCounters seen{};   // the counters at the last line''')
open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
