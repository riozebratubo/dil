"""Register dil_net_psl.cpp in the library and the preview."""
p = 'dil/CMakeLists.txt'
s = open(p, encoding='utf-8').read()
old = '              "${DIL_ROOT}/net/dil_net_cookies.cpp"\n'
new = old + ('              # the plan: the public suffix list, named only by the\n'
             '              # jar above (and inflated with the runtime\'s dil_inflate.cpp).\n'
             '              "${DIL_ROOT}/net/dil_net_psl.cpp"\n')
if 'dil_net_psl.cpp' not in s:
    s = s.replace(old, new, 1)
    open(p, 'w', encoding='utf-8').write(s)
p = 'dil/preview/CMakeLists.txt'
s = open(p, encoding='utf-8').read()
old = '    "${DIL_DIR}/net/dil_net_cookies.cpp"   # ...the cookie jar, the same one the phone has\n'
new = old + '    "${DIL_DIR}/net/dil_net_psl.cpp"       # ...and the public suffix list it consults\n'
if 'dil_net_psl.cpp' not in s:
    s = s.replace(old, new, 1)
    open(p, 'w', encoding='utf-8').write(s)
print('ok')
