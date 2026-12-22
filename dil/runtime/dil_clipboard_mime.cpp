// The clipboard's HTML and other MIME types -- the calls a
// .dil compiles Clipboard.html, setHtml, formats, hasFormat, data and setData
// to. Its own translation unit, so an app that names none of them links none of
// it; the platform halves are dil/platform/dil_clipboard_<os>.

#include "dil/runtime/dil_clipboard_rich.h"
#include "dil/runtime/dil_screen.h"

namespace dil {
namespace clipboard {

std::string html()
{
    std::string h;
    platform::clip::read_html(h);
    return h;
}

bool set_html(const std::string& markup, const std::string& plain)
{
    if (!platform::clip::write_html(markup, plain))
        return false;
    poll();   // what reads the clipboard reads it again
    return true;
}

std::vector<std::string> formats()
{
    std::vector<std::string> out;
    platform::clip::formats(out);
    return out;
}

bool has_format(const std::string& mime)
{
    for (const std::string& f : formats())
        if (f == mime)
            return true;
    return false;
}

std::string data(const std::string& mime)
{
    std::string out;
    platform::clip::read_data(mime, out);
    return out;
}

bool set_data(const std::string& mime, const std::string& bytes)
{
    if (mime.empty() || !platform::clip::write_data(mime, bytes))
        return false;
    poll();
    return true;
}

} // namespace clipboard
} // namespace dil
