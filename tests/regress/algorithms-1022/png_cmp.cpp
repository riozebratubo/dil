// Decodes every PNG in a list; prints an FNV hash of each result, and the time.
#include "dil/runtime/dil_png.h"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

int main(int argc, char** argv)
{
    std::ifstream list(argv[1]);
    std::string   path;
    double        total = 0;
    size_t        bytes = 0;
    while (std::getline(list, path))
    {
        if (!path.empty() && path.back() == '\r') path.pop_back();
        std::ifstream f("." + path, std::ios::binary);
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), {});
        std::vector<uint8_t> out;
        int w = 0, h = 0;
        std::string err;
        bool ok = false;
        const auto t0 = std::chrono::steady_clock::now();
        for (int rep = 0; rep < 5; ++rep)
            ok = dil::decode_png(data.data(), data.size(), out, w, h, err);
        total += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        uint64_t hsh = 1469598103934665603ull;
        for (uint8_t b : out) hsh = (hsh ^ b) * 1099511628211ull;
        bytes += out.size();
        std::printf("%s %d %dx%d %016llx %s\n", path.c_str(), (int)ok, w, h, (unsigned long long)hsh, ok ? "" : err.c_str());
    }
    std::fprintf(stderr, "decode time x5: %.3f s, %zu output bytes\n", total, bytes);
}
