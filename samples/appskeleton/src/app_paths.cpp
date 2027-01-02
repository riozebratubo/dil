#include "src/app_paths.h"

#include <cstdlib>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif

namespace skeleton::app_paths {

namespace {

std::string g_dir;

void make_dir(const std::string& d)
{
#ifdef _WIN32
    _mkdir(d.c_str());
#else
    mkdir(d.c_str(), 0700);
#endif
}

} // namespace

void set_data_dir(const std::string& dir)
{
    g_dir = dir;
    while (g_dir.size() > 1 && (g_dir.back() == '/' || g_dir.back() == '\\'))
        g_dir.pop_back();
    make_dir(g_dir);
}

const std::string& data_dir()
{
    if (g_dir.empty())
    {
        // The preview: a directory of its own under TEMP, so a run of the
        // preview never touches anything but itself.
        const char* tmp = std::getenv("TEMP");
        if (!tmp || !*tmp)
            tmp = std::getenv("TMPDIR");
        std::string base = (tmp && *tmp) ? tmp : ".";
        set_data_dir(base + "/appskeleton-preview");
    }
    return g_dir;
}

std::string in_data_dir(const std::string& name)
{
    return data_dir() + "/" + name;
}

} // namespace skeleton::app_paths
