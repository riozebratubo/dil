// dil::media -- the platform-free half: the image providers and the folder a
// new album goes in. See dil_media.h; the backends are dil_media_android.cpp
// and dil_media_desktop.cpp.

#include "dil/media/dil_media.h"

#include "dil/runtime/dil.h"

#include <cstdlib>
#include <cstring>

namespace dil {
namespace media {

namespace {

// "i123" or "v123", anything after a further '/' ignored.
bool parse_key(const char* key, Kind& kind, int64_t& id)
{
    if (!key || (key[0] != 'i' && key[0] != 'v'))
        return false;
    kind = key[0] == 'v' ? Kind::Video : Kind::Image;
    char* end = nullptr;
    id        = (int64_t)std::strtoll(key + 1, &end, 10);
    return end != key + 1 && (*end == 0 || *end == '/') && id != 0;
}

// What a thumbnail is asked for at when the Image set no sourceSize: a grid
// cell on a dense phone.
const int kThumbDefault = 320;

bool thumb_provider(const char* key, int want_w, int want_h, std::vector<uint8_t>& rgba, int& w, int& h)
{
    Kind    kind;
    int64_t id;
    if (!parse_key(key, kind, id))
        return false;
    if (want_w <= 0 && want_h <= 0)
        want_w = want_h = kThumbDefault;
    else if (want_w <= 0)
        want_w = want_h;
    else if (want_h <= 0)
        want_h = want_w;
    return thumbnail(kind, id, want_w, want_h, rgba, w, h, nullptr);
}

bool full_provider(const char* key, int want_w, int want_h, std::vector<uint8_t>& rgba, int& w, int& h)
{
    Kind    kind;
    int64_t id;
    if (!parse_key(key, kind, id))
        return false;
    return decode(kind, id, want_w, want_h, rgba, w, h, nullptr);
}

} // namespace

void register_image_providers()
{
    add_image_sized_provider("dilthumb", &thumb_provider);
    add_image_sized_provider("dilmedia", &full_provider);
}

std::string album_folder_for(const std::string& name)
{
    std::string clean;
    for (unsigned char c : name)
    {
        // What no file system on a phone, Windows or Linux takes in a name.
        if (c < 0x20 || std::strchr("/\\:*?\"<>|", c))
            continue;
        clean += (char)c;
    }
    size_t lead = 0;
    while (lead < clean.size() && clean[lead] == ' ')
        ++lead;
    clean.erase(0, lead);
    // Cut before the trailing trim, so the cut cannot leave a blank or a dot
    // at the end that Windows would drop from the folder it makes.
    if (clean.size() > 120)
    {
        size_t cut = 120;
        while (cut > 0 && ((unsigned char)clean[cut] & 0xC0) == 0x80)
            --cut;   // not inside a UTF-8 sequence
        clean.resize(cut);
    }
    // Neither leading/trailing blanks nor trailing dots (Windows drops them).
    while (!clean.empty() && (clean.back() == ' ' || clean.back() == '.'))
        clean.pop_back();
    if (clean.empty())
        return std::string();
    return "Pictures/" + clean + "/";
}

} // namespace media
} // namespace dil
