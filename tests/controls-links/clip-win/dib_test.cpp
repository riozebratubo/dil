// The DIBs a Windows clipboard picture arrives as (CF_DIB / CF_DIBV5), read by
// dil_clipboard_win32.cpp's dib_to_rgba() -- without the clipboard: the .cpp
// is included, so its unnamed namespace is this file's. Review 2026-11-02:
// the colour table a 24/32-bit DIB may carry was read as pixels, BI_BITFIELDS
// masks other than BGRA were ignored, and a lying header could overflow the
// size check or negate INT_MIN. Built and run by dib-test.ps1.
#include "dil/platform/dil_clipboard_win32.cpp"

#include <limits.h>
#include <stdio.h>

#include <string>
#include <vector>

static int g_fail = 0, g_n = 0;

static void check(bool ok, const std::string& what)
{
    ++g_n;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++g_fail;
}

namespace {

struct Dib
{
    std::vector<uint8_t> b;
    void u16(uint16_t v) { b.push_back((uint8_t)v); b.push_back((uint8_t)(v >> 8)); }
    void u32(uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back((uint8_t)(v >> (8 * i))); }
    void i32(int32_t v) { u32((uint32_t)v); }
    void bytes(std::initializer_list<int> v) { for (int x : v) b.push_back((uint8_t)x); }

    // A BITMAPINFOHEADER-shaped header of `size` bytes (the rest zero).
    void header(uint32_t size, int32_t w, int32_t h, uint16_t bpp, uint32_t compression, uint32_t clr_used = 0)
    {
        u32(size);
        i32(w);
        i32(h);
        u16(1);
        u16(bpp);
        u32(compression);
        u32(0);   // biSizeImage
        i32(0);
        i32(0);
        u32(clr_used);
        u32(0);
        while (b.size() < size)
            b.push_back(0);
    }
};

std::string px(const std::vector<uint8_t>& out, int i)
{
    char s[32];
    snprintf(s, sizeof s, "%02x%02x%02x%02x", out[(size_t)i * 4], out[(size_t)i * 4 + 1], out[(size_t)i * 4 + 2],
             out[(size_t)i * 4 + 3]);
    return s;
}

} // namespace

int main()
{
    namespace c = dil::platform::clip;
    std::vector<uint8_t> out;
    int w = 0, h = 0;

    // 24-bit BI_RGB, bottom-up, 2 x 1, with a two-entry colour table between
    // the header and the pixels ("to optimize the palette").
    {
        Dib d;
        d.header(40, 2, 1, 24, BI_RGB, 2);
        d.bytes({ 1, 2, 3, 0, 4, 5, 6, 0 });            // the colour table
        d.bytes({ 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0, 0 });   // BGR BGR, padded to 4
        const bool ok = c::dib_to_rgba(d.b.data(), d.b.size(), out, w, h);
        check(ok && w == 2 && h == 1, "24-bit with a colour table reads");
        check(ok && px(out, 0) == "302010ff" && px(out, 1) == "605040ff",
              "its pixels are after the table (got " + (ok ? px(out, 0) + " " + px(out, 1) : std::string("-")) + ")");
    }

    // 32-bit BI_BITFIELDS after a plain header, masks in RGBA byte order
    // (red in the low byte), alpha all zero: opaque.
    {
        Dib d;
        d.header(40, 1, -1, 32, BI_BITFIELDS);
        d.u32(0x000000FFu);   // red
        d.u32(0x0000FF00u);   // green
        d.u32(0x00FF0000u);   // blue
        d.bytes({ 0x11, 0x22, 0x33, 0x00 });
        const bool ok = c::dib_to_rgba(d.b.data(), d.b.size(), out, w, h);
        check(ok && px(out, 0) == "112233ff", "BITFIELDS masks are honoured (got " + (ok ? px(out, 0) : std::string("-")) + ")");
    }

    // A V5 header's own masks, with alpha.
    {
        Dib d;
        d.header(124, 1, -1, 32, BI_BITFIELDS);
        auto put = [&](size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) d.b[at + (size_t)i] = (uint8_t)(v >> (8 * i)); };
        put(40, 0x0000FF00u);   // red in the second byte
        put(44, 0x00FF0000u);   // green in the third
        put(48, 0xFF000000u);   // blue in the fourth
        put(52, 0x000000FFu);   // alpha in the first
        d.bytes({ 0x80, 0xAA, 0xBB, 0xCC });
        const bool ok = c::dib_to_rgba(d.b.data(), d.b.size(), out, w, h);
        check(ok && px(out, 0) == "aabbcc80", "a V5 header's masks, alpha too (got " + (ok ? px(out, 0) : std::string("-")) + ")");
    }

    // The common case is as it was: 32-bit BI_RGB, top-down, BGRA with alpha.
    {
        Dib d;
        d.header(40, 2, -1, 32, BI_RGB);
        d.bytes({ 0x01, 0x02, 0x03, 0x80, 0x04, 0x05, 0x06, 0xFF });
        const bool ok = c::dib_to_rgba(d.b.data(), d.b.size(), out, w, h);
        check(ok && px(out, 0) == "03020180" && px(out, 1) == "060504ff", "BGRA with alpha, as before");
    }

    // Headers that lie are refused, not read past or overflowed.
    {
        Dib d;
        d.header(40, 1, INT_MIN, 32, BI_RGB);
        d.bytes({ 0, 0, 0, 0 });
        check(!c::dib_to_rgba(d.b.data(), d.b.size(), out, w, h), "a height of INT_MIN is refused");
    }
    {
        Dib d;
        d.header(40, 0x7FFFFFFF, 0x7FFFFFFF, 32, BI_RGB);
        d.bytes({ 0, 0, 0, 0 });
        check(!c::dib_to_rgba(d.b.data(), d.b.size(), out, w, h), "a size that overflows stride * height is refused");
    }
    {
        Dib d;
        d.header(40, 1, 1, 32, BI_RGB);
        d.b[0] = 0xFF;   // biSize 255 + ..., past the block
        d.b[1] = 0xFF;
        check(!c::dib_to_rgba(d.b.data(), d.b.size(), out, w, h), "a header longer than the block is refused");
    }
    {
        Dib d;
        d.header(40, 1, 1, 24, BI_RGB, 0x40000000u);
        d.bytes({ 0, 0, 0, 0 });
        check(!c::dib_to_rgba(d.b.data(), d.b.size(), out, w, h), "a colour table longer than the block is refused");
    }
    {
        Dib d;
        d.header(40, 1, 1, 24, BI_BITFIELDS);
        d.bytes({ 0, 0, 0, 0 });
        check(!c::dib_to_rgba(d.b.data(), d.b.size(), out, w, h), "24-bit BITFIELDS (malformed) is refused");
    }

    // text/uri-list from CF_HDROP: file URLs, not raw paths (a space, a '#'
    // or a '%' in one made it no URL; Linux's uri_of() always encoded them).
    {
        const std::string a = c::file_uri("C:\\Users\\a b\\x#1%.txt");
        check(a == "file:///C:/Users/a%20b/x%231%25.txt", "a drive path is a file URL, encoded (got " + a + ")");
        const std::string u = c::file_uri("\\\\server\\share\\f.txt");
        check(u == "file://server/share/f.txt", "a UNC path names its server (got " + u + ")");
        check(c::file_uri("C:\\\xc3\xa9.txt") == "file:///C:/%C3%A9.txt", "UTF-8 bytes are encoded");
    }

    printf("\n%d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
