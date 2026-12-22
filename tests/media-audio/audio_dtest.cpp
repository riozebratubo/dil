// Dil::audio on dil::test.
//
//   .\tests\media-audio\audio-test.ps1             (everything, the device included)
//   .\tests\media-audio\audio-test.ps1 -Offline    (no device: decode, resampler, mixer, player)
//
// Decode: every file make_refs.py wrote, against libsndfile's decode of it --
// bit-exact for WAV and FLAC, by SNR for Ogg Vorbis and MP3 (two decoders of
// a lossy format agree only so far, and an MP3's encoder delay is trimmed by
// each its own way; the best alignment within a few thousand frames is used).
//
// Mixer and Player run offline (mixer::use_offline): the mixer renders into a
// buffer the test pulls, so what a voice does is measured sample by sample.
//
// Device: WASAPI for real -- a steady sine with no underruns, and two WAVs
// overlapped through the mixer. Audible.

#include "dil/audio/dil_audio.h"
#include "dil/audio/dil_audio_dsp.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_wav.h"

#include "dil/test/dil_test.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

//-----------------------------------------------------------------------------
// The runtime's frame hooks, as a host would drive them
//-----------------------------------------------------------------------------

namespace dil {
static void (*g_hook[16])() = {};
static int g_hooks          = 0;
static void (*g_drain)()    = nullptr;
void wake_host() {}
void want_frame_in(double) {}
void add_frame_task_hook(void (*run)())
{
    for (int i = 0; i < g_hooks; ++i)
        if (g_hook[i] == run)
            return;
    if (g_hooks < 16)
        g_hook[g_hooks++] = run;
}
void set_post_drain(void (*drain)()) { g_drain = drain; }

// The platform's audio focus, as dil_audio_focus_none.cpp grants it -- but
// counted, so a test can see whether a Player still holds it (review
// 2026-11-04g: one whose load failed after play() never let go).
namespace audio {
namespace detail {
int g_focus_held = 0;
bool focus_request(void (*)(int), int) { ++g_focus_held; return true; }
void focus_abandon() { --g_focus_held; }
} // namespace detail
} // namespace audio

// No assets in this suite: sources are paths.
bool read_asset(const char*, std::vector<uint8_t>&) { return false; }
namespace desktop {
const std::vector<std::string>& asset_roots()
{
    static const std::vector<std::string> none;
    return none;
}
} // namespace desktop
namespace platform {
void request_permissions(const std::vector<std::string>&, std::function<void(bool)> done)
{
    if (done)
        done(true);
}
} // namespace platform
void run_frame_tasks()
{
    if (g_drain)
        g_drain();
    for (int i = 0; i < g_hooks; ++i)
        g_hook[i]();
}
} // namespace dil

namespace {

using namespace dil::audio;

const char* kRefs = "tests/media-audio/refs/";

struct Ref
{
    std::string name;
    int rate = 0, channels = 0;
    long frames = 0;
    std::string check;
};

std::vector<Ref> refs()
{
    std::vector<Ref> out;
    std::ifstream f(std::string(kRefs) + "refs.txt");
    std::string line;
    while (std::getline(f, line))
    {
        if (line.empty() || line[0] == '#')
            continue;
        std::istringstream in(line);
        Ref r;
        in >> r.name >> r.rate >> r.channels >> r.frames >> r.check;
        out.push_back(r);
    }
    return out;
}

std::vector<float> read_f32(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::vector<float> out(b.size() / 4);
    memcpy(out.data(), b.data(), out.size() * 4);
    return out;
}

// Pumps frame tasks (posts, timers, the mixer's drain) for up to `ms`, or
// until `done` says so.
bool pump_until(const std::function<bool()>& done, int ms)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end)
    {
        dil::run_frame_tasks();
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    dil::run_frame_tasks();
    return done();
}

std::vector<float> decode_all(const std::string& source, int* rate, int* ch, std::string* err)
{
    std::string e;
    auto d = open_decoder(open_source(source, e), e);
    if (!d)
    {
        *err = e;
        return {};
    }
    *rate = d->sample_rate();
    *ch   = d->channels();
    std::vector<float> all, buf((size_t)4096 * *ch);
    for (;;)
    {
        const int n = d->read(buf.data(), 4096);
        if (n <= 0)
            break;
        all.insert(all.end(), buf.begin(), buf.begin() + (ptrdiff_t)n * *ch);
    }
    return all;
}

// SNR in dB of `got` against `want`, at the best offset of `got` within +-span frames.
double best_snr(const std::vector<float>& got, const std::vector<float>& want, int ch, int span, int* at)
{
    double best = -1e9;
    const long nw = (long)want.size() / ch, ng = (long)got.size() / ch;
    for (int off = -span; off <= span; off += 1)
    {
        double sig = 0, err = 0;
        long count = 0;
        for (long i = 0; i < nw; i += 7)   // a stride: enough to rank offsets
        {
            const long j = i + off;
            if (j < 0 || j >= ng)
                continue;
            for (int c = 0; c < ch; ++c)
            {
                const double w = want[(size_t)i * ch + c], g = got[(size_t)j * ch + c];
                sig += w * w;
                err += (w - g) * (w - g);
            }
            ++count;
        }
        if (count < nw / 14 || sig == 0)
            continue;
        const double snr = 10 * std::log10(sig / (err + 1e-20));
        if (snr > best)
        {
            best = snr;
            *at  = off;
        }
    }
    return best;
}

std::string write_tone_wav(const char* name, int rate, int ch, double seconds, double freq, float amp)
{
    const int n = (int)(rate * seconds);
    std::vector<int16_t> s((size_t)n * ch);
    for (int i = 0; i < n; ++i)
        for (int c = 0; c < ch; ++c)
            s[(size_t)i * ch + c] = (int16_t)std::lrint(32767.0 * amp * std::sin(2 * M_PI * freq * i / rate));
    const std::string path = std::string("build/dil-audio/") + name;
    dil::write_wav_file(path, s.data(), (size_t)n, ch, rate, dil::WavSampleFormat::PCM16);
    return path;
}

// A voice of fixed samples, for the mixer.
class ConstVoice final : public Voice
{
public:
    ConstVoice(int rate, int ch, float value, int frames)
        : rate_(rate), ch_(ch), v_(value), left_(frames)
    {
    }
    int sample_rate() const override { return rate_; }
    int channels() const override { return ch_; }
    int pull(float* out, int frames) override
    {
        const int n = frames < left_ ? frames : left_;
        for (int i = 0; i < n * ch_; ++i)
            out[i] = v_;
        left_ -= n;
        return n;
    }

private:
    int rate_, ch_;
    float v_;
    int left_;
};

class SineVoice final : public Voice
{
public:
    SineVoice(int rate, double freq, int frames)
        : rate_(rate), freq_(freq), left_(frames)
    {
    }
    int sample_rate() const override { return rate_; }
    int channels() const override { return 1; }
    int pull(float* out, int frames) override
    {
        const int n = frames < left_ ? frames : left_;
        for (int i = 0; i < n; ++i)
            out[i] = (float)std::sin(2 * M_PI * freq_ * (double)(t_++) / rate_);
        left_ -= n;
        return n;
    }

private:
    int rate_;
    double freq_;
    int left_;
    long t_ = 0;
};

// Goertzel power at `freq` over `x` (mono), normalised to a full-scale sine's.
double tone_level(const float* x, int n, int stride, double freq, int rate)
{
    const double w = 2 * M_PI * freq / rate, k = 2 * std::cos(w);
    double s1 = 0, s2 = 0;
    for (int i = 0; i < n; ++i)
    {
        const double s = x[(size_t)i * stride] + k * s1 - s2;
        s2 = s1;
        s1 = s;
    }
    const double p = s1 * s1 + s2 * s2 - k * s1 * s2;
    return 2 * std::sqrt(p) / n;
}

} // namespace

//-----------------------------------------------------------------------------
// Decode
//-----------------------------------------------------------------------------

DIL_TEST(audio_decode, every_reference)
{
    const std::vector<Ref> rs = refs();
    DIL_VERIFY2(!rs.empty(), "no tests/media-audio/refs/refs.txt: run make_refs.py");
    for (const Ref& r : rs)
    {
        dil::test::set_row(r.name);
        int rate = 0, ch = 0;
        std::string err;
        const std::vector<float> got  = decode_all(std::string(kRefs) + r.name, &rate, &ch, &err);
        DIL_VERIFY2(!got.empty(), r.name + ": " + err);
        DIL_COMPARE(rate, r.rate);
        DIL_COMPARE(ch, r.channels);
        const std::vector<float> want = read_f32(std::string(kRefs) + r.name + ".f32");
        if (r.check == "exact")
        {
            DIL_COMPARE((long)(got.size() / ch), r.frames);
            float worst = 0;
            for (size_t i = 0; i < want.size() && i < got.size(); ++i)
                worst = std::max(worst, std::fabs(got[i] - want[i]));
            // libsndfile reads 24/32-bit through doubles: a last-bit difference in float.
            DIL_VERIFY2(worst <= 1e-6f, r.name + ": largest difference " + std::to_string(worst));
        }
        else
        {
            int at = 0;
            const double snr  = best_snr(got, want, ch, 2400, &at);
            const double need = r.check == "snr40" ? 40.0 : 30.0;
            dil::test::detail::note(r.name + ": SNR " + std::to_string(snr) + " dB at offset " + std::to_string(at) +
                                ", " + std::to_string(got.size() / ch) + " frames vs " + std::to_string(r.frames),
                            DIL_TEST_LOC_);
            DIL_VERIFY2(snr >= need, r.name + ": SNR " + std::to_string(snr));
            // Length within the encoder's padding.
            DIL_VERIFY(std::labs((long)(got.size() / ch) - r.frames) <= 2400);
        }
    }
}

DIL_TEST(audio_decode, seek_lands_on_the_frame)
{
    for (const char* name : {"s16.wav", "s16.flac", "st44.ogg", "st44.mp3"})
    {
        dil::test::set_row(name);
        std::string e;
        auto d = open_decoder(open_source(std::string(kRefs) + name, e), e);
        DIL_VERIFY2(d != nullptr, e);
        int rate = 0, ch = 0;
        std::string err;
        const std::vector<float> all = decode_all(std::string(kRefs) + name, &rate, &ch, &err);
        const uint64_t at = 30000;
        DIL_VERIFY(d->seek(at));
        std::vector<float> buf((size_t)256 * ch);
        DIL_COMPARE(d->read(buf.data(), 256), 256);
        float worst = 0;
        for (int i = 0; i < 256 * ch; ++i)
            worst = std::max(worst, std::fabs(buf[(size_t)i] - all[(size_t)at * ch + i]));
        DIL_VERIFY2(worst < 1e-4f, std::string(name) + ": after a seek, off by " + std::to_string(worst));
    }
}

DIL_TEST(audio_decode, sources_and_errors)
{
    std::string e;
    DIL_VERIFY(open_source("", e) == nullptr);
    DIL_VERIFY(open_source("no/such/file.wav", e) == nullptr);
    DIL_VERIFY(e.find("no asset or file") != std::string::npos);
    std::vector<uint8_t> junk(64, 7);
    auto d = open_decoder(memory_reader(std::move(junk)), e);
    DIL_VERIFY(d == nullptr);
    DIL_VERIFY(e.find("not a sound file") != std::string::npos);
    DIL_COMPARE(formats(), std::string("wav mp3 ogg flac"));
}

// Review 2026-11-01b: stb_vorbis freed comment pointers it had never set when
// one comment's allocation failed (a length of 0x7FFFFFFF), and sized the
// list in an int (0x20000001 comments is 8 bytes): a crafted .ogg corrupted
// the heap (0xC0000374). The damaged header is now refused.
DIL_TEST(audio_decode, a_crafted_ogg_comment_header_is_refused)
{
    std::ifstream f(std::string(kRefs) + "st44.ogg", std::ios::binary);
    const std::vector<uint8_t> good((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    DIL_VERIFY(good.size() > 100);
    // The comment header: "\x03vorbis", the vendor's length and text, then
    // the number of comments and the first one's length.
    size_t at = 0;
    for (; at + 7 < good.size(); ++at)
        if (good[at] == 3 && memcmp(&good[at + 1], "vorbis", 6) == 0)
            break;
    DIL_VERIFY(at + 7 < good.size());
    const size_t vendor = at + 7;
    const uint32_t vlen = (uint32_t)good[vendor] | ((uint32_t)good[vendor + 1] << 8) |
                          ((uint32_t)good[vendor + 2] << 16) | ((uint32_t)good[vendor + 3] << 24);
    const size_t count = vendor + 4 + vlen;
    auto put32 = [](std::vector<uint8_t>& d, size_t i, uint32_t v) {
        for (int k = 0; k < 4; ++k)
            d[i + (size_t)k] = (uint8_t)(v >> (8 * k));
    };
    struct Case { uint32_t comments, first_len; const char* what; };
    const Case cases[] = {
        { 1000, 0x7FFFFFFFu, "a comment of 2 GB" },
        { 0x20000001u, 4, "a list whose size overflows an int" },
        { 0xFFFFFFFFu, 4, "a negative count" },
        { 1, 0xFFFFFFFFu, "a negative length" },
    };
    for (const Case& c : cases)
    {
        std::vector<uint8_t> bad = good;
        put32(bad, count, c.comments);
        put32(bad, count + 4, c.first_len);
        std::string e;
        auto d = open_decoder(memory_reader(std::move(bad)), e);
        DIL_VERIFY2(d == nullptr, std::string(c.what) + ": opened");
        DIL_VERIFY2(!e.empty(), std::string(c.what) + ": no error");
    }
    // The vendor's own length, as large.
    {
        std::vector<uint8_t> bad = good;
        put32(bad, vendor, 0x7FFFFFF0u);
        std::string e;
        DIL_VERIFY(open_decoder(memory_reader(std::move(bad)), e) == nullptr);
    }
    // The file itself still opens.
    std::string e;
    DIL_VERIFY2(open_decoder(memory_reader(std::vector<uint8_t>(good)), e) != nullptr, e);
}

// Review 2026-11-03c: a WAV or Vorbis header may say any rate up to 2^31 Hz,
// and Player's decoding thread sized its ring as half a second of it -- 8.6
// billion samples for 8 channels, a bad_alloc on a detached thread that ended
// the app. A rate past what any device plays is refused when it opens.
DIL_TEST(audio_decode, an_absurd_sample_rate_is_refused)
{
    auto wav = [](uint32_t rate) {
        std::vector<uint8_t> b;
        auto s4 = [&](const char* t) { b.insert(b.end(), t, t + 4); };
        auto u32 = [&](uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back((uint8_t)(v >> (8 * k))); };
        auto u16 = [&](uint16_t v) { b.push_back((uint8_t)v); b.push_back((uint8_t)(v >> 8)); };
        s4("RIFF"); u32(36 + 64); s4("WAVE");
        s4("fmt "); u32(16); u16(1); u16(8); u32(rate); u32(rate * 16u); u16(16); u16(16);
        s4("data"); u32(64);
        b.resize(b.size() + 64, 0);
        return b;
    };
    std::string e;
    DIL_VERIFY2(open_decoder(memory_reader(wav(48000)), e) != nullptr, e);
    DIL_VERIFY(open_decoder(memory_reader(wav(0x7FFFFFFFu)), e) == nullptr);
    DIL_VERIFY2(e.find("sample rate") != std::string::npos, e);

    // Vorbis: the identification header's rate, after "vorbis", the
    // version (4 bytes) and the channels (1).
    std::ifstream f(std::string(kRefs) + "st44.ogg", std::ios::binary);
    std::vector<uint8_t> ogg((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    size_t at = 0;
    for (; at + 7 < ogg.size(); ++at)
        if (ogg[at] == 1 && memcmp(&ogg[at + 1], "vorbis", 6) == 0)
            break;
    DIL_VERIFY(at + 16 < ogg.size());
    for (int k = 0; k < 4; ++k)
        ogg[at + 12 + (size_t)k] = (uint8_t)(0x7FFFFFFFu >> (8 * k));
    DIL_VERIFY(open_decoder(memory_reader(std::move(ogg)), e) == nullptr);
    DIL_VERIFY2(e.find("sample rate") != std::string::npos, e);
}

//-----------------------------------------------------------------------------
// Resampler
//-----------------------------------------------------------------------------

DIL_TEST(audio_resample, sine_keeps_pitch_and_level)
{
    struct Case { int in, out; double freq; };
    for (Case cs : {Case{44100, 48000, 1000.0}, Case{48000, 44100, 1000.0}, Case{22050, 48000, 3000.0},
                    Case{96000, 48000, 15000.0}, Case{48000, 8000, 1000.0}, Case{44100, 48000, 15000.0}})
    {
        dil::test::set_row(std::to_string(cs.in) + "->" + std::to_string(cs.out));
        SineVoice src(cs.in, cs.freq, cs.in * 2);
        detail::Resampler rs;
        rs.setup(cs.in, cs.out, 1);
        std::vector<float> out((size_t)cs.out * 2 + 64);
        detail::PullFn pf{[](void* u, float* o, int n) { return ((SineVoice*)u)->pull(o, n); }, &src};
        const int got = rs.process(out.data(), (int)out.size(), pf);
        // Two seconds in make two seconds out, to the frame.
        DIL_VERIFY2(std::abs(got - cs.out * 2) <= 1, "made " + std::to_string(got));
        const int skip = 200, n = cs.out;   // a second, past the filter's start
        const double at   = tone_level(out.data() + skip, n, 1, cs.freq, cs.out);
        const double off1 = tone_level(out.data() + skip, n, 1, cs.freq * 1.03, cs.out);
        DIL_VERIFY2(std::fabs(at - 1.0) < 0.02, "level " + std::to_string(at));
        DIL_VERIFY2(off1 < 0.02, "leak 3% off pitch " + std::to_string(off1));
    }
}

DIL_TEST(audio_resample, downsampling_does_not_alias)
{
    // 20 kHz into 8 kHz would fold to 4 kHz without the cutoff.
    SineVoice src(48000, 20000.0, 48000);
    detail::Resampler rs;
    rs.setup(48000, 8000, 1);
    std::vector<float> out(8000);
    detail::PullFn pf{[](void* u, float* o, int n) { return ((SineVoice*)u)->pull(o, n); }, &src};
    rs.process(out.data(), 8000, pf);
    const double folded = tone_level(out.data() + 100, 7000, 1, 4000.0, 8000);
    DIL_VERIFY2(folded < 0.01, "aliased level " + std::to_string(folded));
}

//-----------------------------------------------------------------------------
// Mixer (offline)
//-----------------------------------------------------------------------------

DIL_TEST(audio_mixer, voices_sum_with_gain_and_end_once)
{
    mixer::use_offline(48000, 2);
    int ended_a = 0, ended_b = 0;
    const VoiceId a = mixer::play(std::make_shared<ConstVoice>(48000, 2, 0.25f, 1000), 1.0f, [&] { ++ended_a; });
    const VoiceId b = mixer::play(std::make_shared<ConstVoice>(48000, 1, 0.5f, 3000), 0.5f, [&] { ++ended_b; });
    DIL_VERIFY(a && b && a != b);
    std::vector<float> buf(512 * 2);
    mixer::render_offline(buf.data(), 512);
    DIL_COMPARE_NEAR(buf[0], 0.25f + 0.25f, 1e-6);
    DIL_COMPARE_NEAR(buf[1], 0.25f + 0.25f, 1e-6);
    for (int i = 0; i < 10; ++i)
        mixer::render_offline(buf.data(), 512);
    dil::run_frame_tasks();
    DIL_COMPARE(ended_a, 1);
    DIL_COMPARE(ended_b, 1);
    DIL_VERIFY(!mixer::active(a) && !mixer::active(b));
    DIL_COMPARE_NEAR(buf[0], 0.0f, 1e-6);
}

DIL_TEST(audio_mixer, pause_holds_position_and_stop_fades)
{
    mixer::use_offline(48000, 2);
    int ended = 0;
    auto v = std::make_shared<SineVoice>(48000, 440.0, 48000 * 10);
    const VoiceId id = mixer::play(v, 1.0f, [&] { ++ended; });
    std::vector<float> buf(512 * 2);
    mixer::render_offline(buf.data(), 512);
    mixer::set_paused(id, true);
    mixer::render_offline(buf.data(), 512);   // fades out
    mixer::render_offline(buf.data(), 512);   // silent, nothing pulled
    float peak = 0;
    for (float s : buf)
        peak = std::max(peak, std::fabs(s));
    DIL_COMPARE_NEAR(peak, 0.0f, 1e-6);
    mixer::set_paused(id, false);
    mixer::render_offline(buf.data(), 512);
    peak = 0;
    for (float s : buf)
        peak = std::max(peak, std::fabs(s));
    DIL_VERIFY(peak > 0.5f);
    mixer::stop(id);
    mixer::render_offline(buf.data(), 512);
    // The stop ramps down within the block rather than cutting.
    DIL_VERIFY(std::fabs(buf[(512 - 1) * 2]) < 1e-3f);
    dil::run_frame_tasks();
    DIL_COMPARE(ended, 1);
}

DIL_TEST(audio_mixer, master_gain_and_clamp)
{
    mixer::use_offline(48000, 1);
    mixer::set_master_gain(2.0f);
    mixer::play(std::make_shared<ConstVoice>(48000, 1, 0.75f, 512), 1.0f);
    std::vector<float> buf(512);
    mixer::render_offline(buf.data(), 512);
    DIL_COMPARE_NEAR(buf[10], 1.0f, 1e-6);   // 1.5 clamped
    mixer::set_master_gain(1.0f);
    mixer::render_offline(buf.data(), 512);
    dil::run_frame_tasks();
}

//-----------------------------------------------------------------------------
// Player (offline)
//-----------------------------------------------------------------------------

namespace {

// Renders until the player's voice ends (or `max_frames`), into `out`.
long render_player(std::vector<float>& out, long max_frames, int ch, const std::function<bool()>& stop)
{
    std::vector<float> buf((size_t)512 * ch);
    long n = 0;
    while (n < max_frames && !stop())
    {
        mixer::render_offline(buf.data(), 512);
        out.insert(out.end(), buf.begin(), buf.end());
        n += 512;
        dil::run_frame_tasks();
        std::this_thread::sleep_for(std::chrono::microseconds(300));   // the decoder keeps up
    }
    return n;
}

} // namespace

DIL_TEST(audio_player, plays_a_wav_through_and_finishes_once)
{
    mixer::use_offline(44100, 2);
    Player p;
    int finished = 0, loaded = 0;
    p.on_finished([&] { ++finished; });
    p.on_loaded([&] { ++loaded; });
    p.open(std::string(kRefs) + "s16.wav");
    DIL_VERIFY(pump_until([&] { return loaded == 1; }, 2000));
    DIL_COMPARE(p.duration_ms(), (int64_t)2000);
    p.play();
    DIL_VERIFY(p.state() == Player::Playing);
    std::vector<float> out;
    render_player(out, 44100 * 3, 2, [&] { return finished > 0; });
    DIL_COMPARE(finished, 1);
    DIL_VERIFY(p.state() == Player::Stopped);
    DIL_COMPARE(p.position_ms(), (int64_t)0);
    // What was heard is the file, in order.
    const std::vector<float> want = read_f32(std::string(kRefs) + "s16.wav.f32");
    int at = 0;
    const double snr = best_snr(out, want, 2, 1100, &at);
    DIL_VERIFY2(snr > 80, "SNR " + std::to_string(snr) + " at " + std::to_string(at));
}

DIL_TEST(audio_player, position_seek_and_pause)
{
    mixer::use_offline(48000, 1);
    Player p;
    int loaded = 0;
    p.on_loaded([&] { ++loaded; });
    p.open(std::string(kRefs) + "mono16.wav");
    DIL_VERIFY(pump_until([&] { return loaded == 1; }, 2000));
    p.play();
    std::vector<float> out;
    render_player(out, 48000 / 2, 1, [] { return false; });   // half a second
    const int64_t pos = p.position_ms();
    DIL_VERIFY2(pos >= 480 && pos <= 530, "position " + std::to_string(pos));
    p.seek_ms(1000);
    DIL_COMPARE(p.position_ms(), (int64_t)1000);
    // One block for the voice to take the seek, then time for the decoder
    // thread to fill the ring from there: under a loaded machine (the suite
    // beside others in tests\dil-test.ps1) it had not, and what was heard
    // first was the silence of a starved ring. A starved pull does not move
    // the position, so what comes next still starts at 1 s.
    out.clear();
    render_player(out, 512, 1, [] { return false; });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    out.clear();
    render_player(out, 4800, 1, [] { return false; });
    DIL_VERIFY2(p.position_ms() >= 1000 && p.position_ms() <= 1120, "after seek " + std::to_string(p.position_ms()));
    // What plays after the seek is the file from 1 s on.
    const std::vector<float> want = read_f32(std::string(kRefs) + "mono16.wav.f32");
    std::vector<float> tail(want.begin() + 48000, want.begin() + 48000 + 4000);
    int at = 0;
    const double snr = best_snr(out, tail, 1, 1200, &at);
    DIL_VERIFY2(snr > 60, "after seek SNR " + std::to_string(snr));
    p.pause();
    out.clear();
    render_player(out, 512, 1, [] { return false; });   // the pause fades over one block
    const int64_t held = p.position_ms();
    out.clear();
    render_player(out, 4800, 1, [] { return false; });
    DIL_COMPARE(p.position_ms(), held);
    p.stop();
    dil::run_frame_tasks();
    DIL_COMPARE(p.position_ms(), (int64_t)0);
}

// review 2026-11-10: seek_ms worked out ms * rate in int64, which overflowed
// for a far seek (2^62 ms at 48 kHz wrapped to frame 0): "to the end" went to
// the start. Past the length it is the end.
DIL_TEST(audio_player, a_seek_far_past_the_end_is_the_end)
{
    mixer::use_offline(48000, 1);
    Player p;
    int loaded = 0;
    p.on_loaded([&] { ++loaded; });
    p.open(std::string(kRefs) + "mono16.wav");
    DIL_VERIFY(pump_until([&] { return loaded == 1; }, 2000));
    DIL_VERIFY(p.duration_ms() > 0);
    p.seek_ms((int64_t)1 << 62);
    DIL_COMPARE(p.position_ms(), p.duration_ms());
    p.seek_ms(INT64_MAX);
    DIL_COMPARE(p.position_ms(), p.duration_ms());
}

DIL_TEST(audio_player, loops_play_n_times_then_finish)
{
    mixer::use_offline(48000, 1);
    Player p;
    int finished = 0, loaded = 0;
    p.on_finished([&] { ++finished; });
    p.on_loaded([&] { ++loaded; });
    p.set_loops(3);
    const std::string path = write_tone_wav("short.wav", 48000, 1, 0.1, 440.0, 0.5f);
    p.open(path);
    DIL_VERIFY(pump_until([&] { return loaded == 1; }, 2000));
    p.play();
    std::vector<float> out;
    render_player(out, 48000, 1, [&] { return finished > 0; });
    DIL_COMPARE(finished, 1);
    // Three passes of 4800 frames, give or take a block.
    long last = 0;
    for (long i = 0; i < (long)out.size(); ++i)
        if (std::fabs(out[(size_t)i]) > 1e-4f)
            last = i;
    DIL_VERIFY2(std::labs(last - 3 * 4800) < 600, "last sound at " + std::to_string(last));
}

// Review 2026-11-02i: a file that decodes to no frames, looping forever, had
// the decoder thread seek to 0 and read nothing again with no pause, a core
// spun for as long as the Player lived, and the voice never ended. It plays
// nothing and finishes once now.
DIL_TEST(audio_player, an_empty_file_looping_forever_finishes)
{
    mixer::use_offline(48000, 1);
    const std::string path = "build/dil-audio/empty-loop.wav";   // where write_tone_wav() writes
    DIL_VERIFY(dil::write_wav_file(path, nullptr, 0, 1, 48000, dil::WavSampleFormat::PCM16));
    Player p;
    int finished = 0, loaded = 0;
    p.on_finished([&] { ++finished; });
    p.on_loaded([&] { ++loaded; });
    p.set_loops(-1);
    p.open(path);
    DIL_VERIFY(pump_until([&] { return loaded == 1; }, 2000));
    p.play();
    std::vector<float> out;
    render_player(out, 48000, 1, [&] { return finished > 0; });
    DIL_COMPARE(finished, 1);
    DIL_VERIFY(p.state() == Player::Stopped);
    remove(path.c_str());
}

// Review 2026-11-01b: the mixer skipped every voice at gain 0, not just the
// paused ones, so a muted Player stayed at 0 ms and never finished, and a
// muted SoundEffect played forever. Muted, it plays on in silence.
DIL_TEST(audio_player, a_muted_player_keeps_time_and_finishes)
{
    mixer::use_offline(48000, 1);
    Player p;
    int finished = 0, loaded = 0;
    p.on_finished([&] { ++finished; });
    p.on_loaded([&] { ++loaded; });
    p.open(write_tone_wav("muted.wav", 48000, 1, 0.5, 440.0, 0.5f));
    DIL_VERIFY(pump_until([&] { return loaded == 1; }, 2000));
    p.set_muted(true);
    p.play();
    std::vector<float> out;
    render_player(out, 48000 / 4, 1, [] { return false; });
    const int64_t pos = p.position_ms();
    DIL_VERIFY2(pos >= 200 && pos <= 300, "position after 250 ms muted: " + std::to_string(pos));
    float loudest = 0;
    for (float v : out)
        loudest = std::max(loudest, std::fabs(v));
    DIL_COMPARE(loudest, 0.0f);
    // A seek while muted lands, as a seek does.
    p.seek_ms(100);
    out.clear();
    render_player(out, 4800, 1, [] { return false; });
    DIL_VERIFY2(p.position_ms() >= 100 && p.position_ms() <= 220, "after a seek " + std::to_string(p.position_ms()));
    render_player(out, 48000 * 2, 1, [&] { return finished > 0; });
    DIL_COMPARE(finished, 1);
}

DIL_TEST(audio_mixer, a_voice_at_gain_zero_ends)
{
    mixer::use_offline(48000, 1);
    int ended = 0;
    const VoiceId id = mixer::play(std::make_shared<ConstVoice>(48000, 1, 0.5f, 4800), 0.0f, [&] { ++ended; });
    DIL_VERIFY(id != 0);
    std::vector<float> buf(512);
    for (int i = 0; i < 12; ++i)
        mixer::render_offline(buf.data(), 512);
    dil::run_frame_tasks();
    DIL_COMPARE(ended, 1);
    DIL_VERIFY(!mixer::active(id));
}

// Review 2026-11-01b: the sample ring is a power of two, which six channels
// do not divide; a frame cut at its end was written again, and every channel
// after it moved along -- from 0.9 s on a 5.1 WAV played centre and LFE as
// left and right.
DIL_TEST(audio_player, six_channels_stay_in_their_channels)
{
    mixer::use_offline(48000, 2);
    const int rate = 48000, ch = 6, n = rate * 3;
    std::vector<int16_t> s((size_t)n * ch);
    for (int i = 0; i < n; ++i)
        for (int c = 0; c < ch; ++c)
            s[(size_t)i * ch + c] = (int16_t)(c == 0 ? 16000 : c == 1 ? -8000 : 1000 * c);
    const std::string path = "build/dil-audio/six.wav";
    DIL_VERIFY(dil::write_wav_file(path, s.data(), (size_t)n, ch, rate, dil::WavSampleFormat::PCM16));
    Player p;
    int loaded = 0, finished = 0;
    p.on_loaded([&] { ++loaded; });
    p.on_finished([&] { ++finished; });
    p.open(path);
    DIL_VERIFY(pump_until([&] { return loaded == 1; }, 2000));
    p.play();
    std::vector<float> out;
    render_player(out, rate * 4, 2, [&] { return finished > 0; });
    DIL_COMPARE(finished, 1);
    const float l = 16000 / 32768.0f, r = -8000 / 32768.0f;
    long bad = 0, first_bad = -1, heard = 0;
    for (long i = 0; i < (long)out.size() / 2; ++i)
    {
        const float a = out[(size_t)i * 2], b = out[(size_t)i * 2 + 1];
        if (a == 0.0f && b == 0.0f)
            continue;   // before it starts and after it ends
        ++heard;
        if (std::fabs(a - l) > 1e-3f || std::fabs(b - r) > 1e-3f)
        {
            if (first_bad < 0)
                first_bad = i;
            ++bad;
        }
    }
    DIL_VERIFY2(heard > n - 2048, "frames heard " + std::to_string(heard));
    DIL_VERIFY2(bad == 0, std::to_string(bad) + " frames in the wrong channels, the first at " +
                              std::to_string(first_bad));
}

DIL_TEST(audio_player, two_players_at_once_and_a_resampled_one)
{
    mixer::use_offline(48000, 2);
    const std::string a = write_tone_wav("a440.wav", 48000, 1, 0.5, 440.0, 0.4f);
    const std::string b = write_tone_wav("b1000.wav", 44100, 2, 0.5, 1000.0, 0.4f);
    Player pa, pb;
    int loaded = 0, finished = 0;
    for (Player* p : {&pa, &pb})
    {
        p->on_loaded([&] { ++loaded; });
        p->on_finished([&] { ++finished; });
    }
    pa.open(a);
    pb.open(b);
    DIL_VERIFY(pump_until([&] { return loaded == 2; }, 2000));
    pa.play();
    pb.play();
    std::vector<float> out;
    render_player(out, 48000, 2, [&] { return finished == 2; });
    DIL_COMPARE(finished, 2);
    const double l440  = tone_level(out.data() + 2 * 2000, 12000, 2, 440.0, 48000);
    const double l1000 = tone_level(out.data() + 2 * 2000, 12000, 2, 1000.0, 48000);
    DIL_VERIFY2(std::fabs(l440 - 0.4) < 0.02, "440 Hz at " + std::to_string(l440));
    DIL_VERIFY2(std::fabs(l1000 - 0.4) < 0.02, "1 kHz (44.1 kHz file) at " + std::to_string(l1000));
}

DIL_TEST(audio_player, a_bad_source_says_so)
{
    mixer::use_offline(48000, 2);
    Player p;
    std::string err;
    p.on_error([&](const std::string& e) { err = e; });
    p.open("nothing/here.wav");
    p.play();
    DIL_VERIFY(pump_until([&] { return !err.empty(); }, 2000));
    DIL_VERIFY(p.status() == Player::Invalid);
    DIL_VERIFY(p.state() == Player::Stopped);
}

// Review 2026-11-04g: play() while loading took the audio focus, the load
// failed, and the Player sat Stopped holding it (stop() returns early on a
// stopped Player) -- on Android, other apps' audio stayed paused. open() of
// another source from a playing one kept it the same way.
DIL_TEST(audio_player, a_failed_load_or_a_new_source_lets_the_focus_go)
{
    mixer::use_offline(48000, 2);
    const int before = dil::audio::detail::g_focus_held;
    {
        Player p;
        bool   failed = false;
        p.on_error([&](const std::string&) { failed = true; });
        p.open("nothing/here.wav");
        p.play();
        DIL_COMPARE(dil::audio::detail::g_focus_held, before + 1);
        DIL_VERIFY(pump_until([&] { return failed; }, 2000));
        DIL_COMPARE(dil::audio::detail::g_focus_held, before);
    }
    {
        const std::string path = write_tone_wav("focus.wav", 48000, 2, 0.5, 440.0, 0.2f);
        Player p;
        p.open(path);
        p.play();
        DIL_VERIFY(pump_until([&] { return p.state() == Player::Playing; }, 2000));
        DIL_COMPARE(dil::audio::detail::g_focus_held, before + 1);
        p.open(path);   // a new source: Stopped, as stop() would leave it
        DIL_VERIFY(p.state() == Player::Stopped);
        DIL_COMPARE(dil::audio::detail::g_focus_held, before);
    }
    DIL_COMPARE(dil::audio::detail::g_focus_held, before);
}

//-----------------------------------------------------------------------------
// Clip (offline)
//-----------------------------------------------------------------------------

DIL_TEST(audio_clip, overlapping_plays)
{
    mixer::use_offline(48000, 1);
    const std::string path = write_tone_wav("click.wav", 48000, 1, 0.05, 2000.0, 0.3f);
    Clip c;
    int stopped = 0;
    c.on_stopped([&] { ++stopped; });
    c.load(path);
    // A play before it is ready plays once it is.
    c.play(1.0f, 1);
    DIL_VERIFY(pump_until([&] { return c.status() == Clip::Ready && c.playing(); }, 2000));
    c.play(1.0f, 1);
    std::vector<float> buf(512);
    mixer::render_offline(buf.data(), 512);
    // Two voices of the same click, started together: twice as loud.
    float peak = 0;
    for (float s : buf)
        peak = std::max(peak, std::fabs(s));
    DIL_VERIFY2(peak > 0.5f, "peak " + std::to_string(peak));
    for (int i = 0; i < 10; ++i)
        mixer::render_offline(buf.data(), 512);
    dil::run_frame_tasks();
    DIL_VERIFY(!c.playing());
    DIL_COMPARE(stopped, 1);
    DIL_COMPARE(c.duration_ms(), (int64_t)50);
}

// Review 2026-11-04g: load() stopped the voices playing and let their sound
// go, and their ends -- routed through that sound -- never reached the Clip:
// playing() stayed true and on_stopped never came (a SoundEffect whose
// source changed mid-loop kept `playing: true`).
DIL_TEST(audio_clip, a_new_source_ends_the_voices_playing)
{
    mixer::use_offline(48000, 1);
    const std::string a = write_tone_wav("loop_a.wav", 48000, 1, 0.05, 500.0, 0.3f);
    const std::string b = write_tone_wav("loop_b.wav", 48000, 1, 0.05, 900.0, 0.3f);
    Clip c;
    int stopped = 0;
    c.on_stopped([&] { ++stopped; });
    c.load(a);
    DIL_VERIFY(pump_until([&] { return c.status() == Clip::Ready; }, 2000));
    c.play(1.0f, -1);   // for ever
    DIL_VERIFY(c.playing());
    std::vector<float> buf(512);
    mixer::render_offline(buf.data(), 512);
    c.load(b);
    for (int i = 0; i < 10; ++i)
        mixer::render_offline(buf.data(), 512);
    dil::run_frame_tasks();
    DIL_VERIFY(!c.playing());
    DIL_COMPARE(stopped, 1);
}

// Review 2026-11-04b: a handler that sets itself again (or lets its Clip or
// Player go) ran on in the std::function the assignment had destroyed, and
// Clip::loaded_ / the Player's loaded went on reading the object after it.
namespace {
struct Watched
{
    bool* gone;
    explicit Watched(bool* g) : gone(g) {}
    ~Watched() { *gone = true; }
};
} // namespace

DIL_TEST(audio_clip, a_status_handler_replacing_itself_or_its_clip_survives)
{
    mixer::use_offline(48000, 1);
    const std::string path = write_tone_wav("self.wav", 48000, 1, 0.05, 1000.0, 0.3f);
    {
        static bool gone = false;
        gone             = false;
        bool alive_after = false;
        int  second      = 0;
        Clip c;
        auto w = std::make_shared<Watched>(&gone);
        c.on_status([&c, &alive_after, &second, w] {
            if (c.status() != Clip::Ready)
                return;
            c.on_status([&second] { ++second; });
            alive_after = !gone && w->gone == &gone;   // its own captures, still there
        });
        w.reset();
        c.load(path);
        DIL_VERIFY(pump_until([&] { return c.status() == Clip::Ready; }, 2000));
        dil::run_frame_tasks();
        DIL_VERIFY(alive_after);
    }
    {
        // A pending play, and a handler that destroys the Clip once it is
        // ready: nothing reads the Clip after (the debug heap would say).
        Clip* c   = new Clip;
        bool  hit = false;
        c->on_status([&c, &hit] {
            if (c && c->status() == Clip::Ready)
            {
                hit = true;
                delete c;
                c = nullptr;
            }
        });
        c->load(path);
        c->play(1.0f, 1);
        DIL_VERIFY(pump_until([&] { return hit; }, 2000));
        DIL_VERIFY(c == nullptr);
    }
}

DIL_TEST(audio_player, a_loaded_handler_replacing_itself_survives)
{
    mixer::use_offline(44100, 2);
    static bool gone = false;
    gone             = false;
    bool alive_after = false;
    Player p;
    auto w = std::make_shared<Watched>(&gone);
    p.on_loaded([&p, &alive_after, w] {
        p.on_loaded([] {});
        alive_after = !gone && w->gone == &gone;
    });
    w.reset();
    p.open(std::string(kRefs) + "s16.wav");
    DIL_VERIFY(pump_until([&] { return alive_after || gone; }, 2000));
    DIL_VERIFY(alive_after);
}

// Review 2026-11-03c: a Clip reserved the header's length up front, and a
// FLAC's STREAMINFO (or an Ogg's last granule) may say 2^36 frames whatever
// the file holds: a bad_alloc on the loading thread ended the app. A FLAC of
// 2 s that says it is 2^36 - 1 frames long loads as the 2 s it is.
DIL_TEST(audio_clip, a_header_length_past_the_file_loads_what_is_there)
{
    mixer::use_offline(48000, 2);
    std::ifstream f(std::string(kRefs) + "s16.flac", std::ios::binary);
    std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    DIL_VERIFY(b.size() > 42 && memcmp(b.data(), "fLaC", 4) == 0);
    // STREAMINFO's total samples: the low 4 bits of byte 21, then bytes 22..25.
    b[21] = (char)(b[21] | 0x0F);
    for (int i = 22; i <= 25; ++i)
        b[(size_t)i] = (char)0xFF;
    const std::string path = "build/dil-audio/huge-length.flac";
    std::ofstream(path, std::ios::binary).write(b.data(), (std::streamsize)b.size());
    Clip c;
    c.load(path);
    DIL_VERIFY(pump_until([&] { return c.status() != Clip::Loading; }, 5000));
    DIL_VERIFY2(c.status() == Clip::Ready, c.error());
    DIL_COMPARE(c.duration_ms(), (int64_t)2000);
}

// Review 2026-11-09d: open_decoder() clears the error before it looks at the
// reader, so a file that would not open said "no source".
DIL_TEST(audio_clip, a_file_that_will_not_open_says_so)
{
    mixer::use_offline(48000, 2);
    Clip c;
    c.load("/no/such/dil-folder/gone.wav");
    DIL_VERIFY(pump_until([&] { return c.status() != Clip::Loading; }, 5000));
    DIL_VERIFY(c.status() == Clip::Error);
    DIL_VERIFY2(c.error().find("cannot open") != std::string::npos, c.error());
}

//-----------------------------------------------------------------------------
// The device (WASAPI)
//-----------------------------------------------------------------------------

DIL_TEST(audio_device, steady_sine_has_no_underruns)
{
    if (getenv("DIL_AUDIO_OFFLINE"))
        DIL_SKIP("offline run");
    if (!can_play())
        DIL_SKIP("no audio backend");
    std::atomic<long> t{0};
    Out out = Out::open({}, [&](float* f, int frames, int ch) {
        const int rate = callback_rate();
        for (int i = 0; i < frames; ++i)
        {
            const float s = 0.1f * (float)std::sin(2 * M_PI * 440.0 * (double)(t++) / rate);
            for (int c = 0; c < ch; ++c)
                f[(size_t)i * ch + c] = s;
        }
    });
    DIL_VERIFY2(out.valid(), out.error());
    const Granted g = out.granted();
    dil::test::detail::note("granted " + std::to_string(g.sample_rate) + " Hz, " + std::to_string(g.channels) +
                        " ch, buffer " + std::to_string(g.buffer_frames) + " frames, latency " +
                        std::to_string(g.latency_ms) + " ms",
                    DIL_TEST_LOC_);
    std::this_thread::sleep_for(std::chrono::milliseconds(2000));
    const uint64_t frames = out.frames(), under = out.underruns();
    out.close();
    dil::test::detail::note("frames " + std::to_string(frames) + ", underruns " + std::to_string(under), DIL_TEST_LOC_);
    DIL_VERIFY((double)frames > g.sample_rate * 1.8);
    DIL_COMPARE(under, (uint64_t)0);
}

DIL_TEST(audio_device, low_latency_stream)
{
    if (getenv("DIL_AUDIO_OFFLINE"))
        DIL_SKIP("offline run");
    StreamOptions o;
    o.latency = Latency::Low;
    Out out = Out::open(o, [](float* f, int frames, int ch) { std::fill(f, f + (size_t)frames * ch, 0.0f); });
    DIL_VERIFY2(out.valid(), out.error());
    const Granted g = out.granted();
    dil::test::detail::note("low latency: buffer " + std::to_string(g.buffer_frames) + " frames, " +
                        std::to_string(g.latency_ms) + " ms",
                    DIL_TEST_LOC_);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    DIL_VERIFY(out.frames() > 0);
}

DIL_TEST(audio_device, two_wavs_overlapped_through_the_mixer)
{
    if (getenv("DIL_AUDIO_OFFLINE"))
        DIL_SKIP("offline run");
    // Back from offline: the next play opens the device.
    mixer::use_device();
    const std::string a = write_tone_wav("dev_a.wav", 44100, 1, 1.0, 523.25, 0.15f);
    const std::string b = write_tone_wav("dev_b.wav", 48000, 2, 1.0, 659.25, 0.15f);
    Player pa, pb;
    int loaded = 0, finished = 0;
    for (Player* p : {&pa, &pb})
    {
        p->on_loaded([&] { ++loaded; });
        p->on_finished([&] { ++finished; });
    }
    pa.open(a);
    pb.open(b);
    DIL_VERIFY(pump_until([&] { return loaded == 2; }, 2000));
    pa.play();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    pb.play();
    DIL_VERIFY2(pump_until([&] { return finished == 2; }, 3000), mixer::error());
    const Granted g = mixer::granted();
    dil::test::detail::note("mixer at " + std::to_string(g.sample_rate) + " Hz; underruns " +
                        std::to_string(mixer::underruns()),
                    DIL_TEST_LOC_);
    DIL_COMPARE(mixer::underruns(), (uint64_t)0);
}

int main(int argc, char** argv)
{
    std::filesystem::create_directories("build/dil-audio");
    return dil::test::run(argc, argv);
}

// A WAV written to and read from a UTF-8 path: an AudioRecorder's outputLocation
// under a non-ASCII user name. std::fopen() read the bytes in the ANSI code page
// on Windows, so the writer made some other file (or none) and the readers did
// not find it (review 2026-11-05b).
DIL_TEST(audio_wav, a_utf8_path_is_written_and_read_back)
{
    namespace fs = std::filesystem;
    std::error_code   ec;
    const std::string dir = "build/audio-dtest-wav";
    fs::create_directories(fs::u8path(dir), ec);
    const std::string path = dir + "/rec-caf\xc3\xa9-\xe2\x82\xac.wav";
    fs::remove(fs::u8path(path), ec);

    dil::WavWriter w;
    EXPECT2(w.open(path, 2, 8000, dil::WavSampleFormat::PCM16), "the writer opens a UTF-8 path");
    std::vector<float> frames(2 * 800, 0.25f);
    w.write(frames.data(), 800);
    w.close();
    EXPECT2(fs::exists(fs::u8path(path), ec), "...the file of that name is there");

    const dil::WavInfo info = dil::read_wav_info_file(path);
    EXPECT2(info.channels == 2 && info.sample_rate == 8000, "read_wav_info_file reads it back");
    dil::WavInfo pcm_info;
    const std::vector<uint8_t> pcm = dil::read_wav_pcm_file(path, &pcm_info);
    EXPECT2(pcm.size() == 800u * 2u * 2u, "read_wav_pcm_file reads every sample");
    fs::remove(fs::u8path(path), ec);
}
