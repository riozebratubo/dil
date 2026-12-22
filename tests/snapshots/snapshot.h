#pragma once

// Stored results. Text goes to expected/ (in git); pictures go to images/
// (not in git). `-update-goldens` writes both; a plain run compares.

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_grab.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace snapshot {

inline bool read_file(const std::string& path, std::string& out)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;
    std::ostringstream s;
    s << f.rdbuf();
    out = s.str();
    return true;
}

inline bool write_file(const std::string& path, const std::string& data)
{
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(data.data(), (std::streamsize)data.size());
    return (bool)f;
}

// "" when `text` is what expected/<name> holds; otherwise what differs first.
// Whether two lines of a pixel record differ by no more than rounding: the same
// words, but for numbers one apart and colours (rrggbb) one apart a channel.
inline bool within_one(const std::string& a, const std::string& b)
{
    std::istringstream as(a), bs(b);
    std::string x, y;
    for (;;)
    {
        const bool hx = (bool)(as >> x), hy = (bool)(bs >> y);
        if (!hx || !hy)
            return hx == hy;
        if (x == y)
            continue;
        const bool colour = x.size() == 6 && y.size() == 6 &&
                            x.find_first_not_of("0123456789abcdef") == std::string::npos &&
                            y.find_first_not_of("0123456789abcdef") == std::string::npos;
        if (colour)
        {
            for (int i = 0; i < 6; i += 2)
                if (std::abs(std::stoi(x.substr((size_t)i, 2), nullptr, 16) -
                             std::stoi(y.substr((size_t)i, 2), nullptr, 16)) > 1)
                    return false;
        }
        else
        {
            char*      ex = nullptr;
            char*      ey = nullptr;
            const long nx = std::strtol(x.c_str(), &ex, 10), ny = std::strtol(y.c_str(), &ey, 10);
            if (*ex || *ey || std::labs(nx - ny) > 1)
                return false;
        }
    }
}

// "" when `text` is as expected/<name> has it. `rounding`: a record of pixels,
// which another GPU or platform may round the other way.
inline std::string check_text(const std::string& root, const std::string& name, const std::string& text,
                              bool rounding = false)
{
    const std::string path = root + "/expected/" + name;
    if (dil::test::update_goldens())
        return write_file(path, text) ? std::string() : "cannot write " + path;
    std::string want;
    if (!read_file(path, want))
        return "no expected file " + path;
    if (want == text)
        return std::string();
    std::istringstream a(want), b(text);
    std::string la, lb;
    for (int line = 1;; ++line)
    {
        const bool ha = (bool)std::getline(a, la), hb = (bool)std::getline(b, lb);
        if (!ha && !hb && rounding)
            return std::string();
        if ((!ha && !hb) || ha != hb || (la != lb && !(rounding && within_one(la, lb))))
        {
            write_file(root + "/images/actual/" + name, text);
            if (!ha && !hb)
                return name + ": differs in line endings";
            return name + ":" + std::to_string(line) + ": expected '" + (ha ? la : "<end>") + "', got '" +
                   (hb ? lb : "<end>") + "'";
        }
    }
}

// "" when the picture is as images/<name> has it, or there is none to compare
// with (a fresh checkout).
inline std::string check_image(const std::string& root, const std::string& name, const dil::test::Bitmap& bm)
{
    const std::string path = root + "/images/" + name;
    if (!bm.ok())
        return "no picture for " + name;
    if (dil::test::update_goldens())
        std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    else if (!std::filesystem::exists(path))
        return std::string();
    dil::test::MatchOptions exact;
    exact.tolerance = 0.0;
    return bm.matches(path, exact) ? std::string() : "picture differs: " + name;
}

} // namespace snapshot
