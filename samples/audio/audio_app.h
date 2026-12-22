// samples/audio: the C++ behind the screen -- a metronome that clicks on the
// audio thread (sample-accurate, which a Timer on the frame thread is not), and
// the numbers the Metronome page shows: what the device granted, its latency,
// and the underrun count.
#pragma once

#include "dil/audio/dil_audio.h"

#include <atomic>
#include <cmath>
#include <memory>
#include <string>

namespace app {

// A click every beat, the first of each bar higher: rendered straight into the
// mixer at the device's rate, so the beat never drifts with the frame rate.
class Metronome final : public dil::audio::Voice
{
public:
    explicit Metronome(int rate)
        : rate_(rate)
    {
    }

    std::atomic<int> bpm{120};
    std::atomic<int> beats_per_bar{4};
    std::atomic<long> beats{0};   // clicks so far, for the screen's light

    int sample_rate() const override { return rate_; }
    int channels() const override { return 1; }

    int pull(float* out, int frames) override
    {
        const long period = (long)(60.0 * rate_ / (bpm.load() > 0 ? bpm.load() : 1));
        for (int i = 0; i < frames; ++i)
        {
            if (since_ >= period)
            {
                since_ = 0;
                const long b = beats.fetch_add(1);
                accent_ = (b % (beats_per_bar.load() > 0 ? beats_per_bar.load() : 4)) == 0;
            }
            float s = 0;
            const long click = rate_ / 50;   // 20 ms
            if (since_ < click)
            {
                const double f   = accent_ ? 1760.0 : 1320.0;
                const double env = std::exp(-(double)since_ / (rate_ * 0.004));
                s = (float)(0.6 * env * std::sin(2 * 3.14159265358979 * f * since_ / rate_));
            }
            out[i] = s;
            ++since_;
        }
        return frames;
    }

private:
    int  rate_;
    long since_  = 1L << 30;   // the first pull clicks at once
    bool accent_ = true;
};

struct MetronomeState
{
    std::shared_ptr<Metronome> voice;
    dil::audio::VoiceId        id = 0;
};

inline MetronomeState& metronome()
{
    static MetronomeState s;
    return s;
}

inline void metronome_start(int bpm)
{
    MetronomeState& m = metronome();
    if (m.id && dil::audio::mixer::active(m.id))
    {
        m.voice->bpm.store(bpm);
        return;
    }
    // Low latency for an instrument: the shared stream is asked for it from
    // the next open on.
    dil::audio::StreamOptions o;
    o.latency = dil::audio::Latency::Low;
    dil::audio::mixer::set_options(o);
    int rate = dil::audio::mixer::granted().sample_rate;
    m.voice = std::make_shared<Metronome>(rate > 0 ? rate : 48000);
    m.voice->bpm.store(bpm);
    m.id = dil::audio::mixer::play(m.voice, 1.0f);
}

inline void metronome_stop()
{
    MetronomeState& m = metronome();
    if (m.id)
        dil::audio::mixer::stop(m.id);
    m.id = 0;
}

inline void metronome_bpm(int bpm)
{
    if (metronome().voice)
        metronome().voice->bpm.store(bpm);
}

inline int metronome_beat()
{
    return metronome().voice ? (int)metronome().voice->beats.load() : 0;
}

inline std::string device_line()
{
    const dil::audio::Granted g = dil::audio::mixer::granted();
    if (g.sample_rate == 0)
    {
        const std::string e = dil::audio::mixer::error();
        return e.empty() ? std::string("output closed (opens with the next sound)") : "no output: " + e;
    }
    char buf[200];
    snprintf(buf, sizeof buf, "%d Hz, %d ch, burst %d frames, latency %.1f ms, underruns %llu", g.sample_rate,
             g.channels, g.buffer_frames, g.latency_ms, (unsigned long long)dil::audio::mixer::underruns());
    return buf;
}

} // namespace app
