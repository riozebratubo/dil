// dilc's two build-time file utilities for the Windows target.
//
//   dilc --pack-assets <gen dir> <out.pak>
//       Reads every *.dil.assets manifest in <gen dir> -- "<path in the app>TAB
//       <file on this machine>" a line, the same lists build.ps1 packs into an
//       APK's assets/ -- and writes one file holding all of them, which the
//       Windows build embeds as the exe's DILASSETS resource. Stored, not
//       compressed: a font must stay mappable in place, and pictures are
//       compressed already.
//
//   dilc --png-to-ico <in.png> <out.ico>
//   dilc --png-to-icons <in.png> <out dir>   (the Linux build: hicolor icons)
//   dilc --png-to-icns <in.png> <out.icns>   (the Mac build: the bundle's icon)
//       An icon file holding that one PNG (Windows Vista and later read a PNG
//       inside an .ico), for the exe's icon resource; one larger than 256 px
//       is box-filtered down to 256, the most an .ico entry says.
//
// The pak format (all little endian), read by dil/support/dil_desktop.cpp:
//
//   "DILP"  u32 version(1)  u32 count
//   count x { u16 path_len, path bytes, u32 offset, u32 size }
//   data, each entry 16-byte aligned, offsets from the start of the file

#include <stdint.h>

#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_png.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include <filesystem>

namespace dilc {

namespace {

bool read_file(const std::string& path, std::vector<uint8_t>& out)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;
    f.seekg(0, std::ios::end);
    const std::streamoff n = f.tellg();
    f.seekg(0, std::ios::beg);
    out.resize((size_t)(n > 0 ? n : 0));
    if (n > 0)
        f.read((char*)out.data(), n);
    return true;
}

void put32(std::vector<uint8_t>& v, uint32_t x)
{
    for (int i = 0; i < 4; ++i)
        v.push_back((uint8_t)(x >> (8 * i)));
}

void put16(std::vector<uint8_t>& v, uint16_t x)
{
    v.push_back((uint8_t)x);
    v.push_back((uint8_t)(x >> 8));
}

// Below, with the icon makers.
std::vector<uint8_t> box_scale(const std::vector<uint8_t>& sq, int side, int n);
bool square_icon(const std::string& png_path, std::vector<uint8_t>& png, std::vector<uint8_t>& sq, int& side);

} // namespace

int pack_assets_main(const std::string& gen_dir, const std::string& out_path)
{
    namespace fs = std::filesystem;

    std::map<std::string, std::string> assets;   // path in the app -> file
    std::error_code                    ec;
    // A directory that is not there packed nothing, exit 0 (dilc review
    // 2026-10-19 T-15).
    if (!fs::is_directory(gen_dir, ec))
    {
        std::cerr << "dilc: --pack-assets: " << gen_dir << " is not a directory\n";
        return 1;
    }
    fs::directory_iterator dir(gen_dir, ec);
    if (ec)
    {
        std::cerr << "dilc: --pack-assets: cannot list " << gen_dir << ": " << ec.message() << "\n";
        return 1;
    }
    for (const auto& e : dir)
    {
        const std::string name = e.path().filename().string();
        if (name.size() < 11 || name.compare(name.size() - 11, 11, ".dil.assets") != 0)
            continue;
        std::ifstream in(e.path());
        std::string   line;
        while (std::getline(in, line))
        {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
                line.pop_back();
            const size_t tab = line.find('\t');
            if (line.empty() || tab == std::string::npos)
                continue;
            const std::string path = line.substr(0, tab);
            const std::string file = line.substr(tab + 1);
            auto              it   = assets.find(path);
            if (it != assets.end() && it->second != file)
            {
                std::cerr << "dilc: two .dil files both want assets/" << path << ": " << it->second << " and "
                          << file << "\n";
                return 1;
            }
            assets[path] = file;
        }
    }

    struct Entry
    {
        std::string          path;
        std::vector<uint8_t> bytes;
    };
    std::vector<Entry> entries;
    for (const auto& kv : assets)
    {
        Entry e;
        e.path = kv.first;
        if (!read_file(kv.second, e.bytes))
        {
            std::cerr << "dilc: there is no file at " << kv.second << " (asset " << kv.first << ")\n";
            return 1;
        }
        entries.push_back(std::move(e));
    }

    // Header and index first, so every offset is known before it is written.
    size_t index_bytes = 12;
    for (const Entry& e : entries)
        index_bytes += 2 + e.path.size() + 8;
    size_t at = (index_bytes + 15) & ~(size_t)15;

    std::vector<uint8_t> pak;
    pak.push_back('D'); pak.push_back('I'); pak.push_back('L'); pak.push_back('P');
    put32(pak, 1);
    put32(pak, (uint32_t)entries.size());
    std::vector<size_t> offsets;
    for (const Entry& e : entries)
    {
        // The format's fields (see the top of this file): a path is a u16 and
        // an offset or size a u32, and one that does not fit would be written
        // truncated -- refused instead.
        if (e.path.size() > 0xFFFF)
        {
            std::cerr << "dilc: the asset path is longer than the pak format's 65535 bytes: "
                      << e.path << "\n";
            return 1;
        }
        if ((uint64_t)at > 0xFFFFFFFFull || (uint64_t)e.bytes.size() > 0xFFFFFFFFull)
        {
            std::cerr << "dilc: the pak passes 4 GB at asset " << e.path
                      << ", which its 32-bit offsets cannot hold\n";
            return 1;
        }
        put16(pak, (uint16_t)e.path.size());
        pak.insert(pak.end(), e.path.begin(), e.path.end());
        put32(pak, (uint32_t)at);
        put32(pak, (uint32_t)e.bytes.size());
        offsets.push_back(at);
        at = (at + e.bytes.size() + 15) & ~(size_t)15;
    }
    pak.resize(offsets.empty() ? ((index_bytes + 15) & ~(size_t)15) : offsets.front(), 0);
    for (size_t i = 0; i < entries.size(); ++i)
    {
        pak.resize(offsets[i], 0);
        pak.insert(pak.end(), entries[i].bytes.begin(), entries[i].bytes.end());
    }

    // Written only when it changed, so a rebuild that changes no asset does not
    // re-link the exe.
    std::vector<uint8_t> old;
    if (read_file(out_path, old) && old == pak)
        return 0;
    std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
    if (!out)
    {
        std::cerr << "dilc: cannot write " << out_path << "\n";
        return 1;
    }
    out.write((const char*)pak.data(), (std::streamsize)pak.size());
    std::cout << "dilc: packed " << entries.size() << " asset(s), " << pak.size() << " bytes -> " << out_path << "\n";
    return 0;
}

int png_to_ico_main(const std::string& png_path, const std::string& ico_path)
{
    std::vector<uint8_t> png;
    if (!read_file(png_path, png) || png.size() < 33 || png[1] != 'P' || png[2] != 'N' || png[3] != 'G')
    {
        std::cerr << "dilc: " << png_path << " is not a PNG\n";
        return 1;
    }
    // IHDR: width and height, big endian, at 16 and 20.
    uint32_t w = ((uint32_t)png[16] << 24) | ((uint32_t)png[17] << 16) | ((uint32_t)png[18] << 8) | png[19];
    uint32_t h = ((uint32_t)png[20] << 24) | ((uint32_t)png[21] << 16) | ((uint32_t)png[22] << 8) | png[23];

    // An .ico entry is at most 256 px (its size bytes say 0 for 256): a larger
    // PNG was written as "256" around itself, which Windows does not expect
    // (dilc review 2026-10-19 T-22). Box-filtered down to 256, fitted square.
    if (w > 256 || h > 256)
    {
        std::vector<uint8_t> raw, sq;
        int                  side = 0;
        if (!square_icon(png_path, raw, sq, side))
            return 1;
        png = dil::encode_png(box_scale(sq, side, 256).data(), 256, 256, 9);
        w = h = 256;
    }

    std::vector<uint8_t> ico;
    put16(ico, 0);   // reserved
    put16(ico, 1);   // icon
    put16(ico, 1);   // one image
    ico.push_back(w >= 256 ? 0 : (uint8_t)w);
    ico.push_back(h >= 256 ? 0 : (uint8_t)h);
    ico.push_back(0);   // no palette
    ico.push_back(0);
    put16(ico, 1);      // planes
    put16(ico, 32);     // bits per pixel
    put32(ico, (uint32_t)png.size());
    put32(ico, 22);     // offset: 6 + 16
    ico.insert(ico.end(), png.begin(), png.end());

    std::vector<uint8_t> old;
    if (read_file(ico_path, old) && old == ico)
        return 0;
    std::ofstream out(ico_path, std::ios::binary | std::ios::trunc);
    if (!out)
    {
        std::cerr << "dilc: cannot write " << ico_path << "\n";
        return 1;
    }
    out.write((const char*)ico.data(), (std::streamsize)ico.size());
    return 0;
}


namespace {

// A square RGBA picture of `side` px box-filtered down to n x n, on premultiplied alpha so a transparent edge does
// not bleed its colour.
std::vector<uint8_t> box_scale(const std::vector<uint8_t>& sq, int side, int n)
{
    std::vector<uint8_t> out((size_t)n * (size_t)n * 4);
    for (int y = 0; y < n; ++y)
    {
        const int y0 = (int)((int64_t)y * side / n), y1 = std::max(y0 + 1, (int)((int64_t)(y + 1) * side / n));
        for (int x = 0; x < n; ++x)
        {
            const int x0 = (int)((int64_t)x * side / n), x1 = std::max(x0 + 1, (int)((int64_t)(x + 1) * side / n));
            double r = 0, g = 0, b = 0, a = 0;
            for (int yy = y0; yy < y1; ++yy)
                for (int xx = x0; xx < x1; ++xx)
                {
                    const uint8_t* p = &sq[((size_t)yy * (size_t)side + (size_t)xx) * 4];
                    const double al = p[3] / 255.0;
                    r += p[0] * al; g += p[1] * al; b += p[2] * al; a += al;
                }
            const double cnt = (double)((y1 - y0) * (x1 - x0));
            uint8_t* o = &out[((size_t)y * (size_t)n + (size_t)x) * 4];
            const double al = a / cnt;
            o[3] = (uint8_t)(al * 255.0 + 0.5);
            o[0] = a > 0 ? (uint8_t)std::min(255.0, r / a + 0.5) : 0;
            o[1] = a > 0 ? (uint8_t)std::min(255.0, g / a + 0.5) : 0;
            o[2] = a > 0 ? (uint8_t)std::min(255.0, b / a + 0.5) : 0;
        }
    }
    return out;
}

// Whether a PNG's IHDR says it is as wide as it is high.
bool is_square(const std::vector<uint8_t>& png)
{
    return png.size() >= 24 && std::equal(png.begin() + 16, png.begin() + 20, png.begin() + 20);
}

// The PNG as a square RGBA picture: a non-square one fitted, centred, on transparent. False with a message.
bool square_icon(const std::string& png_path, std::vector<uint8_t>& png, std::vector<uint8_t>& sq, int& side)
{
    if (!read_file(png_path, png))
    {
        std::cerr << "dilc: cannot read " << png_path << "\n";
        return false;
    }
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    std::string err;
    if (!dil::decode_png(png.data(), png.size(), rgba, w, h, err) || w < 16 || h < 16)
    {
        std::cerr << "dilc: " << png_path << ": " << (err.empty() ? "an icon needs to be a PNG of at least 16 x 16 px" : err)
                  << "\n";
        return false;
    }
    side = w > h ? w : h;
    sq.assign((size_t)side * (size_t)side * 4, 0);
    for (int y = 0; y < h; ++y)
        std::copy(rgba.begin() + (size_t)y * (size_t)w * 4, rgba.begin() + (size_t)(y + 1) * (size_t)w * 4,
                  sq.begin() + ((size_t)(y + (side - h) / 2) * (size_t)side + (size_t)((side - w) / 2)) * 4);
    return true;
}

} // namespace

// The Linux icon set: <out>/<N>x<N>/apps/icon.png for every size of the freedesktop hicolor theme up to the
// source's own (never scaled up), box-filtered from the PNG, plus <out>/icon.png, the source as it is. A
// .desktop file names the icon without an extension and the theme finds it by size.
int png_to_icons_main(const std::string& png_path, const std::string& out_dir)
{
    // The icon is square in the theme: a non-square source is fitted, centred,
    // on transparent (square_icon, shared with the .icns maker).
    std::vector<uint8_t> png, sq;
    int                  side = 0;
    if (!square_icon(png_path, png, sq, side))
        return 1;
    auto write = [&](const std::string& path, const std::vector<uint8_t>& bytes) {
        std::vector<uint8_t> old;
        if (read_file(path, old) && old == bytes)
            return true;
        std::ofstream o(path, std::ios::binary | std::ios::trunc);
        if (!o)
            return false;
        o.write((const char*)bytes.data(), (std::streamsize)bytes.size());
        return (bool)o;
    };
    std::filesystem::create_directories(out_dir);
    if (!write(out_dir + "/icon.png", png))
    {
        std::cerr << "dilc: cannot write " << out_dir << "/icon.png\n";
        return 1;
    }
    for (int n : { 16, 22, 24, 32, 48, 64, 96, 128, 192, 256, 384, 512 })
    {
        if (n > side)
            break;
        // Box filter on premultiplied alpha, so a transparent edge does not bleed its colour.
        const std::vector<uint8_t> out = box_scale(sq, side, n);
        const std::string dir = out_dir + "/" + std::to_string(n) + "x" + std::to_string(n) + "/apps";
        std::filesystem::create_directories(dir);
        if (!write(dir + "/icon.png", dil::encode_png(out.data(), n, n, 9)))
        {
            std::cerr << "dilc: cannot write " << dir << "/icon.png\n";
            return 1;
        }
    }
    return 0;
}

// The Mac's icon: an .icns at the sizes Finder and the Dock ask for, 16 to 1024 px with the Retina (@2x) types,
// each box-filtered from the source and none larger than it (the largest the source allows is used for the
// bigger types instead). Format: "icns", u32 BE total length, then { 4-char type, u32 BE length including
// these 8 bytes, data } per entry. The data is a PNG, but for the 16 and 32 px entries: those are ic04 and
// ic05, "ARGB" then the four channels each run-length packed, as iconutil writes them. A PNG there (under
// icp4, icp5) is read by macOS as raw pixels and drawn as noise in every list and title bar.
namespace
{
// One channel of an RGBA picture, packed the icns way: a byte below 128 is that many + 1 literal bytes,
// one from 128 up is the next byte repeated (it - 125) times, 3 to 130.
void icns_rle(std::vector<uint8_t>& out, const std::vector<uint8_t>& rgba, int channel)
{
    const size_t n = rgba.size() / 4;
    auto at = [&](size_t i) { return rgba[i * 4 + (size_t)channel]; };
    size_t i = 0;
    while (i < n)
    {
        size_t run = 1;
        while (i + run < n && run < 130 && at(i + run) == at(i))
            ++run;
        if (run >= 3)
        {
            out.push_back((uint8_t)(run + 125));
            out.push_back(at(i));
            i += run;
            continue;
        }
        // Literals, up to 128 of them, until a run of three starts.
        const size_t from = i;
        while (i < n && i - from < 128 && !(i + 2 < n && at(i) == at(i + 1) && at(i) == at(i + 2)))
            ++i;
        out.push_back((uint8_t)(i - from - 1));
        for (size_t k = from; k < i; ++k)
            out.push_back(at(k));
    }
}

std::vector<uint8_t> icns_argb(const std::vector<uint8_t>& rgba)
{
    std::vector<uint8_t> out = { 'A', 'R', 'G', 'B' };
    for (int channel : { 3, 0, 1, 2 })
        icns_rle(out, rgba, channel);
    return out;
}
} // namespace

int png_to_icns_main(const std::string& png_path, const std::string& icns_path)
{
    std::vector<uint8_t> png, sq;
    int side = 0;
    if (!square_icon(png_path, png, sq, side))
        return 1;
    struct Kind { const char* type; int px; bool argb; };
    static const Kind kKinds[] = { { "ic04", 16, true },   { "ic05", 32, true },   { "ic07", 128, false },
                                   { "ic08", 256, false }, { "ic09", 512, false }, { "ic10", 1024, false },
                                   { "ic11", 32, false },  { "ic12", 64, false },  { "ic13", 256, false },
                                   { "ic14", 512, false } };
    std::vector<uint8_t> icns = { 'i', 'c', 'n', 's', 0, 0, 0, 0 };
    auto be32 = [](std::vector<uint8_t>& v, uint32_t x) {
        v.push_back((uint8_t)(x >> 24)); v.push_back((uint8_t)(x >> 16)); v.push_back((uint8_t)(x >> 8)); v.push_back((uint8_t)x);
    };
    for (const Kind& k : kKinds)
    {
        if (k.px > side && k.px > 128)
            continue;   // never scaled up past what the source has, except the small sizes every icon needs
        // The source as it is only when it is that square already: a 512 x 300
        // one is put down fitted on its square (dilc review 2026-10-28b).
        const std::vector<uint8_t> enc = k.argb                          ? icns_argb(box_scale(sq, side, k.px))
                                         : k.px == side && is_square(png) ? png
                                                                          : dil::encode_png(box_scale(sq, side, k.px).data(), k.px, k.px, 9);
        icns.insert(icns.end(), k.type, k.type + 4);
        be32(icns, (uint32_t)(enc.size() + 8));
        icns.insert(icns.end(), enc.begin(), enc.end());
    }
    const uint32_t total = (uint32_t)icns.size();
    icns[4] = (uint8_t)(total >> 24); icns[5] = (uint8_t)(total >> 16); icns[6] = (uint8_t)(total >> 8); icns[7] = (uint8_t)total;
    std::vector<uint8_t> old;
    if (read_file(icns_path, old) && old == icns)
        return 0;
    std::ofstream out(icns_path, std::ios::binary | std::ios::trunc);
    if (!out)
    {
        std::cerr << "dilc: cannot write " << icns_path << "\n";
        return 1;
    }
    out.write((const char*)icns.data(), (std::streamsize)icns.size());
    return 0;
}

} // namespace dilc
