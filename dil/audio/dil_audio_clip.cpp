// dil::audio::Clip -- a short sound decoded whole, each play() a voice of its
// own. See dil_audio.h.

#include "dil/audio/dil_audio.h"
#include "dil/runtime/dil_after.h"

#include <algorithm>
#include <atomic>
#include <new>
#include <mutex>
#include <thread>

namespace dil {
namespace audio {

struct Clip::Pcm
{
    std::atomic<int>   status{Clip::Loading};
    std::string        error;       // written by the loader before status moves on
    int                rate     = 0;
    int                channels = 0;
    std::vector<float> samples;     // interleaved, read-only once Ready
    Clip*              owner    = nullptr;   // frame thread: null once the Clip is gone
};

namespace {

class ClipVoice final : public Voice
{
public:
    ClipVoice(std::shared_ptr<Clip::Pcm> pcm, int loops)
        : pcm_(std::move(pcm)), loops_(loops)
    {
    }

    int sample_rate() const override { return pcm_->rate; }
    int channels() const override { return pcm_->channels; }

    int pull(float* out, int frames) override
    {
        const int    ch    = pcm_->channels;
        const size_t total = pcm_->samples.size() / (size_t)ch;
        int done = 0;
        while (done < frames && total)
        {
            if (at_ >= total)
            {
                if (loops_ == 1)
                    break;
                if (loops_ > 1)
                    --loops_;
                at_ = 0;
            }
            size_t n = total - at_;
            if (n > (size_t)(frames - done))
                n = (size_t)(frames - done);
            std::copy(pcm_->samples.begin() + (ptrdiff_t)(at_ * ch),
                      pcm_->samples.begin() + (ptrdiff_t)((at_ + n) * ch),
                      out + (size_t)done * ch);
            at_  += n;
            done += (int)n;
        }
        return done;
    }

private:
    std::shared_ptr<Clip::Pcm> pcm_;
    int    loops_;
    size_t at_ = 0;
};

void load_worker(std::shared_ptr<Clip::Pcm> pcm, std::string source)
{
    std::string err;
    // Two steps, as Player's worker: open_decoder() starts by clearing the error,
    // and "cannot open /x" came out as "no source".
    std::unique_ptr<Reader>  r   = open_source(source, err);
    std::unique_ptr<Decoder> dec = r ? open_decoder(std::move(r), err) : nullptr;
    if (dec)
    {
        const int ch = dec->channels();
        std::vector<float> all;
        bool too_long = false;
        // The length is the header's word (a FLAC's STREAMINFO, an Ogg's last
        // granule), not bounded by the file's size: trusted for the first
        // 64 MB only. A Clip is a short sound: past kMaxSamples (256 MB of
        // floats, some 11 minutes of 48 kHz stereo) it is an error rather
        // than an allocation that fails -- DIL builds without exceptions, so
        // a bad_alloc on this detached thread would end the app.
        constexpr uint64_t kMaxSamples = (uint64_t)1 << 26;
        // The header only sizes the first reservation: a length past the
        // file loads what is there (audio_dtest's header test).
        const uint64_t     want        = dec->length() * (uint64_t)ch;
        {
            if (want)
                all.reserve((size_t)std::min<uint64_t>(want, (uint64_t)1 << 24));
            std::vector<float> buf((size_t)4096 * ch);
            for (;;)
            {
                const int got = dec->read(buf.data(), 4096);
                if (got <= 0)
                    break;
                if (all.size() + (uint64_t)got * ch > kMaxSamples)
                {
                    too_long = true;   // the header said less than the stream holds
                    break;
                }
                all.insert(all.end(), buf.begin(), buf.begin() + (ptrdiff_t)got * ch);
            }
        }
        if (too_long)
            std::vector<float>().swap(all);
        if (too_long)
            err = "the sound is too long to hold in memory";
        else if (all.empty())
            err = "the sound is empty";
        else
        {
            pcm->rate     = dec->sample_rate();
            pcm->channels = ch;
            pcm->samples  = std::move(all);
        }
    }
    if (pcm->samples.empty())
    {
        pcm->error = err.empty() ? std::string("could not decode ") + source : err;
        pcm->status.store(Clip::Error);
    }
    else
        pcm->status.store(Clip::Ready);
    dil::post([pcm] {
        if (Clip* c = pcm->owner)
            c->loaded_();
    });
}

} // namespace

Clip::Clip() = default;

Clip::~Clip()
{
    if (pcm_)
        pcm_->owner = nullptr;
    *self_ = nullptr;
    for (VoiceId v : voices_)
        mixer::stop(v);
}

void Clip::load(const std::string& source)
{
    stop();
    if (pcm_)
        pcm_->owner = nullptr;
    pcm_.reset();
    pending_ = false;
    source_  = source;
    if (source.empty())
    {
        if (auto f = on_status_)
            f();
        return;
    }
    pcm_        = std::make_shared<Pcm>();
    pcm_->owner = this;
    std::thread(load_worker, pcm_, source).detach();
    if (auto f = on_status_)
        f();
}

Clip::Status Clip::status() const
{
    if (!pcm_)
        return Null;
    return (Status)pcm_->status.load();
}

std::string Clip::error() const
{
    return status() == Error ? pcm_->error : std::string();
}

int64_t Clip::duration_ms() const
{
    if (status() != Ready || pcm_->rate <= 0)
        return 0;
    return (int64_t)(pcm_->samples.size() / (size_t)pcm_->channels) * 1000 / pcm_->rate;
}

void Clip::loaded_()
{
    // Through a copy, and only on while this Clip still owns its sound: the
    // handler may set itself again, load another source, or let the Clip go
    // (review 2026-11-04b).
    const std::shared_ptr<Pcm> pcm = pcm_;
    if (auto f = on_status_)
    {
        f();
        if (!pcm || pcm->owner != this || pcm_ != pcm)
            return;
    }
    if (pending_ && status() == Ready)
    {
        pending_ = false;
        play(pending_gain_, pending_loops_);
    }
    pending_ = false;
}

VoiceId Clip::play(float gain, int loops)
{
    const Status s = status();
    if (s == Loading)
    {
        pending_       = true;
        pending_gain_  = gain;
        pending_loops_ = loops;
        return 0;
    }
    if (s != Ready)
        return 0;
    // The end goes to the Clip, whatever it has loaded since (see self_).
    std::shared_ptr<Clip*> self = self_;
    VoiceId id = 0;
    id = mixer::play(std::make_shared<ClipVoice>(pcm_, loops == 0 ? 1 : loops), gain, [self] {
        // Which voice ended is not said; the Clip asks the mixer instead.
        if (Clip* c = *self)
            c->voice_done_();
    });
    if (id)
    {
        const bool was = !voices_.empty();
        voices_.push_back(id);
        if (!was)
            if (auto f = on_started_)   // a copy: the handler may set itself again
                f();
    }
    return id;
}

void Clip::voice_done_()
{
    const bool had = !voices_.empty();
    std::vector<VoiceId> live;
    for (VoiceId v : voices_)
        if (mixer::active(v))
            live.push_back(v);
    voices_.swap(live);
    if (had && voices_.empty())
        if (auto f = on_stopped_)
            f();
}

void Clip::stop()
{
    for (VoiceId v : voices_)
        mixer::stop(v);
    // Their ends arrive as voice_done_(), which says stopped once all are gone.
    pending_ = false;
}

void Clip::set_gain(float gain)
{
    for (VoiceId v : voices_)
        mixer::set_gain(v, gain);
}

} // namespace audio
} // namespace dil
