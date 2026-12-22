// dil::net on Windows, inside: what dil_net_win32.cpp shares with the WinHTTP
// WebSocket (dil_net_ws_win32.cpp) -- the one session per proxy, the TLS check
// made before a header goes out, and the error text. Not part of the API.
#pragma once

#include "dil/net/dil_net.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <winhttp.h>

#include <string>

namespace dil {
namespace net {
namespace backend {
namespace win32 {

// The asynchronous session for this proxy ("" = the system's), made once.
HINTERNET session(const std::string& proxy);

// Pins and a CA of the request's own, against the connection WinHTTP just
// made: false (with `why`) refuses it. `out` gets the peer's pins.
bool check_tls(HINTERNET request, const Request& r, Response& out, std::string& why);

Error        classify(DWORD code);
std::string  message_for(DWORD code, const char* doing);
std::string  secure_text(DWORD flags);
std::wstring widen(const std::string& s);
std::string  narrow(const wchar_t* s, size_t len);
void         parse_headers(const std::wstring& raw, Headers& out);
std::wstring query_header(HINTERNET request, DWORD what);

} // namespace win32
} // namespace backend
} // namespace net
} // namespace dil
