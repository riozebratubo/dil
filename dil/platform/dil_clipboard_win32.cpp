// The clipboard beyond text on Windows -- the platform half
// of dil/runtime/dil_clipboard_rich.h.
//
// A picture is offered as "PNG" (what browsers and Office put and read, alpha
// kept) and CF_DIBV5 (what everything reads); read back from "PNG" first, then
// CF_DIBV5 / CF_DIB. Files are CF_HDROP, as Explorer's Copy puts them.

#include "dil/runtime/dil_clipboard_rich.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

namespace dil {
namespace platform {
namespace clip {
namespace {

UINT png_format()
{
    static const UINT f = ::RegisterClipboardFormatW(L"PNG");
    return f;
}

std::wstring widen(const std::string& s)
{
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    if (n > 0)
        ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow(const wchar_t* w, int n)
{
    const int len = ::WideCharToMultiByte(CP_UTF8, 0, w, n, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)(len > 0 ? len : 0), '\0');
    if (len > 0)
        ::WideCharToMultiByte(CP_UTF8, 0, w, n, &s[0], len, nullptr, nullptr);
    return s;
}

// The clipboard, held open for the life of this object; another program may
// have it this instant, so a few tries.
struct Open
{
    bool ok = false;
    Open()
    {
        for (int i = 0; i < 10 && !ok; ++i)
        {
            ok = ::OpenClipboard(nullptr) != 0;
            if (!ok)
                ::Sleep(10);
        }
    }
    ~Open()
    {
        if (ok)
            ::CloseClipboard();
    }
};

HGLOBAL global_of(const void* data, size_t size)
{
    // Never 0 bytes: a 0-byte moveable block is allocated discarded, and its
    // lock is null. (That one byte is a zero.)
    HGLOBAL h = ::GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size ? size : 1);
    if (!h)
        return nullptr;
    void* p = ::GlobalLock(h);
    if (!p)
    {
        ::GlobalFree(h);
        return nullptr;
    }
    if (size)
        memcpy(p, data, size);
    ::GlobalUnlock(h);
    return h;
}

// A DIB (BITMAPINFOHEADER or BITMAPV5HEADER, 24 or 32 bits, bottom-up or
// top-down, BI_RGB or BI_BITFIELDS) into straight RGBA.
uint32_t le32(const uint8_t* p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// One channel of a BI_BITFIELDS pixel: the bits `mask` picks, as 0..255.
struct Channel
{
    uint32_t mask = 0;
    int      shift = 0, bits = 0;

    explicit Channel(uint32_t m) : mask(m)
    {
        if (!m)
            return;
        while (!((m >> shift) & 1u))
            ++shift;
        while (shift + bits < 32 && ((m >> (shift + bits)) & 1u))
            ++bits;
    }
    uint8_t of(uint32_t px) const
    {
        if (!bits)
            return 0;
        const uint32_t v = (px & mask) >> shift;
        if (bits >= 8)
            return (uint8_t)(v >> (bits - 8));
        return (uint8_t)(v * 255u / ((1u << bits) - 1u));
    }
};

bool dib_to_rgba(const uint8_t* p, size_t size, std::vector<uint8_t>& out, int& w, int& h)
{
    if (size < sizeof(BITMAPINFOHEADER))
        return false;
    BITMAPINFOHEADER bi;
    memcpy(&bi, p, sizeof bi);   // the clipboard's block need not be aligned for it
    // A header of a size no BITMAP*HEADER has, or longer than the block,
    // is not one: its size is where the pixels are found from.
    if (bi.biSize < sizeof(BITMAPINFOHEADER) || bi.biSize > size)
        return false;
    if (bi.biBitCount != 32 && bi.biBitCount != 24)
        return false;
    if (bi.biCompression != BI_RGB && bi.biCompression != BI_BITFIELDS)
        return false;
    if (bi.biCompression == BI_BITFIELDS && bi.biBitCount != 32)
        return false;   // BITFIELDS is 16 or 32 bits; a 24-bit one is malformed
    if (bi.biWidth <= 0 || bi.biHeight == 0 || bi.biHeight == INT_MIN)
        return false;   // -INT_MIN has no int
    w = bi.biWidth;
    const bool top_down = bi.biHeight < 0;
    h = top_down ? -bi.biHeight : bi.biHeight;

    // Where the pixels start: after the header, the masks a plain header has
    // after it, and the colour table a 24- or 32-bit DIB may still carry
    // (biClrUsed entries, "to optimize the palette"; it was read as pixels).
    size_t off = bi.biSize;
    uint32_t rm = 0x00FF0000u, gm = 0x0000FF00u, bm = 0x000000FFu, am = 0xFF000000u;
    if (bi.biCompression == BI_BITFIELDS)
    {
        if (bi.biSize == sizeof(BITMAPINFOHEADER))
        {
            if (size - off < 12)
                return false;
            rm = le32(p + off), gm = le32(p + off + 4), bm = le32(p + off + 8);
            off += 12;
        }
        else
        {
            // V2 and later headers hold the masks themselves, from offset 40;
            // V3 and later an alpha mask too.
            if (bi.biSize < 52)
                return false;
            rm = le32(p + 40), gm = le32(p + 44), bm = le32(p + 48);
        }
        am = bi.biSize >= 56 ? le32(p + 52) : 0;
    }
    if (bi.biClrUsed > (size - off) / 4)
        return false;
    off += (size_t)bi.biClrUsed * 4;

    const size_t stride = ((size_t)w * bi.biBitCount / 8 + 3) & ~(size_t)3;
    // Checked by division: stride * h can pass 2^64 for a header that lies.
    if (stride > (size - off) / (size_t)h)
        return false;
    out.assign((size_t)w * (size_t)h * 4, 0);

    const Channel r(rm), g(gm), b(bm), a(am);
    const int bpp = bi.biBitCount / 8;
    auto pixel = [&](const uint8_t* s) -> uint32_t {
        return bpp == 4 ? le32(s) : ((uint32_t)s[0] | ((uint32_t)s[1] << 8) | ((uint32_t)s[2] << 16));
    };
    // 32-bit pixels with an alpha of 0 everywhere are a DIB that never set it:
    // opaque, not invisible.
    bool any_alpha = false;
    if (bpp == 4 && a.bits)
        for (int y = 0; y < h && !any_alpha; ++y)
            for (int x = 0; x < w; ++x)
                if (a.of(pixel(p + off + (size_t)y * stride + (size_t)x * 4)))
                {
                    any_alpha = true;
                    break;
                }
    for (int y = 0; y < h; ++y)
    {
        const uint8_t* row = p + off + stride * (size_t)(top_down ? y : h - 1 - y);
        uint8_t*       o   = &out[(size_t)y * (size_t)w * 4];
        for (int x = 0; x < w; ++x)
        {
            const uint32_t px = pixel(row + (size_t)x * (size_t)bpp);
            o[x * 4 + 0] = r.of(px);
            o[x * 4 + 1] = g.of(px);
            o[x * 4 + 2] = b.of(px);
            o[x * 4 + 3] = any_alpha ? a.of(px) : 255;
        }
    }
    return true;
}

} // namespace

bool has_image()
{
    return ::IsClipboardFormatAvailable(png_format()) || ::IsClipboardFormatAvailable(CF_DIBV5) ||
           ::IsClipboardFormatAvailable(CF_DIB);
}

bool read_image(std::vector<uint8_t>& bytes, bool& rgba, int& w, int& h)
{
    Open o;
    if (!o.ok)
        return false;
    if (HANDLE hp = ::GetClipboardData(png_format()))
    {
        const size_t n = ::GlobalSize(hp);
        if (const void* p = ::GlobalLock(hp))
        {
            bytes.assign((const uint8_t*)p, (const uint8_t*)p + n);
            ::GlobalUnlock(hp);
            rgba = false;
            return !bytes.empty();
        }
    }
    for (UINT f : { (UINT)CF_DIBV5, (UINT)CF_DIB })
        if (HANDLE hd = ::GetClipboardData(f))
        {
            const size_t n = ::GlobalSize(hd);
            const uint8_t* p = (const uint8_t*)::GlobalLock(hd);
            const bool ok = p && dib_to_rgba(p, n, bytes, w, h);
            if (p)
                ::GlobalUnlock(hd);
            if (ok)
            {
                rgba = true;
                return true;
            }
        }
    return false;
}

bool write_image(const std::string&, const std::vector<uint8_t>& file, const std::vector<uint8_t>& pixels, int w, int h)
{
    // CF_DIBV5, top-down 32-bit BGRA with its alpha.
    BITMAPV5HEADER bh{};
    bh.bV5Size        = sizeof bh;
    bh.bV5Width       = w;
    bh.bV5Height      = -h;
    bh.bV5Planes      = 1;
    bh.bV5BitCount    = 32;
    bh.bV5Compression = BI_BITFIELDS;
    bh.bV5RedMask     = 0x00FF0000;
    bh.bV5GreenMask   = 0x0000FF00;
    bh.bV5BlueMask    = 0x000000FF;
    bh.bV5AlphaMask   = 0xFF000000;
    bh.bV5CSType      = LCS_sRGB;
    bh.bV5Intent      = LCS_GM_IMAGES;
    bh.bV5SizeImage   = (DWORD)((size_t)w * h * 4);
    std::vector<uint8_t> dib(sizeof bh + (size_t)w * h * 4);
    memcpy(dib.data(), &bh, sizeof bh);
    uint8_t* d = dib.data() + sizeof bh;
    for (size_t i = 0; i < (size_t)w * h; ++i)
    {
        d[i * 4 + 0] = pixels[i * 4 + 2];
        d[i * 4 + 1] = pixels[i * 4 + 1];
        d[i * 4 + 2] = pixels[i * 4 + 0];
        d[i * 4 + 3] = pixels[i * 4 + 3];
    }
    const bool png = file.size() > 8 && file[0] == 0x89 && file[1] == 'P';

    Open o;
    if (!o.ok || !::EmptyClipboard())
        return false;
    bool put = false;
    if (HGLOBAL g = global_of(dib.data(), dib.size()))
        put = ::SetClipboardData(CF_DIBV5, g) != nullptr || (::GlobalFree(g), false);
    if (png)
        if (HGLOBAL g = global_of(file.data(), file.size()))
            if (!::SetClipboardData(png_format(), g))
                ::GlobalFree(g);
    return put;
}

bool read_files(std::vector<std::string>& paths)
{
    if (!::IsClipboardFormatAvailable(CF_HDROP))
        return false;
    Open o;
    if (!o.ok)
        return false;
    HDROP const h = (HDROP)::GetClipboardData(CF_HDROP);
    if (!h)
        return false;
    const UINT n = ::DragQueryFileW(h, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < n; ++i)
    {
        const UINT len = ::DragQueryFileW(h, i, nullptr, 0);
        std::wstring w((size_t)len + 1, L'\0');
        ::DragQueryFileW(h, i, &w[0], len + 1);
        paths.push_back(narrow(w.c_str(), (int)len));
    }
    return true;
}

bool write_files(const std::vector<std::string>& paths)
{
    // DROPFILES, then the wide paths each ended by a nul, then one more.
    std::wstring all;
    for (const std::string& p : paths)
    {
        if (p.empty())
            continue;
        // Sized by asking first: past a fixed buffer GetFullPathNameW answers
        // the size it needs, which is not 0, and the empty buffer went in --
        // an empty entry, whose nul ended the list there (review 2026-11-05f).
        const std::wstring w = widen(p);
        const DWORD        need = ::GetFullPathNameW(w.c_str(), 0, nullptr, nullptr);
        std::wstring       full(need > 0 ? (size_t)need : 0, L'\0');
        const DWORD        got = need > 0 ? ::GetFullPathNameW(w.c_str(), need, &full[0], nullptr) : 0;
        if (got > 0 && got < need)
            full.resize(got);
        else
            full = w;
        all += full;
        all += L'\0';
    }
    if (all.empty())
        return false;
    all += L'\0';
    std::vector<uint8_t> buf(sizeof(DROPFILES) + all.size() * sizeof(wchar_t));
    DROPFILES* df = (DROPFILES*)buf.data();
    df->pFiles    = sizeof(DROPFILES);
    df->fWide     = TRUE;
    memcpy(buf.data() + sizeof(DROPFILES), all.data(), all.size() * sizeof(wchar_t));

    Open o;
    if (!o.ok || !::EmptyClipboard())
        return false;
    HGLOBAL g = global_of(buf.data(), buf.size());
    if (!g)
        return false;
    if (!::SetClipboardData(CF_HDROP, g))
    {
        ::GlobalFree(g);
        return false;
    }
    // "Copy", not "cut": Explorer pastes a copy and leaves the files where they are.
    static const UINT effect = ::RegisterClipboardFormatW(L"Preferred DropEffect");
    const DWORD copy = DROPEFFECT_COPY;
    if (HGLOBAL e = global_of(&copy, sizeof copy))
        if (!::SetClipboardData(effect, e))
            ::GlobalFree(e);
    return true;
}

//-----------------------------------------------------------------------------
// HTML and any MIME type
//-----------------------------------------------------------------------------
//
// HTML is "HTML Format" (CF_HTML): a header of byte offsets into the UTF-8 that
// follows, the markup between <!--StartFragment--> and <!--EndFragment-->. Any
// other MIME type is a format registered under its MIME name, as registered
// its own; text/plain, text/html, image/png, image/bmp and text/uri-list are
// Windows' own formats under those names.

namespace {

UINT html_format()
{
    static const UINT f = ::RegisterClipboardFormatW(L"HTML Format");
    return f;
}

// What a format of the clipboard is called as a MIME type, or "" for one with
// no such name (a private format of some program).
std::string mime_of(UINT f)
{
    if (f == CF_UNICODETEXT || f == CF_TEXT)
        return "text/plain";
    if (f == CF_DIB || f == CF_DIBV5)
        return "image/bmp";
    if (f == CF_HDROP)
        return "text/uri-list";
    if (f == html_format())
        return "text/html";
    if (f == png_format())
        return "image/png";
    wchar_t name[256];
    const int n = ::GetClipboardFormatNameW(f, name, 256);
    if (n <= 0)
        return std::string();
    const std::string s = narrow(name, n);
    return s.find('/') != std::string::npos ? s : std::string();   // a MIME name, 
}

std::string text_of(UINT f)
{
    if (!::IsClipboardFormatAvailable(f))
        return std::string();
    HANDLE h = ::GetClipboardData(f);
    const wchar_t* w = h ? (const wchar_t*)::GlobalLock(h) : nullptr;
    if (!w)
        return std::string();
    // Up to the nul, but never past the block: another program's text need
    // not end in one, and a nul-terminated read ran on into whatever followed.
    const size_t most = ::GlobalSize(h) / sizeof(wchar_t);
    size_t n = 0;
    while (n < most && w[n])
        ++n;
    const std::string s = n ? narrow(w, (int)std::min<size_t>(n, INT_MAX)) : std::string();
    ::GlobalUnlock(h);
    return s;
}

std::string bytes_of(UINT f)
{
    if (!::IsClipboardFormatAvailable(f))
        return std::string();
    HANDLE h = ::GetClipboardData(f);
    const char* p = h ? (const char*)::GlobalLock(h) : nullptr;
    if (!p)
        return std::string();
    std::string s(p, ::GlobalSize(h));
    ::GlobalUnlock(h);
    return s;
}

// A Windows path as a file URL (RFC 8089): forward slashes, "file:///C:/..."
// for a drive, "file://server/share/..." for a UNC path, and every byte but
// the unreserved ones, '/' and the drive's ':' percent-encoded -- as
// dil_clipboard_linux.cpp's uri_of() writes them. Written raw, a path with a
// space, '#' or '%' was no URL a reader could take back to the file.
std::string file_uri(const std::string& path)
{
    static const char* const hex = "0123456789ABCDEF";
    std::string p = path;
    for (char& c : p)
        if (c == '\\')
            c = '/';
    std::string out = "file:";
    if (p.compare(0, 2, "//") == 0)
    {
        out += "//";
        p.erase(0, 2);
    }
    else
        out += "///";
    for (unsigned char c : p)
    {
        if (c == '/' || c == ':' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~')
            out += (char)c;
        else
        {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0xF];
        }
    }
    return out;
}

// The number after `key` in CF_HTML's header, or -1.
long header_offset(const std::string& doc, const char* key)
{
    const size_t at = doc.find(key);
    return at == std::string::npos ? -1 : strtol(doc.c_str() + at + strlen(key), nullptr, 10);
}

bool put_unicode(const std::string& text)
{
    const std::wstring w = widen(text);
    HGLOBAL g = global_of(w.c_str(), (w.size() + 1) * sizeof(wchar_t));
    if (!g)
        return false;
    if (::SetClipboardData(CF_UNICODETEXT, g))
        return true;
    ::GlobalFree(g);
    return false;
}

bool put_bytes(UINT f, const std::string& b)
{
    HGLOBAL g = global_of(b.data(), b.size());
    if (!g)
        return false;
    if (::SetClipboardData(f, g))
        return true;
    ::GlobalFree(g);
    return false;
}

} // namespace

bool read_html(std::string& out)
{
    Open o;
    if (!o.ok)
        return false;
    // The header's offsets count bytes; the end may be padded with nuls.
    std::string doc = bytes_of(html_format());
    while (!doc.empty() && doc.back() == '\0')
        doc.pop_back();
    if (doc.empty())
        return false;
    long from = header_offset(doc, "StartFragment:"), to = header_offset(doc, "EndFragment:");
    if (from < 0 || to < from || (size_t)to > doc.size())
    {
        from = header_offset(doc, "StartHTML:");
        to   = header_offset(doc, "EndHTML:");
    }
    if (from < 0 || to < from || (size_t)to > doc.size())
        return false;
    out = doc.substr((size_t)from, (size_t)(to - from));
    return true;
}

bool write_html(const std::string& html, const std::string& plain)
{
    // The header's numbers are written ten digits wide, so its length is known
    // before they are.
    static const char* const kHead = "Version:0.9\r\nStartHTML:%010d\r\nEndHTML:%010d\r\n"
                                     "StartFragment:%010d\r\nEndFragment:%010d\r\n";
    const std::string pre  = "<html><body>\r\n<!--StartFragment-->";
    const std::string post = "<!--EndFragment-->\r\n</body></html>";
    char head[160];
    const int hl = snprintf(head, sizeof head, kHead, 0, 0, 0, 0);
    const int start_html = hl, start_frag = hl + (int)pre.size();
    const int end_frag = start_frag + (int)html.size(), end_html = end_frag + (int)post.size();
    snprintf(head, sizeof head, kHead, start_html, end_html, start_frag, end_frag);
    const std::string doc = std::string(head) + pre + html + post;

    Open o;
    if (!o.ok || !::EmptyClipboard())
        return false;
    const bool ok = put_bytes(html_format(), doc + std::string(1, '\0'));
    put_unicode(plain.empty() ? html : plain);
    return ok;
}

void formats(std::vector<std::string>& out)
{
    Open o;
    if (!o.ok)
        return;
    for (UINT f = ::EnumClipboardFormats(0); f; f = ::EnumClipboardFormats(f))
    {
        const std::string m = mime_of(f);
        bool have = m.empty();
        for (const std::string& x : out)
            have = have || x == m;
        if (!have)
            out.push_back(m);
    }
}

bool read_data(const std::string& mime, std::string& out)
{
    if (mime == "text/html")
        return read_html(out);
    if (mime == "text/uri-list")
    {
        std::vector<std::string> paths;
        if (!read_files(paths))
            return false;
        for (const std::string& p : paths)
            out += file_uri(p) + "\r\n";
        return true;
    }
    Open o;
    if (!o.ok)
        return false;
    if (mime == "text/plain")
    {
        out = text_of(CF_UNICODETEXT);
        return ::IsClipboardFormatAvailable(CF_UNICODETEXT) != 0;
    }
    const UINT f = mime == "image/png" ? png_format() : ::RegisterClipboardFormatW(widen(mime).c_str());
    if (!f || !::IsClipboardFormatAvailable(f))
        return false;
    out = bytes_of(f);
    return true;
}

bool write_data(const std::string& mime, const std::string& bytes)
{
    if (mime == "text/html")
        return write_html(bytes, std::string());
    Open o;
    if (!o.ok || !::EmptyClipboard())
        return false;
    if (mime == "text/plain")
        return put_unicode(bytes);
    const UINT f = mime == "image/png" ? png_format() : ::RegisterClipboardFormatW(widen(mime).c_str());
    return f && put_bytes(f, bytes);
}

} // namespace clip
} // namespace platform
} // namespace dil
