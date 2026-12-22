"""Stage 1 (P4): every backend's render() and render_to_rgba() runs
dil::run_before_render() first. Idempotent."""
import re
import sys

root = sys.argv[1]
files = ['dil_gl.cpp', 'dil_d3d11.cpp', 'dil_vulkan.cpp', 'dil_metal.mm']
sig = re.compile(r'^(void render\(const DrawList& dl, int fb_w, int fb_h\)|bool render_to_rgba\(const DrawList& dl, int w, int h, std::vector<uint8_t>& rgba\))\n\{\n', re.M)
for f in files:
    p = root + '/' + f
    s = open(p, encoding='utf-8', newline='').read()
    crlf = '\r\n' in s
    t = s.replace('\r\n', '\n')
    n = 0

    def rep(m):
        global n
        n += 1
        return m.group(0) + '    run_before_render();   // the atlas\'s pending rows (font::flush_uploads)\n'

    out = []
    pos = 0
    count = 0
    for m in sig.finditer(t):
        out.append(t[pos:m.end()])
        nxt = t[m.end():m.end() + 40]
        if 'run_before_render' not in nxt:
            out.append('    run_before_render();   // the atlas\'s pending rows (font::flush_uploads)\n')
            count += 1
        pos = m.end()
    out.append(t[pos:])
    t = ''.join(out)
    if crlf:
        t = t.replace('\n', '\r\n')
    open(p, 'w', encoding='utf-8', newline='').write(t)
    print(f, count, 'inserted')
