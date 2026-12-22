# One-off edit (2026-10-20, fast frames): moves the Windows host's full-frame
# body (frame tasks .. size limits) out of AppLoop::draw_frame() into
# AppLoop::build_frame(), so draw_frame() can draw a fast frame instead.
# Run once from the repo root; asserts if the file is not as expected.
import sys

p = 'dil/app/dil_app_win32.cpp'
s = open(p, encoding='utf-8', newline='').read()
nl = '\r\n' if '\r\n' in s else '\n'
L = s.split(nl)

def find(text, start=0):
    for i in range(start, len(L)):
        if L[i] == text:
            return i
    sys.exit('not found: ' + text)

top = find('void AppLoop::draw_frame()')
a = find('    dil::run_frame_tasks();', top)
b = find('    feed_pointer(now);', a)
bg_line = find('    const uint32_t bg = app_ui::Theme::window().u32();   // 0xAABBGGRR', b)
lim = find('        ::PostMessageW(hwnd, kClampSizeMsg, 0, 0);', bg_line)
assert L[lim + 1] == '    }'
end = lim + 1          # last line of the moved body
dmg = find('    // P14: what changed since the frame shown last. Nothing: the window', end)

body = L[a:end + 1]
# In build_frame the colour is handed back rather than declared.
for i, t in enumerate(body):
    if t == '    const uint32_t bg = app_ui::Theme::window().u32();   // 0xAABBGGRR':
        body[i] = '    bg = app_ui::Theme::window().u32();   // 0xAABBGGRR'
    if t == '    const dil::FrameWants w = dil::take_frame_wants();':
        body[i] = t
    if t == '    next = w.next || tapped;':
        body[i] = '    next      = w.next || tapped;\r'.rstrip('\r')
    if t == '    at   = w.at;':
        body[i] = '    at        = w.at;' + nl + '    fast_next = w.fast_only && !tapped;' + nl + \
                  '    fast_fb_w = fb_w;' + nl + '    fast_fb_h = fb_h;'

head = L[top:a]
# draw_frame: `woken` before dirty is cleared.
for i, t in enumerate(head):
    if t == '    dirty    = false;':
        head[i] = '    const bool woken = dirty;' + nl + '    dirty    = false;'

fast = [
    '    // Only fast animations asked for this frame -- a spinner turning -- and',
    '    // nothing woke the window or came due: last frame\'s draw list, with what',
    '    // they move rewritten, instead of building the screen ("Fast frames" in',
    '    // dil.h). Not with a Window or popup of its own open (drawing one begins',
    '    // the list again) or a scripted check running. Refused, the screen is',
    '    // built as any other frame.',
    '    const bool due  = at < dil::kNever && now >= at;',
    '    const bool fast = fast_next && !woken && !due && !owner->per_frame_ && fb_w == fast_fb_w &&',
    '                      fb_h == fast_fb_h && w32::native_windows().empty() && g_opt.clicks.empty() &&',
    '                      g_opt.hovers.empty() && g_opt.shot.empty() && dil::fast_frame(dt);',
    '    uint32_t bg = 0;',
    '    if (fast)',
    '    {',
    '        // What the fast animations asked of the next frame; `at` stays the',
    '        // last full frame\'s.',
    '        const dil::FrameWants w = dil::take_frame_wants();',
    '        next      = w.next;',
    '        fast_next = w.fast_only;',
    '        if (w.at < at)',
    '            at = w.at;',
    '        bg = app_ui::Theme::window().u32();',
    '    }',
    '    else',
    '    {',
    '        build_frame(now, bg);',
    '    }',
    '',
]

func = [
    '// A full frame\'s work, up to what it drew: the frame tasks, the app\'s own',
    '// callback, the scripted checks, the screen built, and what it asks of the',
    '// next frame. `bg` comes back as the window colour the frame is drawn on.',
    'void AppLoop::build_frame(double now, uint32_t& bg)',
    '{',
] + body + ['}', '']

new = L[:top] + func + head + fast + L[dmg:]
# draw_frame used `now`, `dt` in the moved body: dt is owner->dt_ there.
out = nl.join(new)
open(p, 'w', encoding='utf-8', newline='').write(out)
print('moved', end + 1 - a, 'lines')
