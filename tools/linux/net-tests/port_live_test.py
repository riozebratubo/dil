#!/usr/bin/env python3
"""One-time port of tests/net-core/net_win32_dtest.cpp to Linux (the output, net_curl_live_dtest.cpp, is what is kept
in the tree; this records what was changed): windows.h's GetTickCount/Sleep/_stat64/DeleteFileA/GetTempPathA become
their POSIX and std::chrono counterparts, backslashes in paths become slashes, and the two PEM paths come from the
environment."""
import re
import sys

src = open('tests/net-core/net_win32_dtest.cpp').read()
s = src

head_end = s.index('#include "dil/net/dil_net.h"')
s = '''// tests/net-core/net_win32_dtest.cpp for Linux: the same checks, against the libcurl
// backend (dil_net_curl.cpp) and the Linux reachability (dil_net_status_linux.cpp), over the real internet.
//
// Needs the internet: httpbin.org and speed.cloudflare.com. Every case skips itself, through SKIP(), when
// Net::smoke could not reach httpbin.org -- so offline this suite reports skips, not failures. The two
// custom-CA cases read DIL_TEST_CA_RIGHT / DIL_TEST_CA_WRONG (PEM paths run.sh writes from a TLS handshake
// with httpbin.org and with another root on this machine).
//
//   tools/linux/net-tests/run.sh --live
//
// Global state, and why registration order matters here too: see net_win32_dtest.cpp. Do not pass -shuffle.

''' + s[head_end:]

s = s.replace('#include <windows.h>\n\n#include <sys/stat.h>\n',
              '#include <sys/stat.h>\n#include <unistd.h>\n\n#include <chrono>\n#include <thread>\n')
s = s.replace('''    const DWORD started = GetTickCount();
    while (!done)
    {
        dil::run_frame_tasks();
        Sleep(2);
        if (GetTickCount() - started > 120000)''', '''    const auto started = std::chrono::steady_clock::now();
    while (!done)
    {
        dil::run_frame_tasks();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (std::chrono::steady_clock::now() - started > std::chrono::seconds(120))''')
s = s.replace('''    struct _stat64 st;
    if (_stat64(path.c_str(), &st) != 0)
        return -1;''', '''    struct stat st;
    if (stat(path.c_str(), &st) != 0)
        return -1;''')
s = s.replace('''std::string work_dir()
{
    char dir[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, dir);
    return std::string(dir);
}''', '''std::string work_dir()
{
    const char* d = getenv("DIL_TEST_SCRATCH");
    return d && *d ? std::string(d) : std::string("/tmp");
}''')
for name in ('down.bin', 'cancelled.bin', 'up.txt', 'part.txt'):
    s = s.replace('"\\\\' + name + '"', '"/' + name + '"')
s = re.sub(r'DeleteFileA\(([^;]*)\.c_str\(\)\);', r'unlink(\1.c_str());', s)
s = s.replace('read_file("build\\\\net-win32-dtest\\\\ca-right.pem")',
              'read_file(getenv("DIL_TEST_CA_RIGHT") ? getenv("DIL_TEST_CA_RIGHT") : "")')
s = s.replace('read_file("build\\\\net-win32-dtest\\\\ca-wrong.pem")',
              'read_file(getenv("DIL_TEST_CA_WRONG") ? getenv("DIL_TEST_CA_WRONG") : "")')
s = s.replace('SKIP("a custom CA (no PEM files were found)")', 'SKIP("a custom CA (no PEM files: run.sh --live writes them)")')
s = s.replace('the Network List Manager answered', 'the reachability backend answered')
s = s.replace('which WinHTTP does not\n    // do on its own and dil_net_win32.cpp frames itself.', 'which curl frames itself.')
s = s.replace('''// A proxy nothing is listening behind: the request must stop at the proxy
// rather than quietly going direct. Setting WINHTTP_OPTION_PROXY on a request
// handle does not do it -- the session's automatic proxy lookup wins -- so a
// request that names one gets a session of its own; this is what says so.''',
              '''// A proxy nothing is listening behind: the request must stop at the proxy
// rather than quietly going direct.''')
s = s.replace('''    // Second 2026-09-23 review: the check now runs in the SENDING_REQUEST
    // callback, before the headers go out. A POST with a body and headers of
    // its own takes that path end to end, right pin and wrong.''',
              '''    // The check runs inside the handshake, before the headers go out. A POST with a body and headers of its
    // own takes that path end to end, right pin and wrong.''')
open('tools/linux/net-tests/net_curl_live_dtest.cpp', 'w').write(s)
left = [l for l in s.split('\n') if re.search(r'MAX_PATH|Sleep\(|DWORD|\\\\', l)]
print('left over:', left)
sys.exit(1 if left else 0)
