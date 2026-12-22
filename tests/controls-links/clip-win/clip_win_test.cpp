// The Windows clipboard's HTML and MIME types, on the real
// clipboard (what it held is overwritten). Built and run by clip_win_test.ps1.
#include "dil/runtime/dil_clipboard_rich.h"

#include <stdio.h>

#include <string>
#include <vector>

namespace clip = dil::platform::clip;

static int g_fail = 0, g_n = 0;

static void check(bool ok, const std::string& what)
{
    ++g_n;
    if (!ok)
    {
        ++g_fail;
        printf("FAIL %s\n", what.c_str());
    }
}

static bool has(const std::vector<std::string>& v, const char* s)
{
    for (const std::string& x : v)
        if (x == s)
            return true;
    return false;
}

int main()
{
    // HTML, with its plain text beside it.
    check(clip::write_html("<b>Bold</b> and <i>é</i>", "Bold and é"), "write_html");
    std::string h;
    check(clip::read_html(h), "read_html");
    check(h == "<b>Bold</b> and <i>é</i>", "the fragment comes back as written (got '" + h + "')");
    std::vector<std::string> f;
    clip::formats(f);
    check(has(f, "text/html"), "formats lists text/html");
    check(has(f, "text/plain"), "formats lists text/plain");
    std::string plain;
    check(clip::read_data("text/plain", plain) && plain == "Bold and é", "the plain text beside it (got '" + plain + "')");

    // A MIME type of the app's own, binary bytes included.
    const std::string bytes("{\"a\":1}\0\x01\x02", 10);
    check(clip::write_data("application/x-dil-test", bytes), "write_data");
    std::string back;
    check(clip::read_data("application/x-dil-test", back), "read_data");
    check(back.substr(0, bytes.size()) == bytes, "the bytes come back (" + std::to_string(back.size()) + " bytes)");
    f.clear();
    clip::formats(f);
    check(has(f, "application/x-dil-test"), "formats lists the registered MIME type");
    check(!has(f, "text/html"), "write_data put that type alone");

    // text/plain through write_data.
    check(clip::write_data("text/plain", "hello"), "write_data text/plain");
    std::string t;
    check(clip::read_data("text/plain", t) && t == "hello", "read back as text (got '" + t + "')");

    printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
