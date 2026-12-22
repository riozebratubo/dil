# One-off edit (2026-10-20): who asks for the next frame. dil::set_want_probe()
# hears the caller of every want_next_frame(); the Windows host, with
# DIL_FRAMES=2, counts them and logs the top callers each second with their
# function, file and line (dbghelp, loaded at run time; a -Debug build has the
# symbols). Run once from the repo root.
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
    '''// The next frame, for an animation that only turns, scales or fades items''',
    '''// A debugging aid: `probe` hears the caller (a return address) of every
// want_next_frame(), to find what keeps a screen drawing. Null: none.
void set_want_probe(void (*probe)(void* caller));

// The next frame, for an animation that only turns, scales or fades items''')])

edit('dil/runtime/dil.cpp', [
    ('''#include <algorithm>
#include <chrono>
''', '''#include <algorithm>
#include <chrono>
#if defined(_MSC_VER)
#include <intrin.h>   // _ReturnAddress
#endif
'''),
    ('''void want_next_frame() { g_wants.next = true; }''',
     '''namespace {
void (*g_want_probe)(void*) = nullptr;
}
void set_want_probe(void (*probe)(void*)) { g_want_probe = probe; }

void want_next_frame()
{
    g_wants.next = true;
    if (g_want_probe)
    {
#if defined(_MSC_VER)
        g_want_probe(_ReturnAddress());
#else
        g_want_probe(__builtin_return_address(0));
#endif
    }
}'''),
])

edit('dil/app/dil_app_win32.cpp', [
    ('''FrameLog g_frames;
''', '''FrameLog g_frames;

// DIL_FRAMES=2: who called want_next_frame() this second, by return address,
// named through dbghelp (loaded here, so nothing links it) -- a -Debug build
// carries the symbols.
std::vector<std::pair<void*, int>> g_wanters;

void want_probe(void* caller)
{
    for (auto& w : g_wanters)
        if (w.first == caller)
        {
            ++w.second;
            return;
        }
    g_wanters.push_back({ caller, 1 });
}

void log_wanters()
{
    if (g_wanters.empty())
        return;
    struct Sym
    {
        DWORD64 Address = 0;
        ULONG   SizeOfStruct = 0, TypeIndex = 0;
        ULONG64 Reserved[2] = {};
        ULONG   Index = 0, Size = 0;
        ULONG64 ModBase = 0;
        ULONG   Flags = 0;
        ULONG64 Value = 0, Address2 = 0;
        ULONG   Register = 0, Scope = 0, Tag = 0, NameLen = 0, MaxNameLen = 0;
        CHAR    Name[256] = {};
    };
    struct Line
    {
        DWORD   SizeOfStruct = 0;
        PVOID   Key = nullptr;
        DWORD   LineNumber = 0;
        PCHAR   FileName = nullptr;
        DWORD64 Address = 0;
    };
    typedef BOOL(WINAPI * Init)(HANDLE, PCSTR, BOOL);
    typedef BOOL(WINAPI * FromAddr)(HANDLE, DWORD64, PDWORD64, void*);
    typedef BOOL(WINAPI * LineFromAddr)(HANDLE, DWORD64, PDWORD, void*);
    static HMODULE      dh   = ::LoadLibraryW(L"dbghelp.dll");
    static FromAddr     from = dh ? (FromAddr)::GetProcAddress(dh, "SymFromAddr") : nullptr;
    static LineFromAddr line = dh ? (LineFromAddr)::GetProcAddress(dh, "SymGetLineFromAddr64") : nullptr;
    static bool         ready = [] {
        Init init = dh ? (Init)::GetProcAddress(dh, "SymInitialize") : nullptr;
        return init && init(::GetCurrentProcess(), nullptr, TRUE);
    }();
    std::sort(g_wanters.begin(), g_wanters.end(),
              [](const std::pair<void*, int>& a, const std::pair<void*, int>& b) { return a.second > b.second; });
    for (size_t i = 0; i < g_wanters.size() && i < 6; ++i)
    {
        char where[400];
        snprintf(where, sizeof where, "%p", g_wanters[i].first);
        if (ready && from)
        {
            Sym     s;
            DWORD64 off = 0;
            s.SizeOfStruct = 88;   // SYMBOL_INFO without its name
            s.MaxNameLen   = sizeof s.Name;
            if (from(::GetCurrentProcess(), (DWORD64)g_wanters[i].first, &off, &s))
            {
                Line  l;
                DWORD lo = 0;
                l.SizeOfStruct = sizeof l;
                if (line && line(::GetCurrentProcess(), (DWORD64)g_wanters[i].first, &lo, &l) && l.FileName)
                    snprintf(where, sizeof where, "%s (%s:%lu)", s.Name, l.FileName, (unsigned long)l.LineNumber);
                else
                    snprintf(where, sizeof where, "%s+0x%llx", s.Name, (unsigned long long)off);
            }
        }
        dil::log_info("dilframe", "  next asked %d x by %s", g_wanters[i].second, where);
    }
    g_wanters.clear();
}
'''),
    ('''        if (built || fast || shown || skipped)
            dil::log_info("dilframe",
                          "built %d''', '''        log_wanters();
        if (built || fast || shown || skipped)
            dil::log_info("dilframe",
                          "built %d'''),
    ('''    // DIL_NO_FAST=1: every frame built in full ("Fast frames" in dil.h).''',
     '''    // DIL_FRAMES=2: the frame log names what asks for the next frame.
    if (const char* f = getenv("DIL_FRAMES"))
        if (f[0] == '2')
            dil::set_want_probe(&want_probe);
    // DIL_NO_FAST=1: every frame built in full ("Fast frames" in dil.h).'''),
])
print('done')
