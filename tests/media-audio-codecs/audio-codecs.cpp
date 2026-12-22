// dil::audio's encoders: a 2 s 440 Hz tone with a
// speech-like envelope, at 48 kHz stereo (what a phone's microphone path may
// hand over), encoded to Ogg Opus (16 kHz mono, 24 kbit/s) and MP3 (16 kHz
// mono, 32 kbit/s). The Opus is decoded back by DIL's own decoder and checked:
// its length is exact (pre-skip and the last page's granule trimmed) and the
// tone is still 440 Hz. Writes test.opus and test.mp3 for second-opinion.py,
// which reads both with libsndfile.
//
//   .\tests\media-audio-codecs\audio-codecs.ps1

#include "dil/audio/dil_audio.h"
#include "dil/audio/dil_audio_codec.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

// open_source()'s asset lookups, which this program never asks for: the host
// defines them in an app.
namespace dil {
bool read_asset(const char*, std::vector<unsigned char>&) { return false; }
namespace desktop {
const std::vector<std::string>& asset_roots()
{
    static const std::vector<std::string> none;
    return none;
}
} // namespace desktop
} // namespace dil

using namespace dil::audio;

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

// The tone's frequency from its zero crossings over the middle second.
double frequency(const std::vector<float>& mono, int rate)
{
    const size_t a = mono.size() / 4, b = mono.size() * 3 / 4;
    int          crossings = 0;
    for (size_t i = a + 1; i < b; ++i)
        if ((mono[i - 1] < 0) != (mono[i] < 0))
            ++crossings;
    return crossings / 2.0 / ((double)(b - a) / rate);
}

double rms(const std::vector<float>& v)
{
    double s = 0;
    for (float x : v)
        s += (double)x * x;
    return v.empty() ? 0 : std::sqrt(s / v.size());
}

bool write_file(const char* name, const std::string& bytes)
{
    FILE* f = fopen(name, "wb");
    if (!f)
        return false;
    fwrite(bytes.data(), 1, bytes.size(), f);
    fclose(f);
    return true;
}

} // namespace

int main()
{
    const int          rate = 48000, frames = 2 * rate;
    std::vector<float> pcm((size_t)frames * 2);
    for (int i = 0; i < frames; ++i)
    {
        const double t   = (double)i / rate;
        const double env = 0.35 * (0.6 + 0.4 * std::sin(2 * M_PI * 3 * t));   // syllables, roughly
        const float  v   = (float)(env * std::sin(2 * M_PI * 440 * t));
        pcm[(size_t)i * 2] = pcm[(size_t)i * 2 + 1] = v;
    }

    // ---- Opus ---------------------------------------------------------------
    std::string ogg, error;
    OpusOptions oo;
    check(encode_opus(pcm.data(), frames, rate, 2, oo, ogg, error), "encode_opus " + error);
    check(ogg.size() > 4000 && ogg.size() < 9000,
          "Opus size about 24 kbit/s over 2 s: " + std::to_string(ogg.size()) + " bytes");
    check(ogg.compare(0, 4, "OggS") == 0 && ogg.find("OpusHead") != std::string::npos &&
              ogg.find("OpusTags") != std::string::npos,
          "an Ogg Opus stream");
    write_file("test.opus", ogg);

    std::vector<float> back;
    int                brate = 0, bch = 0;
    check(decode_all(memory_reader(std::vector<uint8_t>(ogg.begin(), ogg.end())), back, brate, bch, error),
          "decode_all of the Opus " + error);
    check(brate == 48000 && bch == 1, "decoded as 48 kHz mono (" + std::to_string(brate) + ", " +
                                          std::to_string(bch) + ")");
    check(back.size() == (size_t)frames,
          "exactly the input's length after trimming (" + std::to_string(back.size()) + " of " +
              std::to_string(frames) + ")");
    const double f = frequency(back, brate);
    check(std::fabs(f - 440) < 5, "still 440 Hz: " + std::to_string(f));
    std::vector<float> mono_in((size_t)frames);
    for (int i = 0; i < frames; ++i)
        mono_in[(size_t)i] = pcm[(size_t)i * 2];
    const double ratio = rms(back) / rms(mono_in);
    check(ratio > 0.7 && ratio < 1.3, "loudness kept: " + std::to_string(ratio));

    // Review 2026-11-06b: an audio page's granule is the samples decoding the
    // packets ended so far gives (960 a 20 ms packet, pre-skip included, from
    // 0), so every page but the last says 960 x packets; the last says the
    // pre-skip plus the input's length. They started at the pre-skip, every
    // page that far ahead of what it held, and so never rising monotonically
    // into the last one for a reader like opusfile to trust.
    {
        size_t   at = 0, pages = 0, packets = 0;
        int64_t  prev = -1, last = -1;
        bool     each = true, rising = true;
        uint16_t preskip = 0;
        while (at + 27 <= ogg.size() && ogg.compare(at, 4, "OggS") == 0)
        {
            const uint8_t segs = (uint8_t)ogg[at + 26];
            uint64_t      g    = 0;
            for (int i = 7; i >= 0; --i)
                g = (g << 8) | (uint8_t)ogg[at + 6 + i];
            size_t body = 0, ended = 0;
            for (int i = 0; i < segs; ++i)
            {
                const uint8_t l = (uint8_t)ogg[at + 27 + i];
                body += l;
                if (l < 255)
                    ++ended;
            }
            if (pages == 0)
                preskip = (uint16_t)((uint8_t)ogg[at + 27 + segs + 10] | ((uint8_t)ogg[at + 27 + segs + 11] << 8));
            const bool is_last = ((uint8_t)ogg[at + 5] & 0x04) != 0;
            if (pages >= 2)
            {
                packets += ended;
                if (!is_last && (int64_t)g != (int64_t)packets * 960)
                    each = false;
                if ((int64_t)g <= prev)
                    rising = false;
                prev = (int64_t)g;
                if (is_last)
                    last = (int64_t)g;
            }
            ++pages;
            at += 27 + segs + body;
        }
        check(pages > 3 && each, "every audio page but the last: granule = 960 x packets ended so far");
        check(rising, "the granules rise from page to page");
        check(last == (int64_t)preskip + frames, "the last page: pre-skip + the input's length at 48 kHz (" +
                                                     std::to_string(last) + ")");
    }

    // The header's output gain is the player's to apply: +6.02 dB (1541 in
    // Q7.8) doubles the level. The decoder used to ignore it.
    {
        std::string gained = ogg;
        const size_t head  = gained.find("OpusHead");
        check(head != std::string::npos, "OpusHead found");
        gained[head + 16] = (char)(1541 & 0xff);
        gained[head + 17] = (char)(1541 >> 8);
        std::vector<float> louder;
        check(decode_all(memory_reader(std::vector<uint8_t>(gained.begin(), gained.end())), louder, brate, bch, error),
              "decode_all with an output gain " + error);
        const double g = rms(louder) / rms(back);
        check(std::fabs(g - 2.0) < 0.01, "an output gain of +6.02 dB doubles it: " + std::to_string(g));
    }

    // At Opus's top rate, 510 kbit/s, noise makes 1275-byte packets: six lacing
    // entries each, more than a page's 255 before the page was cut, and the
    // stream broke after the second page.
    {
        std::vector<float> noise((size_t)frames * 2);
        uint32_t           seed = 1;
        for (float& v : noise)
        {
            seed = seed * 1664525u + 1013904223u;
            v    = (float)((int)(seed >> 9) % 2001 - 1000) / 1000.0f;
        }
        OpusOptions top;
        top.bitrate     = 510000;
        top.channels    = 2;
        top.coding_rate = 48000;
        top.voice       = false;
        std::string loud;
        check(encode_opus(noise.data(), frames, rate, 2, top, loud, error), "encode_opus at 510 kbit/s " + error);
        size_t at = 0;
        while (at + 27 <= loud.size() && loud.compare(at, 4, "OggS") == 0)
        {
            size_t body = 0;
            for (int i = 0; i < (uint8_t)loud[at + 26]; ++i)
                body += (uint8_t)loud[at + 27 + i];
            at += 27 + (uint8_t)loud[at + 26] + body;
        }
        check(at == loud.size(), "every page at 510 kbit/s is whole (" + std::to_string(at) + " of " +
                                     std::to_string(loud.size()) + ")");
        std::vector<float> loud_back;
        check(decode_all(memory_reader(std::vector<uint8_t>(loud.begin(), loud.end())), loud_back, brate, bch, error),
              "decode_all at 510 kbit/s " + error);
        check(loud_back.size() == (size_t)frames * 2, "all of it decoded at 510 kbit/s");
    }

    // Review 2026-11-01b: the decoder decoded the whole file when it opened (an
    // hour of stereo, 1.4 GB of floats); it now decodes as it is read. Read in
    // odd pieces it gives what decode_all does, its length is known before
    // anything is decoded, and a seek lands where it says.
    {
        std::string                e;
        std::unique_ptr<Decoder> d = open_decoder(memory_reader(std::vector<uint8_t>(ogg.begin(), ogg.end())), e);
        check(d != nullptr, "open_decoder of the Opus " + e);
        if (d)
        {
            check(d->length() == (uint64_t)frames, "its length before decoding: " + std::to_string(d->length()));
            std::vector<float> pieces, buf(1000);
            for (int got; (got = d->read(buf.data(), 777)) > 0;)
                pieces.insert(pieces.end(), buf.begin(), buf.begin() + got);
            check(pieces == back, "read in pieces of 777: the same samples as decode_all");

            // From 1 s on, after a seek: the decoder starts 80 ms early and
            // throws that away, so it is back in step with the whole decode.
            check(d->seek((uint64_t)rate), "seek to 1 s");
            std::vector<float> after(4800);
            check(d->read(after.data(), 4800) == 4800, "4800 frames after the seek");
            double sig = 0, err = 0;
            for (size_t i = 0; i < after.size(); ++i)
            {
                const double w = back[(size_t)rate + i];
                sig += w * w;
                err += (w - after[i]) * (w - after[i]);
            }
            const double snr = 10 * std::log10(sig / (err + 1e-20));
            check(snr > 40, "after the seek, the samples from 1 s (SNR " + std::to_string(snr) + " dB)");

            check(d->seek(0), "seek back to the start");
            std::vector<float> again(1000);
            check(d->read(again.data(), 1000) == 1000 &&
                      std::equal(again.begin(), again.end(), back.begin()),
                  "from the start again: the same samples, pre-skip and all");
            check(d->seek((uint64_t)frames + 500) && d->read(again.data(), 10) == 0, "a seek past the end reads nothing");
        }
    }

    // ---- MP3 ----------------------------------------------------------------
    std::string mp3;
    Mp3Options  mo;
    check(encode_mp3(pcm.data(), frames, rate, 2, mo, mp3, error), "encode_mp3 " + error);
    check(mp3.size() > 6000 && mp3.size() < 10000,
          "MP3 size about 32 kbit/s over 2 s: " + std::to_string(mp3.size()) + " bytes");
    check(mp3.size() > 2 && (uint8_t)mp3[0] == 0xFF && ((uint8_t)mp3[1] & 0xE0) == 0xE0, "starts with a frame sync");
    write_file("test.mp3", mp3);

    // ---- the converter --------------------------------------------------------
    const std::vector<float> c = convert(pcm.data(), frames, rate, 2, 16000, 1);
    check(std::abs((long)c.size() - 32000) <= 2, "48 kHz stereo -> 16 kHz mono: " + std::to_string(c.size()));
    check(std::fabs(frequency(c, 16000) - 440) < 5, "the converter keeps the pitch");

    // Review 2026-11-04g: a rate or channel count of none sized the output as
    // frames * out / 0 (an infinite size_t) and left the resampler standing.
    check(convert(pcm.data(), frames, 0, 2, 16000, 1).empty(), "convert from a rate of 0 is empty");
    check(convert(pcm.data(), frames, rate, 0, 16000, 1).empty(), "convert from no channels is empty");
    {
        std::string none, why;
        check(!encode_opus(pcm.data(), frames, 0, 2, oo, none, why) && !why.empty(), "encode_opus refuses a rate of 0");
        why.clear();
        check(!encode_mp3(pcm.data(), frames, rate, 0, mo, none, why) && !why.empty(), "encode_mp3 refuses no channels");
    }

    printf("%d failed\n", failures);
    return failures;
}
