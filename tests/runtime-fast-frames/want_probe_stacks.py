# One-off edit (2026-10-20): DIL_FRAMES=2's probe keeps the four callers above
# want_next_frame() (RtlCaptureStackBackTrace), so a generic caller -- an
# animation's tick -- shows which component's code drives it. Offsets into the
# exe; symbolize-wanters.ps1 names them. Run once from the repo root.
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


rep('''std::vector<std::pair<void*, int>> g_wanters;

void want_probe(void* caller)
{
    for (auto& w : g_wanters)
        if (w.first == caller)
        {
            ++w.second;
            return;
        }
    g_wanters.push_back({ caller, 1 });
}''', '''struct Wanter
{
    void* at[4] = {};
    int   n     = 0;
};
std::vector<Wanter> g_wanters;

void want_probe(void*)
{
    // The probe, want_next_frame(), then the four above.
    Wanter w;
    ::RtlCaptureStackBackTrace(2, 4, w.at, nullptr);
    for (Wanter& o : g_wanters)
        if (memcmp(o.at, w.at, sizeof w.at) == 0)
        {
            ++o.n;
            return;
        }
    w.n = 1;
    g_wanters.push_back(w);
}''')

# log_wanters: the offsets of all four, no in-process naming.
start = s.index('void log_wanters()' + nl + '{')
end = s.index(nl + '}' + nl, start) + len(nl + '}' + nl)
s = s[:start] + '''void log_wanters()
{
    if (g_wanters.empty())
        return;
    std::sort(g_wanters.begin(), g_wanters.end(), [](const Wanter& a, const Wanter& b) { return a.n > b.n; });
    const char* const base = (const char*)::GetModuleHandleW(nullptr);
    for (size_t i = 0; i < g_wanters.size() && i < 8; ++i)
    {
        const Wanter& w = g_wanters[i];
        dil::log_info("dilframe", "  next asked %d x by exe+0x%llx < 0x%llx < 0x%llx < 0x%llx", w.n,
                      (unsigned long long)((const char*)w.at[0] - base), (unsigned long long)((const char*)w.at[1] - base),
                      (unsigned long long)((const char*)w.at[2] - base), (unsigned long long)((const char*)w.at[3] - base));
    }
    g_wanters.clear();
}
'''.replace('\n', nl) + s[end:]
open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
