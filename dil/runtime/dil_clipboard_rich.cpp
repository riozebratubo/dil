// The clipboard beyond text -- see dil_clipboard_rich.h.

#include "dil/runtime/dil_clipboard_rich.h"

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_gif.h"
#include "dil/runtime/dil_local_path.h"
#include "dil/runtime/dil_jpeg.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_png.h"
#include "dil/runtime/dil_screen.h"

#include <stdio.h>
#include <string.h>

namespace dil {
namespace clipboard {
namespace {

// What was last read, against the version it was read at: the version moves
// when the host polls (the app came to the front) or the app writes.
uint32_t g_image_at = 0;
bool     g_has_image = false;

bool ends_with(const std::string& s, const char* tail)
{
    const size_t n = strlen(tail);
    if (s.size() < n)
        return false;
    for (size_t i = 0; i < n; ++i)
    {
        char c = s[s.size() - n + i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
        if (c != tail[i])
            return false;
    }
    return true;
}

// As AudioRecorder's outputLocation: a file:// URL or a path; a relative one
// is in the app's files directory.
std::string resolve(std::string path)
{
    // file:///C:/x on Windows, %20 for a space: the path the URL names.
    path = local_path_of(path);
    const bool absolute = !path.empty() && (path[0] == '/' || path[0] == '\\' || (path.size() > 1 && path[1] == ':'));
    return absolute || path.empty() ? path : platform::files_dir() + "/" + path;
}

bool is_png(const std::vector<uint8_t>& b) { return b.size() > 8 && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N'; }
bool is_jpeg(const std::vector<uint8_t>& b) { return b.size() > 3 && b[0] == 0xFF && b[1] == 0xD8; }

bool decode(const std::vector<uint8_t>& b, std::vector<uint8_t>& rgba, int& w, int& h)
{
    std::string err;
    if (is_png(b))
        return decode_png(b.data(), b.size(), rgba, w, h, err);
    if (is_jpeg(b))
        return decode_jpeg(b.data(), b.size(), rgba, w, h, err);
    if (is_gif(b.data(), b.size()))
    {
        std::vector<GifFrame> frames;
        if (!decode_gif(b.data(), b.size(), frames, w, h, err, 1) || frames.empty())
            return false;
        rgba.swap(frames[0].rgba);
        return true;
    }
    return false;
}

bool read_file(const std::string& path, std::vector<uint8_t>& out)
{
    FILE* f = open_local(path, "rb");
    if (!f)
        return false;
    uint8_t buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;)
        out.insert(out.end(), buf, buf + n);
    fclose(f);
    return !out.empty();
}

bool write_file(const std::string& path, const std::vector<uint8_t>& b)
{
    FILE* f = open_local(path, "wb");
    if (!f)
        return false;
    const bool ok = fwrite(b.data(), 1, b.size(), f) == b.size();
    return (fclose(f) == 0) && ok;
}

// image://clipboard/<anything>: the picture as it is now, as bytes DIL's
// decoders read (PNG made from pixels when the platform has only those).
bool provide(const char*, std::vector<uint8_t>& bytes)
{
    bool rgba = false;
    int  w = 0, h = 0;
    std::vector<uint8_t> b;
    if (!platform::clip::read_image(b, rgba, w, h))
        return false;
    bytes = rgba ? encode_png(b.data(), w, h, 1) : std::move(b);
    return !bytes.empty();
}

void register_provider()
{
    static bool done = false;
    if (!done)
    {
        done = true;
        add_image_bytes_provider("clipboard", &provide);
    }
}

} // namespace

bool has_image()
{
    register_provider();
    const uint32_t v = version();
    if (g_image_at != v)
    {
        g_image_at  = v;
        g_has_image = platform::clip::has_image();
    }
    return g_has_image;
}

std::string image()
{
    return has_image() ? "image://clipboard/" + std::to_string(version()) : std::string();
}

bool save_image(const std::string& where)
{
    const std::string path = resolve(where);
    bool rgba = false;
    int  w = 0, h = 0;
    std::vector<uint8_t> b;
    if (!platform::clip::read_image(b, rgba, w, h))
        return false;
    const bool want_png  = ends_with(path, ".png");
    const bool want_jpeg = ends_with(path, ".jpg") || ends_with(path, ".jpeg");
    if (!rgba && ((want_png && is_png(b)) || (want_jpeg && is_jpeg(b))))
        return write_file(path, b);   // as the platform had it
    std::vector<uint8_t> px;
    if (rgba)
        px.swap(b);
    else if (!decode(b, px, w, h))
        return false;
    if (!write_image_file(path, px.data(), w, h))
    {
        log_warning("dil", "Clipboard.saveImage: cannot write %s (a .png or .jpg path)", path.c_str());
        return false;
    }
    return true;
}

bool set_image(const std::string& where)
{
    const std::string path = resolve(where);
    std::vector<uint8_t> file, px;
    int w = 0, h = 0;
    if (!read_file(path, file) || !decode(file, px, w, h))
    {
        log_warning("dil", "Clipboard.setImage: %s is not a PNG, JPEG or GIF this can read", path.c_str());
        return false;
    }
    if (!platform::clip::write_image(path, file, px, w, h))
        return false;
    poll();   // what reads the clipboard reads it again
    return true;
}

std::vector<std::string> files()
{
    std::vector<std::string> out;
    platform::clip::read_files(out);
    return out;
}

bool set_files(const std::vector<std::string>& given)
{
    std::vector<std::string> paths;
    for (const std::string& p : given)
        if (!p.empty())
            paths.push_back(resolve(p));
    if (paths.empty() || !platform::clip::write_files(paths))
        return false;
    poll();
    return true;
}

} // namespace clipboard
} // namespace dil
