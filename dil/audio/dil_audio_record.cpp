// dil::audio::Recorder -- the microphone into a WAV file. See dil_audio.h.
//
// The capture callback only copies into a ring and notes the peak; a writer
// thread of the Recorder's own converts to 16-bit and writes, so the audio
// thread never waits on the disk. Asks for the microphone permission first
// (dil::platform::request_permissions); a desktop grants it at once.

#include "dil/audio/dil_audio.h"
#include "dil/audio/dil_audio_dsp.h"
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_wav.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>

namespace dil {
namespace audio {

struct Recorder::Shared
{
    In                    in;
    detail::SampleRing    ring;
    WavWriter             wav;
    std::thread           writer;
    std::atomic<bool>     running{false};
    std::atomic<bool>     quit{false};
    std::atomic<uint64_t> written{0};     // frames on disk
    std::atomic<uint32_t> peak_bits{0};   // a float's bits: the loudest since take_peak()
    std::atomic<uint64_t> dropped{0};
    int                   rate     = 0;
    int                   channels = 0;
    std::string           error;
    unsigned              attempt  = 0;   // a start() whose permission answer is still out
};

namespace {

void write_loop(Recorder::Shared* sh)
{
    std::vector<float>   f(8192);
    std::vector<int16_t> s(8192);
    const int ch = sh->channels;
    for (;;)
    {
        const bool last = sh->quit.load();
        const size_t n = sh->ring.read(f.data(), f.size() - f.size() % (size_t)ch);
        if (n)
        {
            for (size_t i = 0; i < n; ++i)
            {
                float v = f[i] * 32767.0f;
                v = v > 32767.0f ? 32767.0f : (v < -32768.0f ? -32768.0f : v);
                s[i] = (int16_t)std::lrint(v);
            }
            sh->wav.write(s.data(), n / (size_t)ch);
            sh->written.fetch_add(n / (size_t)ch);
            continue;
        }
        if (last)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    sh->wav.close();
}

} // namespace

Recorder::Recorder()
    : sh_(std::make_shared<Shared>())
{
}

Recorder::~Recorder() { stop(); }

void Recorder::start(const std::string& path, const StreamOptions& options,
                     std::function<void(bool ok, const std::string& error)> done)
{
    stop();
    sh_->error.clear();
    const unsigned attempt = ++sh_->attempt;
    std::weak_ptr<Shared> weak = sh_;

    auto begin = [weak, attempt, path, options, done](bool granted) {
        std::shared_ptr<Shared> sh = weak.lock();
        if (!sh || sh->attempt != attempt)
            return;   // stopped, or started again, while the system asked
        auto fail = [&](const std::string& e) {
            sh->error = e;
            if (done)
                done(false, e);
        };
        if (!granted)
            return fail("the microphone permission was not granted");
        if (!can_record())
            return fail("recording is not in this build (dil_app(... AUDIO record))");

        Shared* raw = sh.get();
        sh->ring.reset((size_t)(options.sample_rate > 0 ? options.sample_rate : 48000) * 2 * 2);
        sh->quit.store(false);
        sh->written.store(0);
        sh->dropped.store(0);
        sh->in = In::open(options, [raw](const float* in, int frames, int channels) {
            const size_t n = (size_t)frames * channels;
            float peak = 0;
            for (size_t i = 0; i < n; ++i)
            {
                const float a = in[i] < 0 ? -in[i] : in[i];
                if (a > peak)
                    peak = a;
            }
            uint32_t bits;
            memcpy(&bits, &peak, 4);
            uint32_t cur = raw->peak_bits.load(std::memory_order_relaxed);
            // Positive floats order as their bits do.
            while (bits > cur && !raw->peak_bits.compare_exchange_weak(cur, bits, std::memory_order_relaxed))
            {
            }
            if (raw->ring.write(in, n, (size_t)channels) < n)
                raw->dropped.fetch_add(1, std::memory_order_relaxed);
        });
        if (!sh->in.valid())
            return fail(sh->in.error());
        const Granted g = sh->in.granted();
        sh->rate     = g.sample_rate;
        sh->channels = g.channels;
        if (!sh->wav.open(path, sh->channels, sh->rate, WavSampleFormat::PCM16))
        {
            sh->in.close();
            return fail("cannot write " + path);
        }
        sh->running.store(true);
        sh->writer = std::thread(write_loop, raw);
        if (done)
            done(true, std::string());
    };

    // The manifest's name everywhere: the Apple hosts map it to the microphone,
    // and a desktop without a permission model answers yes at once.
    platform::request_permissions({"android.permission.RECORD_AUDIO"}, begin);
}

void Recorder::stop()
{
    ++sh_->attempt;
    if (!sh_->running.load())
        return;
    sh_->in.close();   // the callback is over once this returns
    sh_->quit.store(true);
    if (sh_->writer.joinable())
        sh_->writer.join();
    sh_->running.store(false);
}

bool Recorder::recording() const { return sh_->running.load(); }

int64_t Recorder::duration_ms() const
{
    return sh_->rate > 0 ? (int64_t)(sh_->written.load() * 1000 / (uint64_t)sh_->rate) : 0;
}

float Recorder::take_peak()
{
    const uint32_t bits = sh_->peak_bits.exchange(0);
    float f;
    memcpy(&f, &bits, 4);
    return f;
}

std::string Recorder::error() const { return sh_->error; }

} // namespace audio
} // namespace dil
