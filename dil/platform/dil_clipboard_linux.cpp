// The clipboard beyond text on Linux -- the platform half of
// dil/runtime/dil_clipboard_rich.h, through the display backend's typed
// clipboard (X11 selections, the Wayland data device).
//
// A picture is image/png (or image/jpeg); files are text/uri-list, which file
// managers put, written with GNOME's x-special/gnome-copied-files beside it so
// Nautilus pastes them, and as plain text for everything else.

#include "dil/runtime/dil_clipboard_rich.h"
#include "dil/runtime/dil_local_path.h"

#include "dil/support/linux/dil_desktop_linux.h"

#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

namespace dil {
namespace platform {
namespace clip {
namespace {

namespace lx = dil::desktop::lx;

bool offers(const char* prefix_or_type, bool prefix)
{
    lx::Display* d = lx::current_display();
    if (!d)
        return false;
    for (const std::string& t : d->clipboard_types())
        if (prefix ? t.compare(0, strlen(prefix_or_type), prefix_or_type) == 0 : t == prefix_or_type)
            return true;
    return false;
}

std::string uri_of(const std::string& path)
{
    static const char* const hex = "0123456789ABCDEF";
    std::string out = "file://";
    for (unsigned char c : path)
    {
        if (c == '/' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
            c == '_' || c == '.' || c == '~')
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

} // namespace

bool has_image() { return offers("image/", true); }

bool read_image(std::vector<uint8_t>& bytes, bool& rgba, int&, int&)
{
    lx::Display* d = lx::current_display();
    if (!d)
        return false;
    for (const char* t : { "image/png", "image/jpeg", "image/gif" })
    {
        std::string b;
        if (d->clipboard_read(t, b))
        {
            bytes.assign(b.begin(), b.end());
            rgba = false;
            return true;
        }
    }
    return false;
}

bool write_image(const std::string&, const std::vector<uint8_t>& file, const std::vector<uint8_t>&, int, int)
{
    lx::Display* d = lx::current_display();
    if (!d)
        return false;
    const char* type = file.size() > 8 && file[0] == 0x89 && file[1] == 'P' ? "image/png"
                     : file.size() > 3 && file[0] == 0xFF && file[1] == 0xD8 ? "image/jpeg"
                                                                             : "image/gif";
    d->clipboard_put({ { type, std::string(file.begin(), file.end()) } });
    return true;
}

bool read_files(std::vector<std::string>& paths)
{
    lx::Display* d = lx::current_display();
    std::string body;
    if (!d || !d->clipboard_read("text/uri-list", body))
        return false;
    size_t at = 0;
    while (at < body.size())
    {
        size_t end = body.find('\n', at);
        if (end == std::string::npos)
            end = body.size();
        std::string line = body.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.compare(0, 7, "file://") != 0)
            continue;
        std::string p;
        p += dil::percent_decoded(line, 7);   // checked escapes (review 2026-11-08)
        const size_t slash = p.find('/');   // file://host/path: the host goes
        paths.push_back(slash == std::string::npos ? p : p.substr(slash));
    }
    return true;
}

bool write_files(const std::vector<std::string>& paths)
{
    lx::Display* d = lx::current_display();
    if (!d || paths.empty())
        return false;
    std::string uris, gnome = "copy", plain;
    for (const std::string& p : paths)
    {
        char full[4096];
        const std::string abs = realpath(p.c_str(), full) ? std::string(full) : p;
        uris += uri_of(abs) + "\r\n";   // RFC 2483's line ends
        gnome += "\n" + uri_of(abs);
        plain += (plain.empty() ? "" : "\n") + abs;
    }
    d->clipboard_put({ { "text/uri-list", uris },
                       { "x-special/gnome-copied-files", gnome },
                       { "text/plain;charset=utf-8", plain },
                       { "UTF8_STRING", plain } });
    return true;
}

// HTML and any MIME type: the selection's own targets.
bool read_html(std::string& out)
{
    lx::Display* d = lx::current_display();
    return d && d->clipboard_read("text/html", out);
}

bool write_html(const std::string& html, const std::string& plain)
{
    lx::Display* d = lx::current_display();
    if (!d)
        return false;
    const std::string text = plain.empty() ? html : plain;
    d->clipboard_put({ { "text/html", html },
                       { "text/plain;charset=utf-8", text },
                       { "UTF8_STRING", text } });
    return true;
}

void formats(std::vector<std::string>& out)
{
    lx::Display* d = lx::current_display();
    if (!d)
        return;
    for (const std::string& t : d->clipboard_types())
        if (t.find('/') != std::string::npos)   // MIME types; X11's own atoms (TARGETS, UTF8_STRING) are not
            out.push_back(t);
}

bool read_data(const std::string& mime, std::string& out)
{
    lx::Display* d = lx::current_display();
    if (!d)
        return false;
    if (mime == "text/plain")
        return d->clipboard_read("text/plain;charset=utf-8", out) || d->clipboard_read("UTF8_STRING", out) ||
               d->clipboard_read("text/plain", out);
    return d->clipboard_read(mime, out);
}

bool write_data(const std::string& mime, const std::string& bytes)
{
    lx::Display* d = lx::current_display();
    if (!d)
        return false;
    if (mime == "text/plain")
        d->clipboard_put({ { "text/plain;charset=utf-8", bytes }, { "UTF8_STRING", bytes } });
    else
        d->clipboard_put({ { mime, bytes } });
    return true;
}

} // namespace clip
} // namespace platform
} // namespace dil
