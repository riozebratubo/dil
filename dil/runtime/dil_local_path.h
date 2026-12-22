// DIL - a `file://` URL as the local path it names. Header-only, so a module
// that reads one (dil::audio's decoders, built without the runtime in its own
// tests) needs nothing more linked.
#pragma once

#include <stdio.h>

#include <string>

#if defined(_WIN32)
#include <share.h>   // _SH_DENYNO
// Declared rather than <windows.h>, whose macros the runtime headers do not survive.
extern "C" __declspec(dllimport) int __stdcall MultiByteToWideChar(unsigned int, unsigned long,
                                                                    const char*, int, wchar_t*, int);
#endif

namespace dil {

// fopen() of a UTF-8 path on every platform. On Windows fopen() reads the bytes
// in the ANSI code page, so a path under a non-ASCII user name -- files_dir(),
// the per-user fonts folder -- named some other file (review 2026-11-04d).
inline FILE* open_local(const std::string& path, const char* mode)
{
#if defined(_WIN32)
    auto wide = [](const char* s) {
        const int    n = MultiByteToWideChar(65001u /* CP_UTF8 */, 0, s, -1, nullptr, 0);
        std::wstring w(n > 0 ? (size_t)n : 1, L' ');
        if (n > 0)
            MultiByteToWideChar(65001u, 0, s, -1, &w[0], n);
        w.resize(w.size() - 1);   // the terminator the count included
        return w;
    };
    // _wfsopen with _SH_DENYNO is _wfopen's sharing, without its deprecation warning.
    return _wfsopen(wide(path.c_str()).c_str(), wide(mode).c_str(), _SH_DENYNO);
#else
    return fopen(path.c_str(), mode);
#endif
}

// remove() of a UTF-8 path, the same way. 0 when it was removed.
inline int remove_local(const std::string& path)
{
#if defined(_WIN32)
    const int    n = MultiByteToWideChar(65001u, 0, path.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? (size_t)n : 1, L' ');
    if (n > 0)
        MultiByteToWideChar(65001u, 0, path.c_str(), -1, &w[0], n);
    w.resize(w.size() - 1);
    return _wremove(w.c_str());
#else
    return remove(path.c_str());
#endif
}

// Percent-escapes undone, file://localhost/ read as file:///, and on Windows
// the slash before a drive letter dropped (file:///C:/x is C:/x). Anything
// that is not a file URL comes back as it is. What every property taking "a
// URL or a path" reads: Image and Audio sources, AudioRecorder.outputLocation,
// Clipboard.saveImage/setImage/setFiles.
// s from `from` on, each %XX of two hex digits made the byte it names. A '%'
// not followed by two hex digits stays as it is: strtol() over the two bytes
// after it, which every file: URL reader once did, made "%zz" a NUL and "%4z"
// a 0x04, and took a sign or a space as part of the number (review
// 2026-11-08). What a URL's path, or a text/uri-list line, means.
inline std::string percent_decoded(const std::string& s, size_t from = 0)
{
    auto hex = [](char c) -> int {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
             : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    };
    std::string out;
    out.reserve(s.size() > from ? s.size() - from : 0);
    for (size_t i = from; i < s.size(); ++i)
    {
        if (s[i] == '%' && i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0)
        {
            out += (char)(hex(s[i + 1]) * 16 + hex(s[i + 2]));
            i += 2;
        }
        else
            out += s[i];
    }
    return out;
}

inline std::string local_path_of(const std::string& s)
{
    if (s.compare(0, 7, "file://") != 0)
        return s;
    // file://localhost/path names this machine; any other "host" is kept as
    // the path's start, so the file://C:/x some code writes still reads.
    const size_t at   = s.compare(7, 10, "localhost/") == 0 ? 16 : 7;
    std::string  path = percent_decoded(s, at);
#if defined(_WIN32)
    // file:///C:/x -> C:/x
    if (path.size() >= 3 && path[0] == '/' && path[2] == ':')
        path.erase(0, 1);
#endif
    return path;
}

} // namespace dil
