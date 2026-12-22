// MP3, through minimp3 (dil/third_party/audio/minimp3*.h, CC0). Compiled only
// with dil_app(... AUDIO mp3).
//
// minimp3_ex scans the stream once when it opens (on the player's decoding
// thread) to know its length and to seek to the sample; a file is read
// through the Reader, an asset in memory is decoded in place.

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_FLOAT_OUTPUT
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push, 0)
#elif defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#endif
#include "dil/third_party/audio/minimp3_ex.h"
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#elif defined(__clang__)
#pragma clang diagnostic pop
#endif

#include "dil/audio/dil_audio_decoders.h"

#include <cstring>

namespace dil {
namespace audio {
namespace detail {
namespace {

class Mp3Decoder final : public Decoder
{
public:
    ~Mp3Decoder() override
    {
        if (opened_)
            mp3dec_ex_close(&dec_);
    }

    bool open(std::unique_ptr<Reader> r, std::string& error)
    {
        r_ = std::move(r);
        memset(&dec_, 0, sizeof dec_);
        int rc;
        if (const uint8_t* d = r_->data())
            rc = mp3dec_ex_open_buf(&dec_, d, (size_t)r_->size(), MP3D_SEEK_TO_SAMPLE);
        else
        {
            io_.read      = [](void* buf, size_t size, void* user) -> size_t { return ((Reader*)user)->read(buf, size); };
            io_.read_data = r_.get();
            io_.seek      = [](uint64_t pos, void* user) -> int { return ((Reader*)user)->seek(pos) ? 0 : -1; };
            io_.seek_data = r_.get();
            rc = mp3dec_ex_open_cb(&dec_, &io_, MP3D_SEEK_TO_SAMPLE);
        }
        if (rc != 0 || dec_.info.channels < 1 || dec_.info.hz < 1)
        {
            if (rc == 0)
                mp3dec_ex_close(&dec_);
            error = "not an MP3 stream this can decode";
            return false;
        }
        opened_ = true;
        return true;
    }

    int      sample_rate() const override { return dec_.info.hz; }
    int      channels() const override { return dec_.info.channels; }
    uint64_t length() const override { return dec_.samples / (uint64_t)dec_.info.channels; }

    int read(float* out, int frames) override
    {
        const size_t got = mp3dec_ex_read(&dec_, out, (size_t)frames * dec_.info.channels);
        return (int)(got / (size_t)dec_.info.channels);
    }

    bool seek(uint64_t frame) override
    {
        return mp3dec_ex_seek(&dec_, frame * (uint64_t)dec_.info.channels) == 0;
    }

private:
    std::unique_ptr<Reader> r_;
    mp3dec_ex_t             dec_;
    mp3dec_io_t             io_ = {};
    bool                    opened_ = false;
};

} // namespace

std::unique_ptr<Decoder> open_mp3(std::unique_ptr<Reader> r, std::string& error)
{
    std::unique_ptr<Mp3Decoder> d(new Mp3Decoder);
    if (!d->open(std::move(r), error))
        return nullptr;
    return d;
}

} // namespace detail
} // namespace audio
} // namespace dil
