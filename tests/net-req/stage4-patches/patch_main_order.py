# --extract-strings runs sema over the same .dil, so it needs the same catalog:
# a screen holding a Request would otherwise be told it is compiled against no
# .req file. Load it before the mode branches rather than after them.
import io
import sys

p = 'dil/compiler/dil_main.cpp'
s = io.open(p, encoding='utf-8').read()

old = '''    if (ns.empty())
        ns = "ui";

    if (!registry.empty())'''
new = '''    if (ns.empty())
        ns = "ui";

    // The requests a screen may name, loaded before the mode branches below:
    // --extract-strings runs the same sema over the same .dil, and a Request
    // element is resolved against this.
    dilc::ReqCatalog requests;
    if (!request_files.empty() &&
        !load_requests(request_files, request_ns.empty() ? "req" : request_ns, requests))
        return 1;
    sopt.requests = &requests;

    if (!registry.empty())'''
assert old in s, 'the mode branches moved'
s = s.replace(old, new, 1)

old = '''    // The requests this screen may name. Loaded before analysis, because a
    // `Request` element is checked against them where it is written.
    dilc::ReqCatalog requests;
    if (!request_files.empty() &&
        !load_requests(request_files, request_ns.empty() ? "req" : request_ns, requests))
        return 1;
    sopt.requests = &requests;

    std::vector<dilc::Info> infos;'''
new = '''    std::vector<dilc::Info> infos;'''
assert old in s, 'the later load moved'
s = s.replace(old, new, 1)

io.open(p, 'w', encoding='utf-8').write(s)
sys.stdout.write('patched ' + p + '\n')
