// FLAC (native and Ogg-wrapped), through dr_flac (dil/third_party/audio/
// dr_flac.h, public domain / MIT-0). Compiled only with dil_app(... AUDIO flac).
// Streams through the Reader: a long lossless file is never held whole.

#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_WCHAR
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push, 0)
#elif defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#endif
#include "dil/third_party/audio/dr_flac.h"
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#elif defined(__clang__)
#pragma clang diagnostic pop
#endif

#include "dil/audio/dil_audio_decoders.h"

namespace dil {
namespace audio {
namespace detail {
namespace {

size_t on_read(void* user, void* out, size_t bytes) { return ((Reader*)user)->read(out, bytes); }

drflac_bool32 on_seek(void* user, int offset, drflac_seek_origin origin)
{
    Reader* r = (Reader*)user;
    int64_t to = offset;
    if (origin == DRFLAC_SEEK_CUR)
        to += (int64_t)r->tell();
    else if (origin == DRFLAC_SEEK_END)
        to += (int64_t)r->size();
    if (to < 0 || (uint64_t)to > r->size())
        return DRFLAC_FALSE;
    return r->seek((uint64_t)to) ? DRFLAC_TRUE : DRFLAC_FALSE;
}

drflac_bool32 on_tell(void* user, drflac_int64* at)
{
    *at = (drflac_int64)((Reader*)user)->tell();
    return DRFLAC_TRUE;
}

class FlacDecoder final : public Decoder
{
public:
    ~FlacDecoder() override
    {
        if (f_)
            drflac_close(f_);
    }

    bool open(std::unique_ptr<Reader> r, std::string& error)
    {
        r_ = std::move(r);
        f_ = drflac_open(on_read, on_seek, on_tell, r_.get(), nullptr);
        if (!f_ || f_->channels < 1 || f_->sampleRate < 1)
        {
            error = "not a FLAC stream this can decode";
            return false;
        }
        return true;
    }

    int      sample_rate() const override { return (int)f_->sampleRate; }
    int      channels() const override { return f_->channels; }
    uint64_t length() const override { return f_->totalPCMFrameCount; }

    int read(float* out, int frames) override
    {
        return (int)drflac_read_pcm_frames_f32(f_, (drflac_uint64)frames, out);
    }

    bool seek(uint64_t frame) override { return drflac_seek_to_pcm_frame(f_, frame) == DRFLAC_TRUE; }

private:
    std::unique_ptr<Reader> r_;
    drflac*                 f_ = nullptr;
};

} // namespace

std::unique_ptr<Decoder> open_flac(std::unique_ptr<Reader> r, std::string& error)
{
    std::unique_ptr<FlacDecoder> d(new FlacDecoder);
    if (!d->open(std::move(r), error))
        return nullptr;
    return d;
}

} // namespace detail
} // namespace audio
} // namespace dil
