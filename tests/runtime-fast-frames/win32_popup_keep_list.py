# One-off edit (2026-10-20): the Windows host keeps the screen's draw list
# aside while its OS-window popups draw, so fast frames work with a popup menu
# open, and a fast frame does not draw the popups again. Run once from the
# repo root; exits if the file is not as expected.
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


rep('''                      fb_h == fast_fb_h && w32::native_windows().empty() && g_opt.clicks.empty() &&''',
    '''                      fb_h == fast_fb_h && g_opt.clicks.empty() &&''')
rep('''    // dil.h). Not with a Window or popup of its own open (drawing one begins
    // the list again) or a scripted check running. Refused, the screen is
    // built as any other frame.''',
    '''    // dil.h). Not with a scripted check running. Refused, the screen is
    // built as any other frame.''')
rep('''        damage.not_shown();
        draw_windows(now);
        if (next)''',
    '''        damage.not_shown();
        other_windows(now, fast);
        if (next)''')
rep('''        damage.reset();
    }

    draw_windows(now);
''',
    '''        damage.reset();
    }

    other_windows(now, fast);
''')
rep('''        const dil::FrameWants fw = dil::take_frame_wants();
        next = next || fw.next;
        if (fw.at < at)
            at = fw.at;''',
    '''        const dil::FrameWants fw = dil::take_frame_wants();
        next = next || fw.next;
        if (fw.next)
            fast_next = false;   // what moves in it is drawn by full frames
        if (fw.at < at)
            at = fw.at;''')
rep('''void AppLoop::draw_windows(double now)
{''',
    '''void AppLoop::other_windows(double now, bool fast)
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

void AppLoop::draw_windows(double now)
{''')
rep('''    void draw_windows(double now);''',
    '''    void draw_windows(double now);
    void other_windows(double now, bool fast);''')
open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
