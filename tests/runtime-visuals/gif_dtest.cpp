// Checks DIL's GIF decoder against Pillow's, frame by frame, ported onto
// dil/test. Same cases as gif-test.cpp; each is now its
// own registered test instead of a line in one hand-rolled tally.
//
//   tests\runtime-visuals\gif-dtest.ps1
//
// GIF is lossless and palettised, so there is nothing to round: every pixel of
// every composed frame has to match exactly. make-gifs.py writes a .gif and,
// beside it, the reference: a .txt of width, height and delays, and one .rgba
// per frame of what Pillow's own decoder composed. Run from the directory it
// wrote into (gif-dtest.ps1 does this for you).
#include "dil/test/dil_test.h"

#include "dil/runtime/dil_gif.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

namespace {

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

struct GifRow { const char* tag; };

} // namespace

DIL_TEST_ROWS(Gif, decodes, GifRow, { "still" }, { "interlaced" }, { "animated" }, { "transparent" })
{
    const std::string base = row.tag;

    // What Pillow said: size, frame count, delays.
    FILE* meta = fopen((base + ".txt").c_str(), "r");
    VERIFY2(meta, "no reference");
    int want_w = 0, want_h = 0, want_n = 0;
    if (fscanf(meta, "%d %d %d", &want_w, &want_h, &want_n) != 3)
    {
        fclose(meta);
        FAIL("a reference that does not read");
    }
    std::vector<int> want_delay((size_t)want_n, 0);
    for (int i = 0; i < want_n; ++i)
        if (fscanf(meta, "%d", &want_delay[(size_t)i]) != 1)
            want_delay[(size_t)i] = 100;
    fclose(meta);

    std::vector<unsigned char> gif;
    VERIFY2(read_file(base + ".gif", gif), "no gif");

    std::vector<dil::GifFrame> frames;
    int w = 0, h = 0;
    std::string err;
    VERIFY2(dil::decode_gif(gif.data(), gif.size(), frames, w, h, err), err);

    char label[256];
    snprintf(label, sizeof(label), "%d x %d, %d frames (wanted %d x %d, %d)", w, h, (int)frames.size(),
             want_w, want_h, want_n);
    VERIFY2(w == want_w && h == want_h && (int)frames.size() == (size_t)want_n, label);

    long long differing = 0;
    int       worst_frame = -1;
    for (size_t i = 0; i < frames.size() && i < (size_t)want_n; ++i)
    {
        std::vector<unsigned char> want;
        char path[512];
        snprintf(path, sizeof(path), "%s.%d.rgba", base.c_str(), (int)i);
        if (!read_file(path, want))
            continue;

        long long bad = 0;
        const size_t n = frames[i].rgba.size() < want.size() ? frames[i].rgba.size() : want.size();
        for (size_t k = 0; k < n; ++k)
            if (frames[i].rgba[k] != want[k])
                ++bad;
        if (bad && worst_frame < 0)
            worst_frame = (int)i;
        differing += bad;

        snprintf(label, sizeof(label), "frame %d: %d ms (wanted %d)", (int)i, frames[i].delay_ms,
                 want_delay[i]);
        // Pillow reports the delay in milliseconds as the file has it; DIL
        // rounds a delay under a hundredth of a second up to a tenth of a
        // second, as every viewer does, so only a real delay is compared.
        EXPECT2(want_delay[i] <= 10 || frames[i].delay_ms == want_delay[i], label);
    }

    snprintf(label, sizeof(label), "%lld bytes differ (first at frame %d)", differing, worst_frame);
    EXPECT2(differing == 0, label);
}

DIL_TEST(Gif, max_frames_stops_after_the_first)
{
    // Only the first frame, which is what a still Image asks for.
    std::vector<unsigned char> gif;
    VERIFY2(read_file("animated.gif", gif), "no animated.gif");

    std::vector<dil::GifFrame> frames;
    int w = 0, h = 0;
    std::string err;
    const bool ok = dil::decode_gif(gif.data(), gif.size(), frames, w, h, err, 1);
    EXPECT2(ok && frames.size() == 1, "max_frames 1 stops after the first frame");
}

DIL_TEST(Gif, a_frame_past_the_canvas)
{
    // A frame larger than the canvas it is drawn on, as encoders in the wild
    // write: cut to the canvas, as browsers do, rather than refused. Made by
    // shrinking still.gif's canvas to 80 x 48 under its 96 x 64 frame; what
    // comes out is the top-left of the whole picture.
    std::vector<unsigned char> gif, whole;
    VERIFY2(read_file("still.gif", gif) && read_file("still.0.rgba", whole) &&
                whole.size() == 96u * 64u * 4u,
            "still.gif and its reference could be read");

    gif[6] = 80; gif[7] = 0;
    gif[8] = 48; gif[9] = 0;
    std::vector<dil::GifFrame> frames;
    int w = 0, h = 0;
    std::string err;
    const bool ok = dil::decode_gif(gif.data(), gif.size(), frames, w, h, err, 0);
    VERIFY2(ok && w == 80 && h == 48 && frames.size() == 1,
            "a frame past the canvas decodes, at the canvas's size");
    bool same = frames[0].rgba.size() == 80u * 48u * 4u;
    for (int y = 0; same && y < 48; ++y)
        same = memcmp(&frames[0].rgba[(size_t)y * 80 * 4], &whole[(size_t)y * 96 * 4], 80 * 4) == 0;
    EXPECT2(same, "...cut to the canvas: the top-left of the whole frame");
}

DIL_TEST(Gif, truncation_and_corruption)
{
    std::vector<unsigned char> gif;
    VERIFY2(read_file("animated.gif", gif), "no animated.gif");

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
                EXPECT2(f.rgba.size() == (size_t)w * h * 4, "a prefix produced a frame of the wrong size");
    }
    char label[160];
    snprintf(label, sizeof(label), "truncation: %d of %d prefixes refused", refused, prefixes);
    EXPECT2(refused > prefixes / 2, label);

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
        (void)ok;
        ++survived;   // it must not crash; either answer is allowed
    }
    snprintf(label, sizeof(label), "corruption: survived %d of %d flipped bytes", survived, tries);
    EXPECT2(survived == tries, label);
}

namespace {

// A GIF written here rather than by make-gifs.py: frames anywhere (some past
// the canvas), every disposal, and transparency, from a fixed seed. The LZW is
// the plainest there is: 9-bit literals, a clear code every 200 so the code size
// never grows.
struct GifWriter
{
    std::vector<unsigned char> v;
    void u8(int b) { v.push_back((unsigned char)b); }
    void u16(int x) { u8(x & 255); u8(x >> 8); }
    void pixels(const std::vector<unsigned char>& px)
    {
        std::vector<unsigned char> bytes;
        unsigned acc = 0;
        int      have = 0;
        auto put = [&](int code) {
            acc |= (unsigned)code << have;
            for (have += 9; have >= 8; have -= 8, acc >>= 8)
                bytes.push_back((unsigned char)acc);
        };
        put(256);
        for (size_t i = 0; i < px.size(); ++i)
        {
            if (i && i % 200 == 0)
                put(256);
            put(px[i]);
        }
        put(257);
        if (have)
            bytes.push_back((unsigned char)acc);
        u8(8);
        for (size_t i = 0; i < bytes.size(); i += 255)
        {
            const size_t n = bytes.size() - i < 255 ? bytes.size() - i : 255;
            u8((int)n);
            v.insert(v.end(), bytes.begin() + (long)i, bytes.begin() + (long)(i + n));
        }
        u8(0);
    }
};

} // namespace

DIL_TEST(Gif, disposal_puts_back_what_was_under_a_frame)
{
    // The composition, worked out the long way: the whole canvas kept before a
    // frame that asks to be undone, and put back after it.
    unsigned seed = 9;
    auto rnd = [&](int n) {
        seed = seed * 1103515245u + 12345u;
        return (int)((seed >> 8) % (unsigned)n);
    };
    int bad = 0;
    for (int round = 0; round < 200; ++round)
    {
        const int  w = 1 + rnd(24), h = 1 + rnd(24), bg = rnd(256);
        GifWriter  g;
        for (const char* c = "GIF89a"; *c; ++c)
            g.u8(*c);
        g.u16(w);
        g.u16(h);
        g.u8(0x87);
        g.u8(bg);
        g.u8(0);
        std::vector<unsigned char> pal(768);
        for (unsigned char& c : pal)
            c = (unsigned char)rnd(256);
        g.v.insert(g.v.end(), pal.begin(), pal.end());

        std::vector<std::vector<unsigned char>> want;
        std::vector<unsigned char> canvas((size_t)w * h * 4, 0), saved;
        int last_disposal = 0, lx = 0, ly = 0, lw = 0, lh = 0, last_tr = -1;
        const int frames = 1 + rnd(7);
        for (int f = 0; f < frames; ++f)
        {
            const int disposal = rnd(4), tr = rnd(2) ? rnd(256) : -1;
            const int fx = rnd(w + 3), fy = rnd(h + 3), fw = 1 + rnd(w), fh = 1 + rnd(h);
            g.u8(0x21); g.u8(0xF9); g.u8(4); g.u8((disposal << 2) | (tr >= 0 ? 1 : 0));
            g.u16(5); g.u8(tr >= 0 ? tr : 0); g.u8(0);
            g.u8(0x2C); g.u16(fx); g.u16(fy); g.u16(fw); g.u16(fh); g.u8(0);
            std::vector<unsigned char> px((size_t)fw * fh);
            for (unsigned char& p : px)
                p = (unsigned char)(tr >= 0 && rnd(3) == 0 ? tr : rnd(256));
            g.pixels(px);

            if (last_disposal == 2)
                for (int y = ly; y < ly + lh && y < h; ++y)
                    for (int x = lx; x < lx + lw && x < w; ++x)
                        for (int k = 0; k < 4; ++k)
                            canvas[((size_t)y * w + x) * 4 + k] =
                                last_tr >= 0 ? 0 : (k == 3 ? 255 : pal[(size_t)bg * 3 + k]);
            if (last_disposal == 3 && !saved.empty())
                canvas = saved;
            saved.clear();
            if (disposal == 3)
                saved = canvas;
            for (int y = 0; y < fh; ++y)
                for (int x = 0; x < fw; ++x)
                {
                    const int idx = px[(size_t)y * fw + x];
                    if (fx + x >= w || fy + y >= h || idx == tr)
                        continue;
                    unsigned char* o = &canvas[((size_t)(fy + y) * w + fx + x) * 4];
                    o[0] = pal[(size_t)idx * 3];
                    o[1] = pal[(size_t)idx * 3 + 1];
                    o[2] = pal[(size_t)idx * 3 + 2];
                    o[3] = 255;
                }
            want.push_back(canvas);
            last_disposal = disposal;
            lx = fx; ly = fy; lw = fw; lh = fh; last_tr = tr;
        }
        g.u8(0x3B);

        std::vector<dil::GifFrame> got;
        int gw = 0, gh = 0;
        std::string err;
        bool same = dil::decode_gif(g.v.data(), g.v.size(), got, gw, gh, err) && got.size() == want.size();
        for (size_t i = 0; same && i < got.size(); ++i)
            same = got[i].rgba == want[i];
        // The frame-at-a-time reader too, round the loop and back.
        std::unique_ptr<dil::FrameReader> r = dil::open_gif(g.v.data(), g.v.size(), err);
        for (int i = 0; same && r && i < 2 * frames; ++i)
            same = r->next(err) && memcmp(r->canvas(), want[(size_t)(i % frames)].data(), want[0].size()) == 0;
        if (!same)
            ++bad;
    }
    COMPARE(bad, 0);
}
