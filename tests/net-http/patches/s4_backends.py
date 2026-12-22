"""Enable_proxy_auth() where it does nothing (WinHTTP answers the
proxy itself; the no-backend desktop has nothing to answer with), the new
translation units in the builds, and the stub in the proxy suite."""

TAIL = """} // namespace backend
} // namespace net
} // namespace dil
"""

NOOP = """}} // namespace backend

// Nothing to install: {why}
void enable_proxy_auth() {{}}

}} // namespace net
}} // namespace dil
"""

for path, why in [('dil/net/dil_net_win32.cpp', 'WinHTTP answers a proxy itself (see perform()).'),
                  ('dil/net/dil_net_desktop.cpp', 'there is no backend here to answer a proxy with.')]:
    s = open(path, encoding='utf-8').read()
    if 'enable_proxy_auth' in s:
        continue
    assert s.rstrip().endswith(TAIL.rstrip()), path
    i = s.rstrip().rfind(TAIL.rstrip())
    s = s[:i] + NOOP.format(why=why)
    open(path, 'w', encoding='utf-8').write(s)
    print('patched', path)

p = 'tests/net-http/proxy_dtest.cpp'
s = open(p, encoding='utf-8').read()
old = 'bool log_enabled() { return false; }\nvoid log(const char*) {}\nbool reachability'
if 'enable_proxy_auth' not in s:
    s = s.replace('} // namespace backend\n} // namespace net\n} // namespace dil\n\nnamespace {\n\nconst int kOrigin',
                  '} // namespace backend\n\n// The test\'s backend always takes the proxy path; nothing to install.\n'
                  'void enable_proxy_auth() {}\n\n} // namespace net\n} // namespace dil\n\nnamespace {\n\nconst int kOrigin', 1)
    open(p, 'w', encoding='utf-8').write(s)
    print('patched', p)

p = 'dil/CMakeLists.txt'
s = open(p, encoding='utf-8').read()
if 'dil_net_proxyauth.cpp' not in s:
    old = '              "${DIL_ROOT}/net/dil_net_cache.cpp"\n'
    new = old + ('              # the plan: proxy authentication -- the credential store and\n'
                 '              # the 407 notice, and the answers Android needs DIL to give\n'
                 '              # itself: NTLMv2, and HTTP/1.1 over a socket with a CONNECT\n'
                 '              # tunnel. Reached only through set_proxy_credentials(),\n'
                 '              # on_proxy_auth_required(), proxy_login() and enable_proxy_auth().\n'
                 '              "${DIL_ROOT}/net/dil_net_proxyauth.cpp"\n'
                 '              "${DIL_ROOT}/net/dil_net_ntlm.cpp"\n'
                 '              "${DIL_ROOT}/net/dil_net_h1.cpp"\n')
    s = s.replace(old, new, 1)
    old = '                          "${DIL_ROOT}/net/dil_net_android.cpp"\n'
    new = old + '                          "${DIL_ROOT}/net/dil_net_socket_android.cpp"\n'
    s = s.replace(old, new, 1)
    open(p, 'w', encoding='utf-8').write(s)
    print('patched', p)

p = 'dil/preview/CMakeLists.txt'
s = open(p, encoding='utf-8').read()
if 'dil_net_proxyauth.cpp' not in s:
    old = '    "${DIL_DIR}/net/dil_net_cache.cpp"     # ...the HTTP cache, on disk\n'
    new = old + ('    "${DIL_DIR}/net/dil_net_proxyauth.cpp" # ...proxy credentials (WinHTTP answers the 407 here)\n'
                 '    "${DIL_DIR}/net/dil_net_ntlm.cpp"      # ...NTLM, which the phone answers itself\n'
                 '    "${DIL_DIR}/net/dil_net_h1.cpp"        # ...HTTP/1.1 over a stream, under WebSocket\n')
    s = s.replace(old, new, 1)
    open(p, 'w', encoding='utf-8').write(s)
    print('patched', p)
