# Puts tests/net-req/stage5/req_section.md into dil/README.md as
# "## Declared requests: .req", before "## Bluetooth", and takes out the old
# "### In a `.req`" subsection of Networking, whose content the new section
# carries. Run once from the repo root.
p = 'dil/README.md'
s = open(p, encoding='utf-8', newline='').read()
nl = '\r\n' if '\r\n' in s else '\n'
section = open('tests/net-req/stage5/req_section.md', encoding='utf-8').read().replace('\n', nl)

old_start = s.index('### In a `.req`' + nl)
old_end = s.index('### What the network is doing' + nl, old_start)
s = s[:old_start] + s[old_end:]

intro_old = ('`samples/fetch` is the worked example: five pages over the whole of this' + nl +
             'section, running the same code on the phone and in the preview.' + nl)
intro_new = (intro_old + nl +
             'Requests can also be declared rather than written: a `.req` file is compiled' + nl +
             'into a class per request over this API, and a `.dil` sends one with a' + nl +
             '`Request` element -- see [Declared requests](#declared-requests-req).' + nl)
assert intro_old in s
s = s.replace(intro_old, intro_new, 1)

at = s.index(nl + '## Bluetooth' + nl) + len(nl)
s = s[:at] + section + s[at:]
open(p, 'w', encoding='utf-8', newline='').write(s)
print('spliced')
