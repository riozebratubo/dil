// dil::audio's internals shared by the mixer, the player and the recorder:
// a single-producer single-consumer ring, and the resampler. Not for apps.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace dil {
namespace audio {
namespace detail {

// One thread pushes, one pops, no locks: what crosses to and from the audio
// thread. Capacity is a power of two.
template <typename T>
class Ring
{
public:
    explicit Ring(size_t capacity_pow2 = 256)
        : buf_(capacity_pow2), mask_(capacity_pow2 - 1)
    {
    }

    bool push(const T& v)
    {
        const size_t w = w_.load(std::memory_order_relaxed);
        if (w - r_.load(std::memory_order_acquire) > mask_)
            return false;
        buf_[w & mask_] = v;
        w_.store(w + 1, std::memory_order_release);
        return true;
    }

    bool pop(T& v)
    {
        const size_t r = r_.load(std::memory_order_relaxed);
        if (r == w_.load(std::memory_order_acquire))
            return false;
        v = buf_[r & mask_];
        r_.store(r + 1, std::memory_order_release);
        return true;
    }

private:
    std::vector<T>      buf_;
    size_t              mask_;
    std::atomic<size_t> w_{0};
    std::atomic<size_t> r_{0};
};

// Interleaved float samples, one writer and one reader: the player's decoder
// thread ahead of the audio thread. Sizes are in samples.
class SampleRing
{
public:
    void reset(size_t capacity_samples)
    {
        size_t c = 1;
        while (c < capacity_samples)
            c <<= 1;
        buf_.assign(c, 0.0f);
        mask_ = c - 1;
        w_.store(0);
        r_.store(0);
    }

    size_t capacity() const { return buf_.size(); }
    size_t readable() const { return w_.load(std::memory_order_acquire) - r_.load(std::memory_order_relaxed); }
    size_t writable() const { return buf_.size() - (w_.load(std::memory_order_relaxed) - r_.load(std::memory_order_acquire)); }

    // Up to `n` samples, in whole frames of `frame` samples: the capacity is a
    // power of two, which three, five, six or seven channels do not divide, and
    // a frame cut at the end of the room was written again by the caller, so
    // every channel after it was shifted along (review 2026-11-01b: a 6-channel
    // WAV played its centre and LFE as left and right from 0.9 s on).
    size_t write(const float* src, size_t n, size_t frame = 1)
    {
        const size_t w = w_.load(std::memory_order_relaxed);
        size_t room = buf_.size() - (w - r_.load(std::memory_order_acquire));
        if (frame > 1)
            room -= room % frame;
        if (n > room)
            n = room;
        for (size_t i = 0; i < n; ++i)
            buf_[(w + i) & mask_] = src[i];
        w_.store(w + n, std::memory_order_release);
        return n;
    }

    size_t read(float* dst, size_t n)
    {
        const size_t r = r_.load(std::memory_order_relaxed);
        const size_t have = w_.load(std::memory_order_acquire) - r;
        if (n > have)
            n = have;
        for (size_t i = 0; i < n; ++i)
            dst[i] = buf_[(r + i) & mask_];
        r_.store(r + n, std::memory_order_release);
        return n;
    }

    // The reader drops everything written so far (a seek): reader side only.
    void drain() { r_.store(w_.load(std::memory_order_acquire), std::memory_order_release); }

    // The writer's position: every sample written so far is before it.
    size_t written() const { return w_.load(std::memory_order_acquire); }
    // Reader side: drops what is before `w`, a written() at or past the read
    // position (what was written up to then is not to be heard).
    void skip_to(size_t w) { r_.store(w, std::memory_order_release); }

private:
    std::vector<float>  buf_;
    size_t              mask_ = 0;
    std::atomic<size_t> w_{0};
    std::atomic<size_t> r_{0};
};

// A pull source the resampler draws from: up to `frames` interleaved frames,
// fewer at the end.
struct PullFn
{
    int (*pull)(void* user, float* out, int frames) = nullptr;
    void* user = nullptr;
};

// Windowed-sinc resampling, 32 taps, 128 phases interpolated: clean enough
// for music between the usual rates (44.1 / 48 / 22.05 / 96 kHz), cheap
// enough to run per voice on the audio thread. The cutoff follows the ratio
// downwards, so going down a rate does not alias. Allocates only in setup().
class Resampler
{
public:
    static constexpr int kHalf   = 16;          // taps each side
    static constexpr int kTaps   = 2 * kHalf;
    static constexpr int kPhases = 128;
    static constexpr int kChunk  = 256;         // frames pulled at a time

    void setup(int in_rate, int out_rate, int channels)
    {
        in_rate_  = in_rate;
        out_rate_ = out_rate;
        ch_       = channels;
        step_     = (double)in_rate / (double)out_rate;
        const double fc = 0.94 * (out_rate < in_rate ? (double)out_rate / in_rate : 1.0);
        table_.assign((size_t)(kPhases + 1) * kTaps, 0.0f);
        for (int p = 0; p <= kPhases; ++p)
        {
            const double frac = (double)p / kPhases;
            double sum = 0;
            for (int t = 0; t < kTaps; ++t)
            {
                const double x = (double)(t - kHalf + 1) - frac;   // distance from the output point
                double s = fc;
                if (std::fabs(x) > 1e-9)
                    s = std::sin(M_PI_ * fc * x) / (M_PI_ * x);
                // Blackman over the span (-kHalf, kHalf).
                const double w = 0.42 + 0.5 * std::cos(M_PI_ * x / kHalf) + 0.08 * std::cos(2 * M_PI_ * x / kHalf);
                const double v = std::fabs(x) >= kHalf ? 0.0 : s * w;
                table_[(size_t)p * kTaps + t] = (float)v;
                sum += v;
            }
            // Unity gain at DC, whatever the phase.
            if (sum != 0)
                for (int t = 0; t < kTaps; ++t)
                    table_[(size_t)p * kTaps + t] = (float)(table_[(size_t)p * kTaps + t] / sum);
        }
        buf_.assign((size_t)(kChunk + kTaps + 4) * channels, 0.0f);
        reset();
    }

    // Back to an empty history (a seek, a loop that did not join).
    void reset()
    {
        std::fill(buf_.begin(), buf_.end(), 0.0f);
        // The first output point sits kHalf-1 frames in, behind silence.
        have_     = kHalf - 1;
        pos_      = (double)(kHalf - 1);
        ended_    = false;
        tail_     = 0;
        origin_   = -(kHalf - 1);
        real_end_ = 0;
    }

    bool passthrough() const { return in_rate_ == out_rate_; }

    // Exactly `frames` output frames unless the source ended; returns how many.
    int process(float* out, int frames, PullFn src)
    {
        int done = 0;
        while (done < frames)
        {
            // Make sure base+kHalf is in the buffer; fill() slides it first.
            int base = (int)pos_;
            while (base + kHalf >= have_)
            {
                if (!fill(src))
                    return done;   // the source and its tail are spent
                base = (int)pos_;
            }
            // Past the last real input frame: what is left is the filter's tail,
            // and a stream of N frames makes N * out/in, no more.
            if (ended_ && (double)origin_ + pos_ >= (double)real_end_)
                return done;
            const double frac  = pos_ - base;
            const double pf    = frac * kPhases;
            const int    p     = (int)pf;
            const float  mix   = (float)(pf - p);
            const float* row0  = &table_[(size_t)p * kTaps];
            const float* row1  = row0 + kTaps;
            for (int c = 0; c < ch_; ++c)
            {
                float acc = 0;
                const float* x = &buf_[(size_t)(base - kHalf + 1) * ch_ + c];
                for (int t = 0; t < kTaps; ++t)
                {
                    const float k = row0[t] + (row1[t] - row0[t]) * mix;
                    acc += x[(size_t)t * ch_] * k;
                }
                out[(size_t)done * ch_ + c] = acc;
            }
            ++done;
            pos_ += step_;
        }
        return done;
    }

    // Input frames consumed so far are behind pos_; for a position readout the
    // caller counts output frames instead.

private:
    int    in_rate_ = 0, out_rate_ = 0, ch_ = 2;
    double step_   = 1.0;
    double pos_    = 0;
    int    have_   = 0;      // frames in buf_
    bool   ended_  = false;
    int    tail_   = 0;      // zero frames appended after the end
    int64_t origin_   = 0;   // the input frame buf_[0] is (negative: the silent history)
    int64_t real_end_ = 0;   // once ended: the input frame after the last real one
    std::vector<float> table_;
    std::vector<float> buf_;

    static constexpr double M_PI_ = 3.14159265358979323846;

    bool fill(PullFn src)
    {
        // Drop what the window has passed, so there is always a chunk's room:
        // what stays is at most the window itself.
        const int drop = std::min((int)pos_ - (kHalf - 1), have_);
        if (drop > 0)
        {
            std::memmove(buf_.data(), buf_.data() + (size_t)drop * ch_, (size_t)(have_ - drop) * ch_ * sizeof(float));
            have_   -= drop;
            pos_    -= drop;
            origin_ += drop;
        }
        const int room = (int)(buf_.size() / ch_) - have_;
        if (room <= 0)
            return false;
        int want = room < kChunk ? room : kChunk;
        float* dst = &buf_[(size_t)have_ * ch_];
        int got = 0;
        if (!ended_)
        {
            got = src.pull(src.user, dst, want);
            if (got < want)
            {
                ended_    = true;
                real_end_ = origin_ + have_ + got;
            }
        }
        if (ended_ && got < want)
        {
            // Let the last real samples through the filter.
            const int pad = std::min(want - got, kHalf + 1 - tail_);
            if (pad > 0)
            {
                std::memset(dst + (size_t)got * ch_, 0, (size_t)pad * ch_ * sizeof(float));
                tail_ += pad;
                got += pad;
            }
        }
        have_ += got;
        return got > 0;
    }
};

} // namespace detail
} // namespace audio
} // namespace dil
