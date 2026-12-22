"""Register dil_net_cache.cpp in the library and the preview."""
p = 'dil/CMakeLists.txt'
s = open(p, encoding='utf-8').read()
old = '              "${DIL_ROOT}/net/dil_net_psl.cpp"\n'
new = old + ('              # the plan: the HTTP cache, installed by cache::enable()\n'
             '              # through a hook the core keeps -- no enable(), none of it.\n'
             '              "${DIL_ROOT}/net/dil_net_cache.cpp"\n')
if 'dil_net_cache.cpp' not in s:
    s = s.replace(old, new, 1)
    open(p, 'w', encoding='utf-8').write(s)
p = 'dil/preview/CMakeLists.txt'
s = open(p, encoding='utf-8').read()
old = '    "${DIL_DIR}/net/dil_net_psl.cpp"       # ...and the public suffix list it consults\n'
new = old + '    "${DIL_DIR}/net/dil_net_cache.cpp"     # ...the HTTP cache, on disk\n'
if 'dil_net_cache.cpp' not in s:
    s = s.replace(old, new, 1)
    open(p, 'w', encoding='utf-8').write(s)
print('ok')
