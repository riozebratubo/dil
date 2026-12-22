# One-off edit (2026-10-20): the Linux host's twin of win32_popup_keep_list.py.
# Run once from the repo root; exits if the file is not as expected.
import sys

p = 'dil/app/dil_app_linux.cpp'
s = open(p, encoding='utf-8', newline='').read()
nl = '\r\n' if '\r\n' in s else '\n'


def rep(old, new, n=1):
    global s
    old = old.replace('\n', nl)
    new = new.replace('\n', nl)
    if s.count(old) != n:
        sys.exit('expected %d of: %s' % (n, old[:80]))
    s = s.replace(old, new)


rep('''                      fb_h == fast_fb_h && lx::native_windows().empty() && g_opt.clicks.empty() &&''',
    '''                      fb_h == fast_fb_h && g_opt.clicks.empty() &&''')
rep('''    // dil.h). Not with a Window of its own open (drawing one begins the list
    // again) or a scripted check running.''',
    '''    // dil.h). Not with a scripted check running.''')
rep('''        draw_windows(now);''', '''        other_windows(now, fast);''')
rep('''    draw_windows(now);
''', '''    other_windows(now, fast);
''')
rep('''        next = next || fw2.next;''', '''        next = next || fw2.next;
        if (fw2.next)
            fast_next = false;   // what moves in it is drawn by full frames''')
rep('''    void draw_windows(double now);''', '''    void draw_windows(double now);
    void other_windows(double now, bool fast);''')
rep('''// Every Window element's window, each in a frame of its own''',
    '''// A Window element's windows after the screen's frame: not in a fast frame,
// which changed nothing in them, and with the screen's draw list kept aside,
// since each one's frame begins the list again (see the Windows host).
void AppLoop::other_windows(double now, bool fast)
{
    if (fast)
        return;
    if (lx::native_windows().empty())
    {
        draw_windows(now);
        return;
    }
    static dil::DrawList kept;
    std::swap(kept, dil::draw_list());
    draw_windows(now);
    std::swap(kept, dil::draw_list());
}

// Every Window element's window, each in a frame of its own''')
open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
