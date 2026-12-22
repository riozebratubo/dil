// samples/videoprobe: the bundled clips (media/) copied out of the assets into the
// app's files folder, where the Video element's FFmpeg opens files, then played.

#include "videoprobe.h"

#include "dil/app/dil_app.h"
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil.h"

#include <cstdio>
#include <vector>

namespace probe {

std::string clip(const char* name)
{
    std::string leaf = name;
    leaf             = leaf.substr(leaf.find_last_of('/') + 1);
    const std::string to = dil::platform::files_dir() + "/" + leaf;
    if (FILE* have = fopen(to.c_str(), "rb"))
    {
        fclose(have);
        return to;
    }
    std::vector<uint8_t> bytes;
    if (!dil::read_asset(name, bytes))
        return {};
    FILE* f = fopen(to.c_str(), "wb");
    if (!f)
        return {};
    const bool ok = fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    fclose(f);
    return ok ? to : std::string();
}

} // namespace probe

#include "videoprobe.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::VideoProbe>();
}
