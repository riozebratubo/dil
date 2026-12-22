#!/usr/bin/env python3
"""One-time port of tests/net-http/ws_dtest.cpp to the libcurl backend (the output, ws_curl_dtest.cpp, is what is kept in
the tree): the suite's own stand-ins for the request backend, reachability and the WebSocket opener are cut out, so
dil_net_curl.cpp, dil_net_status_linux.cpp and dil_net_ws_curl.cpp answer instead -- the opener is then the real one,
over our sockets and libcurl's TLS -- and the three tests the WinHTTP build steps aside from run, since this opener
sends pings and checks frames as DIL's own framing does."""
import sys

s = open('tests/net-http/ws_dtest.cpp').read()

a = s.index('namespace {\nwinsock::Connector g_connector;\n}')
b = s.index('// Built with WS_WINHTTP')
c = s.index('namespace {', b)
s = s[:a] + '''// The request backend, reachability and the WebSocket opener are the Linux backend's own
// (dil_net_curl.cpp, dil_net_status_linux.cpp, dil_net_ws_curl.cpp); nothing is stubbed here.
#define NOT_ON_WINHTTP(why) (void)0

''' + s[c:]
s = s.replace('#include "winsock_connector.h"\n', '')
s = s.replace('// The connection is Winsock (winsock_connector.h) where Android\'s is\n// java.net.Socket; everything above the socket is the code the phone runs.',
              '// Linux: the connection is the one the app has -- our own sockets, TLS from libcurl -- through\n// dil_net_ws_curl.cpp, against the same servers.')
s = s.replace('.\\tools\\net2\\ws-test.ps1        (starts both servers itself)', 'tools/linux/net-tests/run.sh   (starts both servers itself)')
open('tools/linux/net-tests/ws_curl_dtest.cpp', 'w').write(
    '// tests/net-http/ws_dtest.cpp, generated for Linux by port_ws_test.py. See that script.\n' + s)
left = [l for l in s.split('\n') if 'winsock' in l or 'WS_WINHTTP' in l]
print('left over:', left)
sys.exit(1 if left else 0)
