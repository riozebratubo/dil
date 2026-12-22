import io

p = 'tests/net-req/req-unit-test.ps1'
s = io.open(p, encoding='utf-8').read()

old = "    (Join-Path $root 'dil\\net\\dil_net_req_map.cpp'),"
new = ("    (Join-Path $root 'dil\\net\\dil_net_req_map.cpp'),\n"
       "    (Join-Path $root 'dil\\net\\dil_net_req_json.cpp'),\n"
       "    (Join-Path $root 'dil\\json\\dil_json.cpp'),")
assert old in s
s = s.replace(old, new, 1)

old = '# The generated header, and tools\\dil-v13 for net_fake_backend.h.'
new = ('# The generated header, tools\\dil-v13 for net_fake_backend.h, and this\n'
       '# directory for req_test_types.h, which the .req\'s `native { }` includes.')
assert old in s
s = s.replace(old, new, 1)

old = '"/I$root /I$gen /I$root\\tools\\dil-v13 " +'
new = '"/I$root /I$gen /I$root\\tools\\dil-v13 /I$here " +'
assert old in s
s = s.replace(old, new, 1)

old = '''    forms, send_blocking(), build(), and the whole id-keyed API'''
if old in s:
    s = s.replace(old, old, 1)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('script patched')
