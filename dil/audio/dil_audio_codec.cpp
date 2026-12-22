// dil_audio_codec.h's parts every AUDIO build has: rate and channel
// conversion, decoding a whole file, and the encoders' answers when their
// keyword is not in the build.

#include "dil/audio/dil_audio_codec.h"
#include "dil/audio/dil_audio_dsp.h"

#include <algorithm>

namespace dil {
namespace audio {

namespace {

struct Source
{
    const float* pcm      = nullptr;
    size_t       frames   = 0;
    size_t       at       = 0;
    int          channels = 1;
};

int pull(void* user, float* out, int frames)
{
    Source&      s = *(Source*)user;
    const size_t n = std::min((size_t)frames, s.frames - s.at);
    std::copy(s.pcm + s.at * s.channels, s.pcm + (s.at + n) * s.channels, out);
    s.at += n;
    return (int)n;
}

} // namespace

std::vector<float> convert(const float* pcm, size_t frames, int in_rate, int channels, int out_rate, int out_channels)
{
    // Nothing to make of a rate or a channel count of none: a rate of 0 sized
    // the output as frames * out / 0, and the resampler never moved on
    // (review 2026-11-04g).
    if ((!pcm && frames) || in_rate <= 0 || out_rate <= 0 || channels < 1 || out_channels < 1)
        return std::vector<float>();
    // Channels first, at the input rate.
    std::vector<float> mixed(frames * (size_t)out_channels);
    for (size_t f = 0; f < frames; ++f)
    {
        const float* in = pcm + f * (size_t)channels;
        if (out_channels == channels)
            std::copy(in, in + channels, &mixed[f * out_channels]);
        else if (out_channels == 1)
        {
            float sum = 0;
            for (int c = 0; c < channels; ++c)
                sum += in[c];
            mixed[f] = sum / (float)channels;
        }
        else
            for (int c = 0; c < out_channels; ++c)
                mixed[f * out_channels + c] = in[c < channels ? c : channels - 1];
    }
    if (in_rate == out_rate || frames == 0)
        return mixed;

    detail::Resampler rs;
    rs.setup(in_rate, out_rate, out_channels);
    Source src;
    src.pcm      = mixed.data();
    src.frames   = frames;
    src.channels = out_channels;
    detail::PullFn fn;
    fn.pull = &pull;
    fn.user = &src;
    std::vector<float> out;
    const size_t       expect = (size_t)((double)frames * out_rate / in_rate) + 1;
    out.resize(expect * (size_t)out_channels);
    size_t done = 0;
    while (done < expect)
    {
        const int got = rs.process(out.data() + done * out_channels, (int)std::min<size_t>(4096, expect - done), fn);
        if (got <= 0)
            break;
        done += (size_t)got;
    }
    out.resize(done * (size_t)out_channels);
    return out;
}

bool decode_all(std::unique_ptr<Reader> source, std::vector<float>& pcm, int& rate, int& channels,
                std::string& error)
{
    std::unique_ptr<Decoder> d = open_decoder(std::move(source), error);
    if (!d)
        return false;
    rate     = d->sample_rate();
    channels = d->channels();
    pcm.clear();
    std::vector<float> buf((size_t)4096 * channels);
    while (true)
    {
        const int got = d->read(buf.data(), 4096);
        if (got <= 0)
            break;
        pcm.insert(pcm.end(), buf.begin(), buf.begin() + (size_t)got * channels);
    }
    return true;
}

#if !DIL_AUDIO_OPUS
bool encode_opus(const float*, size_t, int, int, const OpusOptions&, std::string&, std::string& error)
{
    error = "Opus is not in this build (dil_app(... AUDIO opus))";
    return false;
}
#endif

#if !DIL_AUDIO_MP3ENC
bool encode_mp3(const float*, size_t, int, int, const Mp3Options&, std::string&, std::string& error)
{
    error = "MP3 encoding is not in this build (dil_app(... AUDIO mp3enc))";
    return false;
}
#endif

} // namespace audio
} // namespace dil
