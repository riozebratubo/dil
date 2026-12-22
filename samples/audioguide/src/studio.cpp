#include "studio.h"

#include "dil/audio/dil_audio.h"
#include "dil/audio/dil_audio_codec.h"
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_toast.h"
#include "dil/runtime/dil_worker.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

namespace fs = std::filesystem;

namespace tapes {

namespace {

//-----------------------------------------------------------------------------
// Files
//-----------------------------------------------------------------------------

fs::path fs_path(const std::string& utf8) { return fs::u8path(utf8); }

std::string memo_dir() { return dil::platform::files_dir() + "/memos"; }
std::string share_dir() { return "share"; }   // under files_dir(), for share_file()

bool write_bytes(const std::string& path, const std::string& bytes)
{
    std::error_code ec;
    fs::create_directories(fs_path(path).parent_path(), ec);
    std::ofstream f(fs_path(path), std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), (std::streamsize)bytes.size());
    return (bool)f;
}

std::string clock_text(int64_t ms)
{
    const int64_t s = ms / 1000;
    char buf[32];
    snprintf(buf, sizeof buf, "%d:%02d", (int)(s / 60), (int)(s % 60));
    return buf;
}

//-----------------------------------------------------------------------------
// The memo list
//-----------------------------------------------------------------------------

dil::VecModel<ui::MemoRow> g_memos;
dil::SerialWorker          g_worker;   // encoding, off the frame thread

// A memo's length, from the file: decoding is the honest way to know an Opus
// file's length. Short memos, so it is cheap.
int64_t length_ms(const std::string& file)
{
    std::string error;
    auto src = dil::audio::open_source(file, error);
    if (!src)
        return 0;
    auto dec = dil::audio::open_decoder(std::move(src), error);
    if (!dec || dec->sample_rate() <= 0)
        return 0;
    if (dec->length() > 0)
        return (int64_t)(dec->length() * 1000 / (uint64_t)dec->sample_rate());
    std::vector<float> buf(4096 * (size_t)dec->channels());
    uint64_t frames = 0;
    for (int n; (n = dec->read(buf.data(), 4096)) > 0;)
        frames += (uint64_t)n;
    return (int64_t)(frames * 1000 / (uint64_t)dec->sample_rate());
}

ui::MemoRow row_for(const fs::path& p, int index)
{
    ui::MemoRow r;
    r.file   = p.u8string();
    r.name   = "Memo " + std::to_string(index);
    r.length = clock_text(length_ms(r.file));
    // The file's name is its date: memo-20261019-140512.opus.
    const std::string stem = p.stem().u8string();
    if (stem.size() == 20)
        r.date = stem.substr(5, 4) + "-" + stem.substr(9, 2) + "-" + stem.substr(11, 2) + " " +
                 stem.substr(14, 2) + ":" + stem.substr(16, 2);
    return r;
}

// Reads the folder on the worker (lengths mean decoding), then hands the rows
// to the frame thread, the only one that may touch a model or a global.
void refresh()
{
    g_worker.post([] {
        std::vector<fs::path> files;
        std::error_code       ec;
        for (fs::directory_iterator it(fs_path(memo_dir()), ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".opus")
                files.push_back(it->path());
        std::sort(files.begin(), files.end());   // by name, which is by date
        std::vector<ui::MemoRow> rows;
        for (size_t i = 0; i < files.size(); ++i)
            rows.push_back(row_for(files[i], (int)i + 1));
        std::reverse(rows.begin(), rows.end());   // newest first
        dil::post([rows = std::move(rows)]() mutable {
            g_memos.assign(std::move(rows));
            ui::Studio::set_memoCount(g_memos.count());
        });
    });
}

std::string new_memo_path()
{
    const std::time_t t = std::time(nullptr);
    char buf[64];
    std::strftime(buf, sizeof buf, "memo-%Y%m%d-%H%M%S.opus", std::localtime(&t));
    return memo_dir() + "/" + buf;
}

//-----------------------------------------------------------------------------
// The tone: a voice the mixer pulls on the audio thread
//-----------------------------------------------------------------------------

// A sine with a soft edge. The frame thread writes the targets (atomics: no
// lock may be taken on the audio thread); pull() glides towards them, so a
// slider dragged never clicks.
class ToneVoice final : public dil::audio::Voice
{
public:
    std::atomic<float> hz{440.0f};
    std::atomic<float> gain{0.2f};

    int sample_rate() const override { return kRate; }
    int channels() const override { return 1; }

    int pull(float* out, int frames) override
    {
        const float want_hz   = hz.load(std::memory_order_relaxed);
        const float want_gain = gain.load(std::memory_order_relaxed);
        for (int i = 0; i < frames; ++i)
        {
            hz_   += (want_hz - hz_) * 0.001f;     // ~20 ms glide at 48 kHz
            gain_ += (want_gain - gain_) * 0.001f;
            phase_ += 2.0 * 3.14159265358979 * hz_ / kRate;
            if (phase_ > 2.0 * 3.14159265358979)
                phase_ -= 2.0 * 3.14159265358979;
            out[i] = gain_ * (float)std::sin(phase_);
        }
        return frames;   // never ends by itself: stop() ends it
    }

private:
    static constexpr int kRate = 48000;   // the mixer resamples to the device's
    double phase_ = 0;
    float  hz_    = 440.0f;
    float  gain_  = 0.0f;                 // fades in from silence
};

std::shared_ptr<ToneVoice> g_tone;
dil::audio::VoiceId        g_tone_id = 0;

} // namespace

//-----------------------------------------------------------------------------

void ensure()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    std::error_code ec;
    fs::create_directories(fs_path(memo_dir()), ec);
    ui::Studio::set_recordPath(dil::platform::cache_dir() + "/take.wav");
    refresh();
}

dil::Model<ui::MemoRow>* memos()
{
    ensure();   // the preview reaches the C++ through this first
    return &g_memos;
}

void keep_take(const std::string& wav)
{
    if (wav.empty())
        return;
    // Its own name, so the next take cannot write over it while it encodes.
    const std::string mine = dil::platform::cache_dir() + "/encoding.wav";
    std::error_code   ec;
    fs::rename(fs_path(wav), fs_path(mine), ec);
    if (ec)
        return;
    ui::Studio::set_encoding(true);
    const std::string out = new_memo_path();
    g_worker.post([mine, out] {
        // Off the frame thread: decode the WAV, encode it as Opus, write it.
        std::string        error, ogg;
        std::vector<float> pcm;
        int                rate = 0, channels = 0;
        auto               src  = dil::audio::open_source(mine, error);
        bool ok = src && dil::audio::decode_all(std::move(src), pcm, rate, channels, error) && !pcm.empty();
        if (ok)
        {
            dil::audio::OpusOptions o;   // 16 kHz mono, 24 kbit/s: speech
            ok = dil::audio::encode_opus(pcm.data(), pcm.size() / (size_t)channels, rate, channels, o, ogg,
                                         error) &&
                 write_bytes(out, ogg);
        }
        std::error_code e;
        fs::remove(fs_path(mine), e);
        // Back to the frame thread for everything the screens see.
        dil::post([ok, error] {
            ui::Studio::set_encoding(false);
            if (!ok)
                dil::toast::show("Couldn't keep the memo: " + (error.empty() ? std::string("nothing recorded") : error));
            refresh();
        });
    });
}

void delete_memo(const std::string& file)
{
    std::error_code ec;
    fs::remove(fs_path(file), ec);
    refresh();
}

void share_memo(const std::string& file)
{
    g_worker.post([file] {
        // Opus is small, but not every app on the other side plays it: MP3 does.
        std::string        error, mp3;
        std::vector<float> pcm;
        int                rate = 0, channels = 0;
        auto               src  = dil::audio::open_source(file, error);
        bool ok = src && dil::audio::decode_all(std::move(src), pcm, rate, channels, error) &&
                  dil::audio::encode_mp3(pcm.data(), pcm.size() / (size_t)channels, rate, channels,
                                         dil::audio::Mp3Options{}, mp3, error);
        const std::string rel = share_dir() + "/" + fs_path(file).stem().u8string() + ".mp3";
        ok = ok && write_bytes(dil::platform::files_dir() + "/" + rel, mp3);
        dil::post([ok, rel, error] {
            if (!ok || !dil::platform::share_file(rel, "audio/mpeg"))
                dil::toast::show(error.empty() ? std::string("Couldn't share the memo") : error);
        });
    });
}

//-----------------------------------------------------------------------------

void tone_start(double hz, double gain)
{
    if (g_tone_id && dil::audio::mixer::active(g_tone_id))
        return tone_set(hz, gain);
    g_tone = std::make_shared<ToneVoice>();
    tone_set(hz, gain);
    g_tone_id = dil::audio::mixer::play(g_tone, 1.0f, [] {
        // On the frame thread, once the voice is gone (stopped, or the
        // output could not keep it).
        g_tone_id = 0;
        ui::Studio::set_toneOn(false);
    });
    ui::Studio::set_toneOn(g_tone_id != 0);
    if (!g_tone_id)
        dil::toast::show("No audio output: " + dil::audio::mixer::error());
}

void tone_stop()
{
    if (g_tone_id)
        dil::audio::mixer::stop(g_tone_id);   // fades out over a few ms
}

void tone_set(double hz, double gain)
{
    if (!g_tone)
        return;
    g_tone->hz.store((float)hz, std::memory_order_relaxed);
    g_tone->gain.store((float)gain, std::memory_order_relaxed);
}

void set_low_latency(bool on)
{
    dil::audio::StreamOptions o = dil::audio::mixer::options();
    o.latency = on ? dil::audio::Latency::Low : dil::audio::Latency::Normal;
    dil::audio::mixer::set_options(o);   // an open stream reopens at once; voices carry on
}

std::string device_line()
{
    const dil::audio::Granted g = dil::audio::mixer::granted();
    if (g.sample_rate == 0)
    {
        const std::string e = dil::audio::mixer::error();
        return e.empty() ? std::string("output closed (it opens with the next sound)") : "no output: " + e;
    }
    char buf[200];
    snprintf(buf, sizeof buf, "%d Hz, %d ch, %d frames a callback, %.1f ms latency, %llu underruns",
             g.sample_rate, g.channels, g.buffer_frames, g.latency_ms,
             (unsigned long long)dil::audio::mixer::underruns());
    return buf;
}

} // namespace tapes
