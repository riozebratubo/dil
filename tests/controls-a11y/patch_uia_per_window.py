"""UI Automation per window -- the main window and each
Window element's own -- instead of one global snapshot. Each Win keeps its
snapshot, its root provider and the frame thread's last tree; providers hold
their Win. A closed window's Win stays allocated (dead) so a late call from a
UIA thread never reaches freed memory. Kept as the record of the edit; run once
from the repo root."""
import re
import sys

P = 'dil/support/dil_win32_uia.cpp'
s = open(P, encoding='utf-8', newline='').read()
nl = '\r\n' if '\r\n' in s else '\n'
s = s.replace('\r\n', '\n')

def rep(a, b, count=1):
    global s
    if s.count(a) != count:
        sys.exit(f'{count} expected, {s.count(a)} matches for {a[:70]!r}')
    s = s.replace(a, b)

rep('''Shared& sh()
{
    static Shared s;
    return s;
}

// The frame thread's own copy of what was published, for working out events.
std::vector<a11y::Node> g_last_nodes;
int                     g_last_focus = -1;
''', '''class RootProv;

// One window UIA describes: the main one, or a Window element's own
//. Never freed once made -- a closed window's is left dead,
// hwnd null and empty -- so a provider a client still holds never dangles.
struct Win
{
    Shared           s;
    ComPtr<RootProv> root;
    // The frame thread's own copy of what was published, for working out
    // events, and the tree dil::a11y rebuilds into (it remembers panes by it).
    std::vector<a11y::Node> last_nodes;
    int                     last_focus = -1;
    std::vector<a11y::Node> work;
};

std::mutex& wins_mu()
{
    static std::mutex m;
    return m;
}

std::vector<Win*>& wins()
{
    static std::vector<Win*> v;
    return v;
}

Win* win_of(HWND hwnd)
{
    std::lock_guard<std::mutex> hold(wins_mu());
    for (Win* w : wins())
        if (w->s.hwnd == hwnd)
            return w;
    return nullptr;
}

// The main window: the first attached, while it lives.
Win* main_win()
{
    std::lock_guard<std::mutex> hold(wins_mu());
    for (Win* w : wins())
        if (w->s.hwnd)
            return w;
    return nullptr;
}
''')

rep('''// A node's box in screen pixels.
bool screen_rect(const a11y::Node& n, UiaRect& r)
{
    Shared& s = sh();''', '''// A node's box in screen pixels.
bool screen_rect(Win& w, const a11y::Node& n, UiaRect& r)
{
    Shared& s = w.s;''')

rep('''class NodeProv;
class RootProv;
ComPtr<RootProv> g_root;

ComPtr<IRawElementProviderFragment> node_provider(int index);
''', '''class NodeProv;

ComPtr<IRawElementProviderFragment> node_provider(Win* w, int index);
''')

# RootProv gets its Win.
rep('''class RootProv : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IRawElementProviderSimple,
                                     IRawElementProviderFragment, IRawElementProviderFragmentRoot>
{
public:
''', '''class RootProv : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IRawElementProviderSimple,
                                     IRawElementProviderFragment, IRawElementProviderFragmentRoot>
{
public:
    RootProv() = default;
    HRESULT RuntimeClassInitialize(Win* w)
    {
        w_ = w;
        return S_OK;
    }
''')
rep('''        return ::UiaHostProviderFromHwnd(sh().hwnd, p);''', '''        return ::UiaHostProviderFromHwnd(w_->s.hwnd, p);''')
rep('''    IFACEMETHODIMP GetFocus(IRawElementProviderFragment** out) override
    {
        *out = nullptr;
        Shared&                     s = sh();
        std::lock_guard<std::mutex> hold(s.mu);
        if (s.focused >= 0)
            node_provider(s.focused).CopyTo(out);
        return S_OK;
    }
};''', '''    IFACEMETHODIMP GetFocus(IRawElementProviderFragment** out) override
    {
        *out = nullptr;
        Shared&                     s = w_->s;
        std::lock_guard<std::mutex> hold(s.mu);
        if (s.focused >= 0)
            node_provider(w_, s.focused).CopyTo(out);
        return S_OK;
    }

private:
    Win* w_ = nullptr;
};''')

# NodeProv gets its Win.
rep('''    NodeProv() = default;
    HRESULT RuntimeClassInitialize(int index)
    {
        index_ = index;
        return S_OK;
    }''', '''    NodeProv() = default;
    HRESULT RuntimeClassInitialize(Win* w, int index)
    {
        w_     = w;
        index_ = index;
        return S_OK;
    }''')
rep('''            if (n.parent < 0)
                g_root.CopyTo(out);''', '''            if (n.parent < 0)
                w_->root.CopyTo(out);''')
rep('''        if (!ok(s) || !screen_rect(s.nodes[(size_t)index_], *r))''',
    '''        if (!ok(s) || !screen_rect(*w_, s.nodes[(size_t)index_], *r))''')
rep('''        if (!g_root)
            return UIA_E_ELEMENTNOTAVAILABLE;
        return g_root->QueryInterface(IID_PPV_ARGS(root));''', '''        if (!w_->root)
            return UIA_E_ELEMENTNOTAVAILABLE;
        return w_->root->QueryInterface(IID_PPV_ARGS(root));''')
rep('''    int index_ = -1;
};

ComPtr<IRawElementProviderFragment> node_provider(int index)
{
    ComPtr<NodeProv> n;
    if (FAILED(Microsoft::WRL::MakeAndInitialize<NodeProv>(&n, index)))''', '''    Win* w_     = nullptr;
    int  index_ = -1;
};

ComPtr<IRawElementProviderFragment> node_provider(Win* w, int index)
{
    ComPtr<NodeProv> n;
    if (FAILED(Microsoft::WRL::MakeAndInitialize<NodeProv>(&n, w, index)))''')

# Inside the providers: sh() is the provider's window; node_provider(x) is its window's.
body_start = s.index('class RootProv : public RuntimeClass')
body_end = s.index('ComPtr<IRawElementProviderFragment> node_provider(Win* w, int index)\n{')
body = s[body_start:body_end]
body = body.replace('Shared& s = sh();', 'Shared& s = w_->s;')
body = re.sub(r'Shared&(\s+)s = sh\(\);', r'Shared&\1s = w_->s;', body)
body = re.sub(r'node_provider\((?!w_)', 'node_provider(w_, ', body)
s = s[:body_start] + body + s[body_end:]

# The host's side.
rep('''void attach(HWND hwnd, const wchar_t* title)
{
    sh().hwnd  = hwnd;
    sh().title = title ? title : L"";
}

void detach(HWND hwnd)
{
    if (!sh().asked.load())
        return;
    ::UiaReturnRawElementProvider(hwnd, 0, 0, nullptr);
    ::UiaDisconnectAllProviders();
    g_root.Reset();
}

LRESULT on_getobject(HWND hwnd, WPARAM wp, LPARAM lp, bool& handled)
{
    handled = false;
    if ((LONG)lp != (LONG)UiaRootObjectId)
        return 0;
    // The first ask: an idle app draws no frames, so one is wanted to publish the tree.
    if (!sh().asked.exchange(true))
        ::PostMessageW(hwnd, WM_NULL, 0, 0);
    if (!g_root)
        g_root = Make<RootProv>();
    ComPtr<IRawElementProviderSimple> simple;
    g_root.As(&simple);
    handled = true;
    return ::UiaReturnRawElementProvider(hwnd, wp, lp, simple.Get());
}

bool active() { return sh().asked.load(); }''', '''void attach(HWND hwnd, const wchar_t* title)
{
    if (Win* w = win_of(hwnd))
    {
        std::lock_guard<std::mutex> hold(w->s.mu);
        w->s.title = title ? title : L"";
        return;
    }
    Win* w     = new Win;   // never freed: see Win
    w->s.hwnd  = hwnd;
    w->s.title = title ? title : L"";
    std::lock_guard<std::mutex> hold(wins_mu());
    wins().push_back(w);
}

void detach(HWND hwnd)
{
    Win* w = win_of(hwnd);
    if (!w)
        return;
    if (w->s.asked.load())
    {
        ::UiaReturnRawElementProvider(hwnd, 0, 0, nullptr);
        if (w->root)
        {
            ComPtr<IRawElementProviderSimple> simple;
            w->root.As(&simple);
            ::UiaDisconnectProvider(simple.Get());
        }
    }
    std::lock_guard<std::mutex> hold(w->s.mu);
    w->s.hwnd = nullptr;
    w->s.nodes.clear();
    w->s.top.clear();
    w->s.focused = -1;
    w->s.taps.clear();
}

LRESULT on_getobject(HWND hwnd, WPARAM wp, LPARAM lp, bool& handled)
{
    handled = false;
    if ((LONG)lp != (LONG)UiaRootObjectId)
        return 0;
    Win* w = win_of(hwnd);
    if (!w)
        return 0;
    // The first ask: an idle app draws no frames, so one is wanted to publish the tree.
    if (!w->s.asked.exchange(true))
        ::PostMessageW(hwnd, WM_NULL, 0, 0);
    if (!w->root)
        Microsoft::WRL::MakeAndInitialize<RootProv>(&w->root, w);
    ComPtr<IRawElementProviderSimple> simple;
    w->root.As(&simple);
    handled = true;
    return ::UiaReturnRawElementProvider(hwnd, wp, lp, simple.Get());
}

bool active()
{
    std::lock_guard<std::mutex> hold(wins_mu());
    for (Win* w : wins())
        if (w->s.hwnd && w->s.asked.load())
            return true;
    return false;
}''')

rep('''int node_count()
{
    std::lock_guard<std::mutex> hold(sh().mu);
    return (int)sh().nodes.size();
}

std::vector<Vec2> take_taps()
{
    std::vector<Vec2>           out;
    std::lock_guard<std::mutex> hold(sh().mu);
    out.swap(sh().taps);
    return out;
}

void update(Item& root)
{
    Shared& s = sh();
    if (!s.asked.load())
        return;
''', '''int node_count(HWND hwnd)
{
    Win* w = hwnd ? win_of(hwnd) : main_win();
    if (!w)
        return 0;
    std::lock_guard<std::mutex> hold(w->s.mu);
    return (int)w->s.nodes.size();
}

std::vector<Vec2> take_taps(HWND hwnd)
{
    std::vector<Vec2> out;
    Win*              w = hwnd ? win_of(hwnd) : main_win();
    if (!w)
        return out;
    std::lock_guard<std::mutex> hold(w->s.mu);
    out.swap(w->s.taps);
    return out;
}

void update(Item& root, HWND hwnd)
{
    Win* const win = hwnd ? win_of(hwnd) : main_win();
    if (!win)
        return;
    Shared& s = win->s;
    if (!s.asked.load())
        return;
    std::vector<a11y::Node>& g_last_nodes = win->last_nodes;
    int&                     g_last_focus = win->last_focus;
''')

rep('''    static std::vector<a11y::Node> work;
    a11y::Change            change;''', '''    std::vector<a11y::Node>& work = win->work;
    a11y::Change            change;''')

rep('''        if (structure && g_root)
        {
            ComPtr<IRawElementProviderSimple> simple;
            g_root.As(&simple);''', '''        if (structure && win->root)
        {
            ComPtr<IRawElementProviderSimple> simple;
            win->root.As(&simple);''')
# The two remaining node_provider calls in update().
upd = s.index('void update(Item& root, HWND hwnd)')
tail = s[upd:]
tail = re.sub(r'node_provider\((?!win)', 'node_provider(win, ', tail)
s = s[:upd] + tail

if 'sh()' in s or 'g_root' in s:
    left = [l for l in s.split('\n') if 'sh()' in l or 'g_root' in l]
    sys.exit('left over: ' + repr(left))

open(P, 'w', encoding='utf-8', newline='').write(s.replace('\n', nl))

H = 'dil/support/dil_win32_uia.h'
h = open(H, encoding='utf-8', newline='').read()
hnl = '\r\n' if '\r\n' in h else '\n'
h = h.replace('\r\n', '\n')
for a, b in [
('''// The window UIA describes. Call once, after it exists.
void attach(HWND hwnd, const wchar_t* title);''', '''// A window UIA describes: the main one, and each Window element's own
//. Call once, after it exists; again to retitle it.
void attach(HWND hwnd, const wchar_t* title);'''),
('''// Once a frame, on the frame thread, after the screen is built. Cheap until a
// client has asked for the tree, and then it rebuilds the snapshot, publishes it
// when it changed, and raises the events (structure, focus, toggle).
void update(Item& root);

// The taps clients asked for since the last call, as client-area pixels, to be
// pressed and released by the caller's input path.
std::vector<Vec2> take_taps();''', '''// Once a frame, on the frame thread, after the window's tree is built: `root`
// is what `hwnd` shows (null: the main window). Cheap until a client has asked
// for that window's tree, and then it rebuilds the snapshot, publishes it when
// it changed, and raises the events (structure, focus, toggle).
void update(Item& root, HWND hwnd = nullptr);

// The taps clients asked for since the last call, as `hwnd`'s client-area
// pixels (null: the main window's), to be pressed and released by the
// caller's input path.
std::vector<Vec2> take_taps(HWND hwnd = nullptr);'''),
('''// Whether any client has ever asked: the host draws a frame when a tap arrives.
bool active();

// How many nodes the last snapshot held (for tests and the log).
int node_count();''', '''// Whether any client has ever asked: the host draws a frame when a tap arrives.
bool active();

// How many nodes `hwnd`'s last snapshot held (null: the main window's).
int node_count(HWND hwnd = nullptr);'''),
]:
    if h.count(a) != 1:
        sys.exit('header: ' + a[:60])
    h = h.replace(a, b)
open(H, 'w', encoding='utf-8', newline='').write(h.replace('\n', hnl))
print('patched')
