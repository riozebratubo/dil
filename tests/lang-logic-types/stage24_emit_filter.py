# DIL v2.4: emit only what the file declares itself.
#
# A file that imports another now carries the imported components, enums, structs
# and globals in its AST, because instantiating one has to know what it costs.
# They must not be emitted again here: each file's own run compiles its own, and
# this one includes their headers.
#
# One-off patch script, kept per the project's artifacts policy. Every anchor is
# checked before anything is written.
import io
import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PATH = os.path.join(ROOT, 'dil', 'compiler', 'dil_emit.cpp')

NL = chr(92) + 'n'   # a literal backslash-n, as it appears inside a C++ string

PAIRS = [
    ('        for (const StructDecl& s : f_.structs)' + chr(10) +
     '            o << "struct " << s.name << ";' + NL + '";',
     '        for (const StructDecl* s : own_structs_)' + chr(10) +
     '            o << "struct " << s->name << ";' + NL + '";'),

    ('        for (const GlobalDecl& g : f_.globals)' + chr(10) +
     '        {' + chr(10) +
     '            o << "' + NL + '// global "',
     '        for (const GlobalDecl* gp : own_globals_)' + chr(10) +
     '        {' + chr(10) +
     '            const GlobalDecl& g = *gp;' + chr(10) +
     '            o << "' + NL + '// global "'),

    ('        for (const GlobalDecl& g : f_.globals)' + chr(10) +
     '        {' + chr(10) +
     '            o << "' + NL + '";',
     '        for (const GlobalDecl* gp : own_globals_)' + chr(10) +
     '        {' + chr(10) +
     '            const GlobalDecl& g = *gp;' + chr(10) +
     '            o << "' + NL + '";'),

    ('        if (f_.globals.empty())' + chr(10) +
     '            return;' + chr(10) +
     '        o << "' + NL + '#ifdef DIL_PREVIEW' + NL + '"',
     '        if (own_globals_.empty())' + chr(10) +
     '            return;' + chr(10) +
     '        o << "' + NL + '#ifdef DIL_PREVIEW' + NL + '"'),

    ('        if (f_.globals.empty())' + chr(10) +
     '            return;' + chr(10) + chr(10) +
     '        o << "' + NL + '#ifdef DIL_PREVIEW' + NL + 'namespace {' + NL + 'namespace dil_globals_r {' + NL + '";',
     '        if (own_globals_.empty())' + chr(10) +
     '            return;' + chr(10) + chr(10) +
     '        o << "' + NL + '#ifdef DIL_PREVIEW' + NL + 'namespace {' + NL + 'namespace dil_globals_r {' + NL + '";'),

    ('        for (const GlobalDecl& g : f_.globals)' + chr(10) +
     '        {' + chr(10) +
     '            for (const PropDecl& p : g.props)' + chr(10) +
     '            {' + chr(10) +
     '                o << "' + NL + 'dil::Value get_"',
     '        for (const GlobalDecl* gp : own_globals_)' + chr(10) +
     '        {' + chr(10) +
     '            const GlobalDecl& g = *gp;' + chr(10) +
     '            for (const PropDecl& p : g.props)' + chr(10) +
     '            {' + chr(10) +
     '                o << "' + NL + 'dil::Value get_"'),

    ('        for (const GlobalDecl& g : f_.globals)' + chr(10) +
     '            o << "    { " << cxx_string(g.name) << ", k" << g.name << ", " << g.props.size() << " },' + NL + '";',
     '        for (const GlobalDecl* g : own_globals_)' + chr(10) +
     '            o << "    { " << cxx_string(g->name) << ", k" << g->name << ", " << g->props.size() << " },' + NL + '";'),

    ('             "    count = " << f_.globals.size() << ";' + NL + '"',
     '             "    count = " << own_globals_.size() << ";' + NL + '"'),
]


def main():
    raw = io.open(PATH, encoding='utf-8', newline='').read()
    crlf = chr(13) + chr(10) in raw
    s = raw.replace(chr(13) + chr(10), chr(10))

    for old, _ in PAIRS:
        n = s.count(old)
        assert n == 1, 'anchor found %d times: %r' % (n, old.split(chr(10))[0][:70])

    for old, new in PAIRS:
        s = s.replace(old, new)

    if crlf:
        s = s.replace(chr(10), chr(13) + chr(10))
    io.open(PATH, 'w', encoding='utf-8', newline='').write(s)
    print('patched', os.path.relpath(PATH, ROOT), '-', len(PAIRS), 'sites')


main()
