# One-off edit (2026-10-20, fast frames): the Linux host draws a fast frame
# when only fast animations asked for it (dil.h, "Fast frames"). Wraps the
# full frame's own work in `if (!fast)` blocks; the title bar is drawn into the
# list only by a full frame (a fast frame's list already holds it).
# Run once from the repo root; exits if the file is not as expected.
import sys

p = 'dil/app/dil_app_linux.cpp'
s = open(p, encoding='utf-8', newline='').read()
nl = '\r\n' if '\r\n' in s else '\n'
L = s.split(nl)

def find(text, start=0):
    for i in range(start, len(L)):
        if L[i] == text:
            return i
    sys.exit('not found: ' + text)

def indent(lines):
    return [('    ' + t) if t else t for t in lines]

top = find('void AppLoop::draw_frame()')
d = find('    dirty    = false;', top)
L[d] = '    const bool woken = dirty;' + nl + '    dirty            = false;'

a = find('    dil::run_frame_tasks();', top)
b = find('    lx::feed_pointer(win->in, win->held, win->at, win->hovering, now);', a)
bgl = find('    const uint32_t bg = app_ui::Theme::window().u32();   // 0xAABBGGRR', b)
c = find('    dil::Frame f = dil::begin_fullscreen(dil::desktop::scale(), dil::desktop::safe_area());', bgl)
e = find('    if (bar > 0.0f)', c)
assert L[e + 1] == '        display->draw_titlebar(dil::draw_list(), bg);'

pre = [
    '    // Only fast animations asked for this frame -- a spinner turning -- and',
    '    // nothing woke the window or came due: last frame\'s draw list, with what',
    '    // they move rewritten, instead of building the screen ("Fast frames" in',
    '    // dil.h). Not with a Window of its own open (drawing one begins the list',
    '    // again) or a scripted check running.',
    '    const bool due  = at < dil::kNever && now >= at;',
    '    const bool fast = fast_next && !woken && !due && !owner->per_frame_ && fb_w == fast_fb_w &&',
    '                      fb_h == fast_fb_h && lx::native_windows().empty() && g_opt.clicks.empty() &&',
    '                      g_opt.hovers.empty() && g_opt.shot.empty() && dil::fast_frame(dt);',
    '    float bar = 0.0f;',
    '    if (!fast)',
    '    {',
]
first = L[a:b + 1]
for i, t in enumerate(first):
    if t == '    const float bar = (float)display->titlebar_height();':
        first[i] = '    bar = (float)display->titlebar_height();'
mid = L[b + 1:c]      # bg .. vulkan frame_begin: both kinds of frame
build = L[c:e]        # the build .. size limits
fast_wants = [
    '    if (fast)',
    '    {',
    '        // What the fast animations asked of the next frame; `at` stays the',
    '        // last full frame\'s.',
    '        const dil::FrameWants w = dil::take_frame_wants();',
    '        next      = w.next;',
    '        fast_next = w.fast_only;',
    '        if (w.at < at)',
    '            at = w.at;',
    '    }',
    '    else',
    '    {',
]
for i, t in enumerate(build):
    if t == '    at   = w.at;':
        build[i] = '    at        = w.at;' + nl + '    fast_next = w.fast_only;' + nl + \
                   '    fast_fb_w = fb_w;' + nl + '    fast_fb_h = fb_h;'
    if t == '    next = w.next;':
        build[i] = '    next      = w.next;'
    if t == '        next = true;' and build[i - 1] == '    if (!g_opt.clicks.empty() || !g_opt.hovers.empty())':
        build[i] = '        next = true;'
tail = ['    if (!fast && bar > 0.0f)'] + L[e + 1:e + 2]

new = L[:a] + pre + indent(first) + ['    }'] + mid + fast_wants + indent(build) + ['    }', ''] + tail + L[e + 2:]
open(p, 'w', encoding='utf-8', newline='').write(nl.join(new))
print('done')
