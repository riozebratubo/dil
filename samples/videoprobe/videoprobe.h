// samples/videoprobe: what the screen calls (main.cpp).
#pragma once

#include <string>

namespace probe {

// A bundled clip ("media/quarters.mp4") copied out of the assets into the files folder, where
// the Video element opens files: its path, or "" when the asset is missing.
std::string clip(const char* name);

} // namespace probe
