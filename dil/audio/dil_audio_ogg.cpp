// Ogg Vorbis, through stb_vorbis (dil/third_party/audio/stb_vorbis.c, public
// domain / MIT). Compiled only with dil_app(... AUDIO ogg).
//
// stb_vorbis decodes from memory (or a FILE*, which an APK entry is not): an
// asset mapped in place is decoded where it lies, a file is read whole first.
// Ogg files in apps are sound effects and loops, so that is a few megabytes at
// most; a long recording belongs in a format that streams (MP3, FLAC, WAV).

#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push, 0)
#elif defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#endif
#include "dil/third_party/audio/stb_vorbis.c"
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#elif defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
// stb_vorbis leaves its one-letter macros behind (L, C, R): out of the way of
// what follows.
#undef L
#undef C
#undef R

#include "dil/audio/dil_audio_decoders.h"

namespace dil {
namespace audio {
namespace detail {
namespace {

class OggDecoder final : public Decoder
{
public:
    ~OggDecoder() override
    {
        if (v_)
            stb_vorbis_close(v_);
    }

    bool open(std::unique_ptr<Reader> r, std::string& error)
    {
        r_ = std::move(r);
        const uint8_t* d = r_->data();
        size_t         n = (size_t)r_->size();
        if (!d)
        {
            bytes_.resize(n);
            r_->seek(0);
            if (r_->read(bytes_.data(), n) != n)
            {
                error = "could not read the Ogg file";
                return false;
            }
            d = bytes_.data();
        }
        int err = 0;
        v_ = stb_vorbis_open_memory(d, (int)n, &err, nullptr);
        if (!v_)
        {
            error = "not an Ogg Vorbis stream this can decode";
            return false;
        }
        const stb_vorbis_info info = stb_vorbis_get_info(v_);
        rate_   = (int)info.sample_rate;
        ch_     = info.channels;
        length_ = stb_vorbis_stream_length_in_samples(v_);
        if (ch_ <= 0 || rate_ <= 0)
        {
            error = "an Ogg Vorbis stream with no channels or no sample rate";
            return false;
        }
        return true;
    }

    int      sample_rate() const override { return rate_; }
    int      channels() const override { return ch_; }
    uint64_t length() const override { return length_; }

    int read(float* out, int frames) override
    {
        int done = 0;
        while (done < frames)
        {
            const int got = stb_vorbis_get_samples_float_interleaved(v_, ch_, out + (size_t)done * ch_,
                                                                     (frames - done) * ch_);
            if (got <= 0)
                break;
            done += got;
        }
        return done;
    }

    bool seek(uint64_t frame) override { return stb_vorbis_seek(v_, (unsigned)frame) != 0; }

private:
    std::unique_ptr<Reader> r_;
    std::vector<uint8_t>    bytes_;
    stb_vorbis*             v_      = nullptr;
    int                     rate_   = 0;
    int                     ch_     = 0;
    uint64_t                length_ = 0;
};

} // namespace

std::unique_ptr<Decoder> open_ogg(std::unique_ptr<Reader> r, std::string& error)
{
    std::unique_ptr<OggDecoder> d(new OggDecoder);
    if (!d->open(std::move(r), error))
        return nullptr;
    return d;
}

} // namespace detail
} // namespace audio
} // namespace dil
