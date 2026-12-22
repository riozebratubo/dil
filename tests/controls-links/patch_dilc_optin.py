"""Dilc's opt-in hint and the LSP learn LINKS / SHARE_IN ->
--module inbound. Kept as the record of the edit; run once from the repo root."""
import sys

def patch(path, pairs):
    s = open(path, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for a, b in pairs:
        a = a.replace('\n', nl)
        b = b.replace('\n', nl)
        if s.count(a) != 1:
            sys.exit(f'{path}: {s.count(a)} matches for {a[:70]!r}')
        s = s.replace(a, b)
    open(path, 'w', encoding='utf-8', newline='').write(s)

patch('dil/compiler/dil_sema.cpp', [
('''    for (const char* k : kAudio)
        if (kind == k)
            return "AUDIO";
    return nullptr;
}''', '''    for (const char* k : kAudio)
        if (kind == k)
            return "AUDIO";
    if (kind == "Inbound")
        return "LINKS or SHARE_IN";
    return nullptr;
}'''),
('''std::string opt_in_module(const char* keyword)
{
    std::string m = keyword;''', '''std::string opt_in_module(const char* keyword)
{
    if (std::string(keyword) == "LINKS or SHARE_IN")
        return "inbound";
    std::string m = keyword;'''),
])

patch('dil/compiler/dil_lsp.cpp', [
('''    bool                     audio      = false;   // AUDIO: --module audio
''', '''    bool                     audio      = false;   // AUDIO: --module audio
    bool                     inbound    = false;   // LINKS / SHARE_IN: --module inbound
'''),
('''                                                    "AUDIO" };''', '''                                                    "AUDIO", "LINKS", "SHARE_IN" };'''),
('''                    if (a == "AUDIO")
                        cfg.audio = true;''', '''                    if (a == "AUDIO")
                        cfg.audio = true;
                    if (a == "LINKS" || a == "SHARE_IN")
                        cfg.inbound = true;'''),
])
print('patched')
