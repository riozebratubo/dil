# One-off edit (2026-10-20): DIL_FRAMES=3 points the want probe at relayout()
# instead of want_next_frame(), to find the bindings that re-mark layout every
# frame. Run once from the repo root.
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
    '''unsigned long long relayout_count();''',
    '''unsigned long long relayout_count();
// A debugging aid, as set_want_probe(): `probe` hears every relayout().
void set_relayout_probe(void (*probe)(void* caller));''')])

edit('dil/runtime/dil_item.cpp', [(
    '''namespace {
unsigned long long g_relayouts = 0;
}
unsigned long long relayout_count() { return g_relayouts; }

void relayout(Item* it)
{
    ++g_relayouts;''', '''namespace {
unsigned long long g_relayouts = 0;
void (*g_relayout_probe)(void*) = nullptr;
}
unsigned long long relayout_count() { return g_relayouts; }
void set_relayout_probe(void (*probe)(void*)) { g_relayout_probe = probe; }

void relayout(Item* it)
{
    ++g_relayouts;
    if (g_relayout_probe)
        g_relayout_probe(nullptr);''')])

edit('dil/app/dil_app_win32.cpp', [(
    '''    if (const char* f = getenv("DIL_FRAMES"))
        if (f[0] == '2')
            dil::set_want_probe(&want_probe);''',
    '''    if (const char* f = getenv("DIL_FRAMES"))
    {
        if (f[0] == '2')
            dil::set_want_probe(&want_probe);
        if (f[0] == '3')   // the same stacks, for relayout() instead
            dil::set_relayout_probe(&want_probe);
    }''')])
print('done')
