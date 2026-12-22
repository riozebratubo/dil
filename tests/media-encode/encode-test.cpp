// dil_deflate / dil_png_write / dil_jpeg_write round trips, through DIL's own
// decoders (dil_png.cpp's inflate, dil_jpeg.cpp):
//   - PNG: every pixel back exactly, for pictures that exercise the stored
//     path (noise), the one-symbol codes (a flat colour), long matches
//     (stripes), odd sizes (1x1, 3x2) and a 1200x800 graph-like picture;
//     smaller than raw for the compressible ones.
//   - JPEG: decodes, same size, PSNR over 30 dB at quality 90 for a smooth
//     picture, and a flat colour within 3 of itself.
//   - deflate levels 0, 1, 6, 9 all decode (through a PNG), 9 no bigger than 1.
// Run by encode-test.ps1.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_qr.h"
#include "dil/runtime/dil_jpeg.h"
#include "dil/runtime/dil_png.h"

static int g_checks = 0, g_failed = 0;

static void check(bool ok, const std::string& what)
{
    ++g_checks;
    if (!ok)
    {
        ++g_failed;
        std::printf("FAIL %s\n", what.c_str());
    }
}

using Img = std::vector<uint8_t>;

static Img make(int w, int h, int kind, unsigned seed = 1)
{
    Img px((size_t)w * h * 4);
    unsigned r = seed;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            uint8_t* p = &px[((size_t)y * w + x) * 4];
            switch (kind)
            {
            case 0:   // noise, alpha too
                for (int c = 0; c < 4; ++c)
                {
                    r   = r * 1103515245u + 12345u;
                    p[c] = (uint8_t)(r >> 16);
                }
                break;
            case 1:   // flat
                p[0] = 30; p[1] = 120; p[2] = 200; p[3] = 255;
                break;
            case 2:   // stripes
                p[0] = p[1] = p[2] = (uint8_t)((x / 7 + y / 5) % 2 ? 240 : 20);
                p[3] = 255;
                break;
            case 3:   // a graph: white, grid lines, a curve
            {
                const bool grid  = x % 80 == 0 || y % 60 == 0;
                const int  cy    = (int)(h - 1 - (h - 40) * (1.0 - std::exp(-x / 300.0)));
                const bool curve = std::abs(y - cy) <= 2;
                const uint8_t v  = curve ? 60 : grid ? 210 : 255;
                p[0] = curve ? 200 : v; p[1] = v; p[2] = curve ? 40 : v; p[3] = 255;
                break;
            }
            default:  // smooth gradient
                p[0] = (uint8_t)(x * 255 / (w > 1 ? w - 1 : 1));
                p[1] = (uint8_t)(y * 255 / (h > 1 ? h - 1 : 1));
                p[2] = (uint8_t)((x + y) * 255 / (w + h > 2 ? w + h - 2 : 1));
                p[3] = 255;
                break;
            }
        }
    return px;
}

static void png_round_trip(int w, int h, int kind, const char* name, bool compressible, int level = 6)
{
    const Img            px  = make(w, h, kind);
    std::vector<uint8_t> png = dil::encode_png(px.data(), w, h, level);
    std::vector<uint8_t> back;
    int                  bw = 0, bh = 0;
    std::string          err;
    const bool ok = dil::decode_png(png.data(), png.size(), back, bw, bh, err);
    const std::string tag = std::string("png ") + name + " level " + std::to_string(level);
    check(ok, tag + " decodes: " + err);
    if (!ok)
        return;
    check(bw == w && bh == h, tag + " size");
    check(back == px, tag + " pixels exact");
    if (compressible)
        check(png.size() < px.size() / 2, tag + " compresses (" + std::to_string(png.size()) + " of " +
                                               std::to_string(px.size()) + ")");
}

static double psnr(const Img& a, const Img& b)
{
    double mse = 0.0;
    size_t n   = 0;
    for (size_t i = 0; i < a.size(); i += 4)
        for (int c = 0; c < 3; ++c)
        {
            const double d = (double)a[i + c] - b[i + c];
            mse += d * d;
            ++n;
        }
    mse /= (double)n;
    return mse <= 0.0 ? 99.0 : 10.0 * std::log10(255.0 * 255.0 / mse);
}

int main()
{
    png_round_trip(1, 1, 1, "1x1 flat", false);
    png_round_trip(3, 2, 0, "3x2 noise", false);
    png_round_trip(64, 64, 0, "64x64 noise", false);
    png_round_trip(200, 100, 1, "flat", true);
    png_round_trip(300, 200, 2, "stripes", true);
    png_round_trip(1200, 800, 3, "graph", true);
    png_round_trip(257, 131, 4, "gradient", false);
    for (int level : { 0, 1, 6, 9 })
        png_round_trip(320, 240, 3, "graph", level > 0, level);
    {
        const Img px = make(1200, 800, 3);
        check(dil::encode_png(px.data(), 1200, 800, 9).size() <= dil::encode_png(px.data(), 1200, 800, 1).size(),
              "png level 9 no bigger than level 1");
    }

    for (int kind : { 4, 1, 3 })
    {
        const int w = kind == 3 ? 300 : 123, h = kind == 3 ? 200 : 77;
        const Img px = make(w, h, kind);
        std::vector<uint8_t> jpg = dil::encode_jpeg(px.data(), w, h, 90);
        std::vector<uint8_t> back;
        int                  bw = 0, bh = 0;
        std::string          err;
        const bool ok = dil::decode_jpeg(jpg.data(), jpg.size(), back, bw, bh, err);
        const std::string tag = "jpeg kind " + std::to_string(kind);
        check(ok, tag + " decodes: " + err);
        if (!ok)
            continue;
        check(bw == w && bh == h, tag + " size");
        const double q = psnr(px, back);
        check(q > (kind == 3 ? 28.0 : 30.0), tag + " psnr " + std::to_string(q));
        if (kind == 1)
            check(std::abs((int)back[0] - 30) <= 3 && std::abs((int)back[1] - 120) <= 3 &&
                      std::abs((int)back[2] - 200) <= 3,
                  tag + " flat colour kept");
    }

    // For encode-test.ps1's second opinion (Python's zlib and PIL, which share
    // no code with DIL): the same pictures, written out.
    {
        const Img graph = make(1200, 800, 3), noise = make(64, 64, 0), grad = make(257, 131, 4);
        check(dil::write_image_file("encode-graph.png", graph.data(), 1200, 800), "write graph png");
        check(dil::write_image_file("encode-noise.png", noise.data(), 64, 64), "write noise png");
        check(dil::write_image_file("encode-grad.jpg", grad.data(), 257, 131, 90), "write gradient jpg");
        FILE* f = std::fopen("encode-raw.bin", "wb");
        if (f)
        {
            std::fwrite(graph.data(), 1, graph.size(), f);
            std::fclose(f);
        }
    }

    // QR codes (dil_qr.h): matrices pinned to ones zxing-cpp read back as the
    // text, at each level and across versions with and without the version
    // block; and what does not fit is refused.
    {
        auto fnv = [](const dil::QrCode& q) {
            unsigned long long h = 1469598103934665603ull;
            for (uint8_t m : q.modules)
            {
                h ^= m;
                h *= 1099511628211ull;
            }
            return h;
        };
        const std::string link = "sample://pair?h=192.168.0.10,10.0.0.5&p=47800&id=0123456789abcdef01234567&c=123456&n=LAPTOP";
        const struct
        {
            std::string        text;
            dil::QrLevel       level;
            int                version;
            unsigned long long hash;
        } golden[] = {
            { "HELLO", dil::QrLevel::Low, 1, 0x0905b5a7d92a4de9ull },   // raised to High: it still fits version 1
            { link, dil::QrLevel::Low, 5, 0x28efca769a5006e1ull },
            { link, dil::QrLevel::Medium, 6, 0x5c0fbbea6ff75550ull },
            { link, dil::QrLevel::Quartile, 8, 0x05de5dcdfe4ab283ull },
            { link, dil::QrLevel::High, 9, 0x606a198166b306acull },
            { std::string(400, 'x') + "end", dil::QrLevel::Medium, 15, 0xdfe3e6116364aa85ull },
        };
        for (const auto& g : golden)
        {
            const dil::QrCode q = dil::encode_qr(g.text, g.level);
            check(q.version == g.version && q.size == 17 + 4 * g.version, "qr version " + std::to_string(g.version));
            check(fnv(q) == g.hash, "qr matrix v" + std::to_string(g.version));
        }
        check(!dil::encode_qr(std::string(1500, 'q'), dil::QrLevel::High).valid(), "qr too long for version 40");
        std::vector<uint8_t> rgba;
        int                  w = 0, h = 0;
        dil::qr_to_rgba(dil::encode_qr("HELLO"), 3, rgba, w, h);
        check(w == (21 + 8) * 3 && h == w && rgba[0] == 255 && rgba[((size_t)(4 * 3) * w + 4 * 3) * 4] == 0,
              "qr rgba: quiet zone white, finder corner dark");
    }

    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
