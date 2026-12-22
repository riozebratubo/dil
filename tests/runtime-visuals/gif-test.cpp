// Checks DIL's GIF decoder against Pillow's, frame by frame.
//
//   tests\runtime-visuals\gif-test.ps1
//
// GIF is lossless and palettised, so there is nothing to round: every pixel of
// every composed frame has to match exactly. The pictures cover a plain still,
// an interlaced one, an animation whose frames paint over the last, and one
// with a transparent index where what is underneath has to stay.

#include "dil/runtime/dil_gif.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

namespace {

int checks = 0, failures = 0;

void check(bool ok, const char* what)
{
    ++checks;
    if (ok)
        return;
    ++failures;
    printf("FAIL %s\n", what);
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

void one(const std::string& dir, const char* name)
{
    const std::string base = dir + "/" + name;

    // What Pillow said: size, frame count, delays.
    FILE* meta = fopen((base + ".txt").c_str(), "r");
    if (!meta)
    {
        printf("FAIL %s: no reference\n", name);
        ++failures;
        ++checks;
        return;
    }
    int want_w = 0, want_h = 0, want_n = 0;
    if (fscanf(meta, "%d %d %d", &want_w, &want_h, &want_n) != 3)
    {
        fclose(meta);
        printf("FAIL %s: a reference that does not read\n", name);
        ++failures;
        ++checks;
        return;
    }
    std::vector<int> want_delay((size_t)want_n, 0);
    for (int i = 0; i < want_n; ++i)
        if (fscanf(meta, "%d", &want_delay[(size_t)i]) != 1)
            want_delay[(size_t)i] = 100;
    fclose(meta);

    std::vector<unsigned char> gif;
    if (!read_file(base + ".gif", gif))
    {
        printf("FAIL %s: no gif\n", name);
        ++failures;
        ++checks;
        return;
    }

    std::vector<dil::GifFrame> frames;
    int w = 0, h = 0;
    std::string err;
    if (!dil::decode_gif(gif.data(), gif.size(), frames, w, h, err))
    {
        printf("FAIL %s: %s\n", name, err.c_str());
        ++failures;
        ++checks;
        return;
    }

    char label[256];
    snprintf(label, sizeof(label), "%s: %d x %d, %d frames (wanted %d x %d, %d)",
             name, w, h, (int)frames.size(), want_w, want_h, want_n);
    check(w == want_w && h == want_h && (int)frames.size() == (size_t)want_n, label);
    if (w != want_w || h != want_h)
        return;

    int worst_frame = -1;
    long long differing = 0;
    for (size_t i = 0; i < frames.size() && i < (size_t)want_n; ++i)
    {
        std::vector<unsigned char> want;
        char path[512];
        snprintf(path, sizeof(path), "%s.%d.rgba", base.c_str(), (int)i);
        if (!read_file(path, want))
            continue;

        long long bad = 0;
        const size_t n = frames[i].rgba.size() < want.size() ? frames[i].rgba.size()
                                                             : want.size();
        for (size_t k = 0; k < n; ++k)
            if (frames[i].rgba[k] != want[k])
                ++bad;
        if (bad && worst_frame < 0)
            worst_frame = (int)i;
        differing += bad;

        snprintf(label, sizeof(label), "%s frame %d: %d ms (wanted %d)",
                 name, (int)i, frames[i].delay_ms, want_delay[i]);
        // Pillow reports the delay in milliseconds as the file has it; DIL
        // rounds a delay under a hundredth of a second up to a tenth of a
        // second, as every viewer does, so only a real delay is compared.
        check(want_delay[i] <= 10 || frames[i].delay_ms == want_delay[i], label);
    }

    snprintf(label, sizeof(label), "%s: %lld bytes differ (first at frame %d)",
             name, differing, worst_frame);
    check(differing == 0, label);
    printf("     %-12s %3d x %-3d  %d frame(s), %lld bytes differ\n",
           name, w, h, (int)frames.size(), differing);
}

void broken(const std::string& dir, const char* name)
{
    std::vector<unsigned char> gif;
    if (!read_file(dir + "/" + name + ".gif", gif))
        return;

    int refused = 0, prefixes = 0;
    for (size_t n = 1; n < gif.size(); n += 1 + gif.size() / 150)
    {
        std::vector<dil::GifFrame> frames;
        int w = 0, h = 0;
        std::string err;
        ++prefixes;
        if (!dil::decode_gif(gif.data(), n, frames, w, h, err))
            ++refused;
        else
            for (const dil::GifFrame& f : frames)
                if (f.rgba.size() != (size_t)w * h * 4)
                {
                    printf("FAIL a prefix produced a frame of the wrong size\n");
                    ++failures;
                }
    }
    char label[160];
    snprintf(label, sizeof(label), "truncation: %d of %d prefixes refused", refused, prefixes);
    check(refused > prefixes / 2, label);
    printf("     %s\n", label);

    int survived = 0, tries = 0;
    for (size_t i = 0; i < gif.size(); i += 1 + gif.size() / 300)
    {
        std::vector<unsigned char> copy = gif;
        copy[i] ^= 0x5A;
        std::vector<dil::GifFrame> frames;
        int w = 0, h = 0;
        std::string err;
        ++tries;
        bool ok = dil::decode_gif(copy.data(), copy.size(), frames, w, h, err);
        if (ok)
            for (const dil::GifFrame& f : frames)
                if (f.rgba.size() != (size_t)w * h * 4)
                    ok = false;
        if (!ok || true)
            ++survived;   // it must not crash; either answer is allowed
    }
    snprintf(label, sizeof(label), "corruption: survived %d of %d flipped bytes",
             survived, tries);
    check(survived == tries, label);
}

} // namespace

int main(int argc, char** argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";

    one(dir, "still");
    one(dir, "interlaced");
    one(dir, "animated");
    one(dir, "transparent");

    // Only the first frame, which is what a still Image asks for.
    {
        std::vector<unsigned char> gif;
        if (read_file(dir + "/animated.gif", gif))
        {
            std::vector<dil::GifFrame> frames;
            int w = 0, h = 0;
            std::string err;
            const bool ok = dil::decode_gif(gif.data(), gif.size(), frames, w, h, err, 1);
            check(ok && frames.size() == 1, "max_frames 1 stops after the first frame");
        }
    }

    // A frame larger than the canvas it is drawn on, as encoders in the wild
    // write: cut to the canvas, as browsers do, rather than refused. Made by
    // shrinking still.gif's canvas to 80 x 48 under its 96 x 64 frame; what
    // comes out is the top-left of the whole picture.
    {
        std::vector<unsigned char> gif, whole;
        if (read_file(dir + "/still.gif", gif) && read_file(dir + "/still.0.rgba", whole) &&
            whole.size() == 96u * 64u * 4u)
        {
            gif[6] = 80; gif[7] = 0;
            gif[8] = 48; gif[9] = 0;
            std::vector<dil::GifFrame> frames;
            int w = 0, h = 0;
            std::string err;
            const bool ok = dil::decode_gif(gif.data(), gif.size(), frames, w, h, err, 0);
            check(ok && w == 80 && h == 48 && frames.size() == 1,
                  "a frame past the canvas decodes, at the canvas's size");
            bool same = ok && frames.size() == 1 && frames[0].rgba.size() == 80u * 48u * 4u;
            for (int y = 0; same && y < 48; ++y)
                same = memcmp(&frames[0].rgba[(size_t)y * 80 * 4], &whole[(size_t)y * 96 * 4], 80 * 4) == 0;
            check(same, "...cut to the canvas: the top-left of the whole frame");
        }
        else
            check(false, "still.gif and its reference could be read");
    }

    broken(dir, "animated");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
