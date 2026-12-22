// Checks DIL's WebP decoder against libwebp's (through Pillow), frame by frame.
//
//   tests\media-image-formats\webp-test.ps1
//
// make-webps.py writes the files and, beside each, the RGBA of every composed
// frame as libwebp makes it. DIL's decoder does what libwebp does -- the same
// upsampling, the same YUV arithmetic, the same blending -- so every pixel of
// every frame has to match exactly, lossy or not.

#include "dil/runtime/dil_webp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fstream>
#include <string>
#include <vector>

namespace {

int checks = 0, failures = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (ok)
        return;
    ++failures;
    printf("FAIL %s\n", what.c_str());
}

bool read_file(const std::string& path, std::vector<unsigned char>& out)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize((size_t)(n > 0 ? n : 0));
    const size_t got = n > 0 ? fread(out.data(), 1, (size_t)n, f) : 0;
    fclose(f);
    return got == out.size();
}

void compare(const std::string& what, const unsigned char* got, const std::vector<unsigned char>& want,
             int w, int h)
{
    size_t bad = 0, first = (size_t)-1;
    int worst = 0;
    for (size_t i = 0; i < want.size(); ++i)
    {
        const int d = abs((int)got[i] - (int)want[i]);
        if (d)
        {
            if (first == (size_t)-1)
                first = i;
            ++bad;
            if (d > worst)
                worst = d;
        }
    }
    if (bad)
    {
        const size_t px = first / 4;
        printf("  %s: %zu of %zu bytes differ, by up to %d; first at (%d, %d) channel %d: %d, not %d\n",
               what.c_str(), bad, want.size(), worst, (int)(px % (size_t)w), (int)(px / (size_t)w),
               (int)(first % 4), got[first], want[first]);
    }
    (void)h;
    check(bad == 0, what + " pixels");
}

void one(const std::string& dir, const std::string& name)
{
    const std::string base = dir + "/" + name;
    std::ifstream txt(base + ".txt");
    int w = 0, h = 0, n = 0;
    txt >> w >> h >> n;
    std::vector<int> durations((size_t)n);
    for (int i = 0; i < n; ++i)
        txt >> durations[(size_t)i];

    std::vector<unsigned char> file;
    if (!read_file(base + ".webp", file))
    {
        check(false, name + ": cannot read the file");
        return;
    }

    int iw = 0, ih = 0, in = 0;
    std::string err;
    check(dil::webp_info(file.data(), file.size(), iw, ih, in, err), name + ": webp_info " + err);
    check(iw == w && ih == h && in == n, name + ": webp_info size and frame count");

    std::unique_ptr<dil::FrameReader> r = dil::open_webp(file.data(), file.size(), err);
    check(r != nullptr, name + ": open " + err);
    if (!r)
        return;
    check(r->width() == w && r->height() == h, name + ": size");
    check(r->frame_count() == n, name + ": frame count");

    for (int i = 0; i < n; ++i)
    {
        const std::string what = name + " frame " + std::to_string(i);
        check(r->delay_ms(i) == dil::shown_delay_ms(durations[(size_t)i]) || n == 1, what + " delay");
        if (!r->next(err))
        {
            check(false, what + ": " + err);
            return;
        }
        std::vector<unsigned char> want;
        if (!read_file(base + "." + std::to_string(i) + ".rgba", want) ||
            want.size() != (size_t)w * h * 4)
        {
            check(false, what + ": no reference");
            return;
        }
        compare(what, r->canvas(), want, w, h);
    }

    // Round again, and seek back: an animation has to come out the same the
    // second time, and from a rewind.
    if (n > 1)
    {
        check(r->seek(n - 1, err) && r->seek(1, err), name + ": seek " + err);
        std::vector<unsigned char> want;
        read_file(base + ".1.rgba", want);
        compare(name + " frame 1 after seeking back", r->canvas(), want, w, h);
    }

    std::vector<unsigned char> still;
    int sw = 0, sh = 0;
    check(dil::decode_webp(file.data(), file.size(), still, sw, sh, err), name + ": decode_webp " + err);
    std::vector<unsigned char> want0;
    read_file(base + ".0.rgba", want0);
    if (still.size() == want0.size())
        compare(name + " decode_webp", still.data(), want0, w, h);
    else
        check(false, name + ": decode_webp size");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        printf("usage: webp-test <dir made by make-webps.py>\n");
        return 2;
    }
    const std::string dir = argv[1];
    std::ifstream list(dir + "/list.txt");
    std::string name;
    while (std::getline(list, name))
        if (!name.empty())
        {
            const int before = failures;
            one(dir, name);
            printf("%s %s\n", failures == before ? "ok  " : "FAIL", name.c_str());
        }

    // Not a WebP, and cut short: refused, not crashed on.
    {
        std::string err;
        const unsigned char junk[] = "RIFF\x10\0\0\0WEBPVP8 \x04\0\0\0abcd";
        std::vector<unsigned char> px;
        int w = 0, h = 0;
        check(!dil::decode_webp(junk, sizeof(junk) - 1, px, w, h, err) && !err.empty(), "junk refused");

        // A simple WebP (no VP8X) whose header asks for 16383 x 16383: refused
        // from the header, before 1 GB of canvas is allocated for it.
        const unsigned char huge_lossy[] = { 'R', 'I', 'F', 'F', 22, 0, 0, 0, 'W', 'E', 'B', 'P',
                                             'V', 'P', '8', ' ', 10, 0, 0, 0,
                                             0x10, 0, 0, 0x9D, 0x01, 0x2A, 0xFF, 0x3F, 0xFF, 0x3F };
        const unsigned char huge_lossless[] = { 'R', 'I', 'F', 'F', 18, 0, 0, 0, 'W', 'E', 'B', 'P',
                                                'V', 'P', '8', 'L', 5, 0, 0, 0,
                                                0x2F, 0xFF, 0xFF, 0xFF, 0x0F, 0 };
        int fn = 0;
        check(!dil::webp_info(huge_lossy, sizeof(huge_lossy), w, h, fn, err) && !err.empty(),
              "16383 x 16383 lossy refused from its header");
        check(!dil::webp_info(huge_lossless, sizeof(huge_lossless), w, h, fn, err) && !err.empty(),
              "16383 x 16383 lossless refused from its header");
        check(!dil::decode_webp(huge_lossy, sizeof(huge_lossy), px, w, h, err) && px.empty(),
              "16383 x 16383 lossy not decoded");
        check(dil::open_webp(huge_lossless, sizeof(huge_lossless), err) == nullptr,
              "16383 x 16383 lossless not opened");

        // Review 2026-11-02h: a VP8X chunk whose size runs past the file is
        // refused as broken -- unchecked, `p` was moved by it, on a 32-bit
        // build back before the buffer, which the chunk walk then read.
        unsigned char vp8x[40] = { 'R', 'I', 'F', 'F', 32, 0, 0, 0, 'W', 'E', 'B', 'P',
                                   'V', 'P', '8', 'X', 0x00, 0xFF, 0xFF, 0xFF };
        check(!dil::decode_webp(vp8x, sizeof(vp8x), px, w, h, err) && err.find("VP8X") != std::string::npos,
              "a VP8X size past the file is a broken VP8X chunk (" + err + ")");
        vp8x[16] = 0xFF;   // 0xFFFFFFFF: 8 + n + pad wraps a 32-bit size_t
        check(!dil::decode_webp(vp8x, sizeof(vp8x), px, w, h, err) && err.find("VP8X") != std::string::npos,
              "a VP8X size of 4 GB - 1 is refused too (" + err + ")");

        // Review 2026-11-05c: an animated VP8X canvas of 65536 x 65536. Its
        // sides are 24-bit, and on a 32-bit build their size_t product wrapped
        // to 0, passed the size check, and the reader copied each frame into
        // an empty canvas. Refused as too large, on every build.
        const unsigned char wide[] = { 'R', 'I', 'F', 'F', 22, 0, 0, 0, 'W', 'E', 'B', 'P',
                                       'V', 'P', '8', 'X', 10, 0, 0, 0,
                                       0x02, 0, 0, 0, 0xFF, 0xFF, 0x00, 0xFF, 0xFF, 0x00 };
        check(!dil::webp_info(wide, sizeof(wide), w, h, fn, err) && err.find("too large") != std::string::npos,
              "a 65536 x 65536 VP8X canvas is too large (" + err + ")");
        check(dil::open_webp(wide, sizeof(wide), err) == nullptr, "a 65536 x 65536 VP8X canvas is not opened");
        std::vector<unsigned char> file;
        if (read_file(dir + "/lossy_q75.webp", file))
            for (size_t cut = 12; cut < file.size(); cut += file.size() / 7 + 1)
            {
                std::vector<unsigned char> part(file.begin(), file.begin() + (long)cut);
                // Either a clear refusal or a picture: never a crash.
                dil::decode_webp(part.data(), part.size(), px, w, h, err);
            }
        if (read_file(dir + "/lossless_photo.webp", file))
            for (size_t cut = 12; cut < file.size(); cut += file.size() / 7 + 1)
            {
                std::vector<unsigned char> part(file.begin(), file.begin() + (long)cut);
                dil::decode_webp(part.data(), part.size(), px, w, h, err);
            }
    }

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
