"""The WebSocket translation units, per platform."""
p = 'dil/CMakeLists.txt'
s = open(p, encoding='utf-8').read()
if 'dil_net_ws.cpp' not in s:
    old = '              "${DIL_ROOT}/net/dil_net_h1.cpp"\n'
    new = old + ('              # the plan: WebSocket. The core and DIL\'s own framing are\n'
                 '              # portable; which connection is under them is per platform,\n'
                 '              # below. An app that never names ws:: links none of it.\n'
                 '              "${DIL_ROOT}/net/dil_net_ws.cpp"\n'
                 '              "${DIL_ROOT}/net/dil_net_ws_frame.cpp"\n'
                 '              "${DIL_ROOT}/net/dil_net_ws_stream.cpp"\n')
    s = s.replace(old, new, 1)
    old = '                          "${DIL_ROOT}/net/dil_net_socket_android.cpp"\n'
    new = old + '                          "${DIL_ROOT}/net/dil_net_ws_android.cpp"\n'
    s = s.replace(old, new, 1)
    old = ('                              "${DIL_ROOT}/net/dil_net_win32.cpp"\n'
           '                              "${DIL_ROOT}/net/dil_net_status_win32.cpp")\n')
    new = ('                              "${DIL_ROOT}/net/dil_net_win32.cpp"\n'
           '                              "${DIL_ROOT}/net/dil_net_status_win32.cpp"\n'
           '                              "${DIL_ROOT}/net/dil_net_ws_win32.cpp")\n')
    assert old in s
    s = s.replace(old, new, 1)
    old = '            list(APPEND _srcs "${DIL_ROOT}/net/dil_net_desktop.cpp")\n'
    new = '            list(APPEND _srcs "${DIL_ROOT}/net/dil_net_desktop.cpp"\n                              "${DIL_ROOT}/net/dil_net_ws_none.cpp")\n'
    assert old in s
    s = s.replace(old, new, 1)
    open(p, 'w', encoding='utf-8').write(s)
    print('patched', p)

p = 'dil/preview/CMakeLists.txt'
s = open(p, encoding='utf-8').read()
if 'dil_net_ws.cpp' not in s:
    old = '    "${DIL_DIR}/net/dil_net_h1.cpp"        # ...HTTP/1.1 over a stream, under WebSocket\n'
    new = old + ('    "${DIL_DIR}/net/dil_net_ws.cpp"        # ...WebSocket: the handle, the threads, the events\n'
                 '    "${DIL_DIR}/net/dil_net_ws_win32.cpp"  # ...over WinHTTP\'s own WebSocket\n')
    s = s.replace(old, new, 1)
    open(p, 'w', encoding='utf-8').write(s)
    print('patched', p)
