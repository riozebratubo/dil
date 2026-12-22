// dil::platform's file picking: the hooks, and the defaultSuffix rule. See
// dil_pick.h.

#include "dil/runtime/dil_pick.h"

namespace dil {
namespace platform {
namespace {

OpenHook  g_open  = nullptr;
SaveHook  g_save  = nullptr;
PhotoHook  g_photo  = nullptr;
FolderHook g_folder = nullptr;

} // namespace

void set_photo_hook(PhotoHook photo) { g_photo = photo; }
void set_folder_hook(FolderHook folder) { g_folder = folder; }

void set_pick_hooks(OpenHook open, SaveHook save, PhotoHook photo)
{
    g_open  = open;
    g_save  = save;
    g_photo = photo;
}

bool open_file(const OpenRequest& request, PickDone done)
{
    return g_open && done && g_open(request, std::move(done));
}

bool save_file(const SaveRequest& request, PickDone done)
{
    return g_save && done && g_save(request, std::move(done));
}

bool pick_folder(const FolderRequest& request, PickDone done)
{
    return g_folder && done && g_folder(request, std::move(done));
}

bool capture_photo(const std::string& path_under_files_dir, PickDone done)
{
    return g_photo && done && g_photo(path_under_files_dir, std::move(done));
}

std::string with_default_suffix(const std::string& name, const std::string& suffix, const FileFilter* chosen)
{
    std::string want = suffix;
    while (!want.empty() && want[0] == '.')
        want.erase(0, 1);
    if (want.empty() || name.empty())
        return name;
    // The last part of a path: a folder's dot is not the file's extension.
    const size_t slash = name.find_last_of("/\\");
    const size_t base  = slash == std::string::npos ? 0 : slash + 1;
    const size_t dot   = name.rfind('.');
    // Any dot in the file name counts, :
    // "notes." and ".profile" are kept as typed.
    if (dot != std::string::npos && dot >= base)
        return name;
    if (base >= name.size())
        return name;   // a folder, not a file name
    if (chosen && !chosen->patterns.empty())
    {
        const std::string& p = chosen->patterns[0];
        if (p.size() > 2 && p[0] == '*' && p[1] == '.' && p.find_first_of("*?[", 2) == std::string::npos)
            want = p.substr(2);
    }
    return name + "." + want;
}

bool can_open_file() { return g_open != nullptr; }
bool can_save_file() { return g_save != nullptr; }
bool can_capture_photo() { return g_photo != nullptr; }
bool can_pick_folder() { return g_folder != nullptr; }

} // namespace platform
} // namespace dil
