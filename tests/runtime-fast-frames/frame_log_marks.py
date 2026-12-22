# One-off edit (2026-10-20): the Windows frame log also counts relayout()
# calls and content_revision() bumps a second (dil::relayout_count()), to see
# what keeps a list's copies "changed". Run once from the repo root.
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
    '''// `it`'s size may have changed: it, and everything holding it, are measured
// and arranged again at the next layout pass.
void relayout(Item* it);''',
    '''// `it`'s size may have changed: it, and everything holding it, are measured
// and arranged again at the next layout pass.
void relayout(Item* it);
// How many relayout() calls since the process started: a frame log's.
unsigned long long relayout_count();''')])

edit('dil/runtime/dil_item.cpp', [(
    '''void relayout(Item* it)
{''', '''namespace {
unsigned long long g_relayouts = 0;
}
unsigned long long relayout_count() { return g_relayouts; }

void relayout(Item* it)
{
    ++g_relayouts;''')])

edit('dil/app/dil_app_win32.cpp', [
    ('''    dil::PaintCacheCounters seen{};   // the counters at the last line''',
     '''    dil::PaintCacheCounters seen{};   // the counters at the last line
    unsigned long long      seen_relayouts = 0;
    unsigned                seen_content   = 0;'''),
    ('''        seen = pc;''', '''        seen = pc;
        if (built || fast || shown || skipped)
            dil::log_info("dilframe", "marks: relayout %llu, content revisions %u",
                          dil::relayout_count() - seen_relayouts, dil::content_revision() - seen_content);
        seen_relayouts = dil::relayout_count();
        seen_content   = dil::content_revision();'''),
    ('''        const dil::PaintCacheCounters keep = seen;
        *this = FrameLog{};
        seen   = keep;''', '''        const dil::PaintCacheCounters keep = seen;
        const unsigned long long      kr   = seen_relayouts;
        const unsigned                kc   = seen_content;
        *this = FrameLog{};
        seen           = keep;
        seen_relayouts = kr;
        seen_content   = kc;'''),
])
print('done')
