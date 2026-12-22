// Dil/platform/dil_clipboard_win32.cpp against the real
// Windows clipboard. It replaces what the clipboard holds, so it runs only
// when that is plain text or nothing, and puts the text back at the end.
//
//   .\tests\controls-links\clipboard-win-probe.ps1

#include "dil/runtime/dil_clipboard_rich.h"
#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_png.h"

#include <windows.h>

#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

namespace {

int g_fail = 0;
#define CHECK(c)                                                    \
    do                                                              \
    {                                                               \
        if (!(c))                                                   \
        {                                                           \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c);     \
            ++g_fail;                                               \
        }                                                           \
        else                                                        \
            printf("ok   %s\n", #c);                                \
    } while (0)

bool only_text_or_nothing()
{
    if (!::OpenClipboard(nullptr))
        return false;
    bool ok = true;
    for (UINT f = 0; (f = ::EnumClipboardFormats(f)) != 0;)
        if (f != CF_TEXT && f != CF_UNICODETEXT && f != CF_OEMTEXT && f != CF_LOCALE)
            ok = false;
    ::CloseClipboard();
    return ok;
}

std::wstring get_text()
{
    std::wstring t;
    if (!::OpenClipboard(nullptr))
        return t;
    if (HANDLE h = ::GetClipboardData(CF_UNICODETEXT))
        if (const wchar_t* p = (const wchar_t*)::GlobalLock(h))
        {
            t = p;
            ::GlobalUnlock(h);
        }
    ::CloseClipboard();
    return t;
}

void put_text(const std::wstring& t)
{
    if (!::OpenClipboard(nullptr))
        return;
    ::EmptyClipboard();
    if (!t.empty())
    {
        HGLOBAL g = ::GlobalAlloc(GMEM_MOVEABLE, (t.size() + 1) * sizeof(wchar_t));
        memcpy(::GlobalLock(g), t.c_str(), (t.size() + 1) * sizeof(wchar_t));
        ::GlobalUnlock(g);
        ::SetClipboardData(CF_UNICODETEXT, g);
    }
    ::CloseClipboard();
}

} // namespace

int main()
{
    if (!only_text_or_nothing())
    {
        printf("SKIP the clipboard holds more than text (a picture, files?); not replacing it\n");
        return 0;
    }
    const std::wstring saved = get_text();

    const uint8_t px[2 * 2 * 4] = { 255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 255, 9, 8, 7, 255 };
    char tmp[MAX_PATH];
    ::GetTempPathA(MAX_PATH, tmp);
    const std::string dir = std::string(tmp) + "dil-clip-probe";
    ::CreateDirectoryA(dir.c_str(), nullptr);
    const std::string src = dir + "\\src.png";
    dil::write_image_file(src, px, 2, 2);
    std::vector<uint8_t> file;
    {
        FILE* f = fopen(src.c_str(), "rb");
        uint8_t b[4096];
        for (size_t n; f && (n = fread(b, 1, sizeof b, f)) > 0;)
            file.insert(file.end(), b, b + n);
        if (f)
            fclose(f);
    }
    std::vector<uint8_t> pixels(px, px + sizeof px);

    namespace clip = dil::platform::clip;
    CHECK(clip::write_image(src, file, pixels, 2, 2));
    CHECK(clip::has_image());
    CHECK(::IsClipboardFormatAvailable(CF_DIBV5));
    CHECK(::IsClipboardFormatAvailable(CF_DIB));   // Windows synthesizes it from the V5
    std::vector<uint8_t> got;
    bool rgba = true;
    int  w = 0, h = 0;
    CHECK(clip::read_image(got, rgba, w, h));
    CHECK(!rgba && got == file);   // the "PNG" format, as written

    // Only the DIB: what a screenshot tool puts.
    {
        ::OpenClipboard(nullptr);
        std::vector<uint8_t> dib;
        if (HANDLE hd = ::GetClipboardData(CF_DIBV5))
        {
            const uint8_t* p = (const uint8_t*)::GlobalLock(hd);
            dib.assign(p, p + ::GlobalSize(hd));
            ::GlobalUnlock(hd);
        }
        ::EmptyClipboard();
        HGLOBAL g = ::GlobalAlloc(GMEM_MOVEABLE, dib.size());
        memcpy(::GlobalLock(g), dib.data(), dib.size());
        ::GlobalUnlock(g);
        ::SetClipboardData(CF_DIBV5, g);
        ::CloseClipboard();
    }
    got.clear();
    CHECK(clip::read_image(got, rgba, w, h));
    CHECK(rgba && w == 2 && h == 2 && got.size() == 16);
    CHECK(got.size() == 16 && memcmp(got.data(), px, 16) == 0);

    std::vector<std::string> files;
    CHECK(clip::write_files({ src, dir + "\\other name.txt" }));
    CHECK(clip::read_files(files));
    CHECK(files.size() == 2 && files[0] == src && files[1] == dir + "\\other name.txt");
    CHECK(!clip::has_image());

    // A path longer than the fixed 1040-character buffer write_files() had
    // (review 2026-11-05f): GetFullPathNameW answered the size it needed, the
    // empty buffer went in, and its nul ended the list -- the file after it
    // was lost. Neither has to exist for a full path to be made of it.
    std::string deep = dir;
    while (deep.size() < 1200)
        deep += "\\a-folder-name-that-goes-on";
    deep += "\\far.txt";
    files.clear();
    CHECK(clip::write_files({ deep, src }));
    CHECK(clip::read_files(files));
    CHECK(files.size() == 2 && files[0] == deep && files[1] == src);

    put_text(saved);
    printf("%s (%d failed); the clipboard's text is back\n", g_fail ? "FAILED" : "passed", g_fail);
    return g_fail ? 1 : 0;
}
