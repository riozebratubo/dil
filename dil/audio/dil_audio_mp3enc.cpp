// MP3 encoding on the vendored shine 3.1.1 (LGPL-2.0): encode_mp3().
// `dil_app(... AUDIO mp3enc)`. Plain frames, no ID3 tag (nothing names anyone).

#include "dil/audio/dil_audio_codec.h"

extern "C" {
#include "layer3.h"
}

#include <algorithm>
#include <cstring>

namespace dil {
namespace audio {

bool encode_mp3(const float* pcm, size_t frames, int rate, int channels, const Mp3Options& o, std::string& mp3,
                std::string& error)
{
    const int ch = o.channels == 2 ? 2 : 1;
    if ((!pcm && frames) || rate < 1 || rate > 768000 || channels < 1)
    {
        error = "the PCM given has no rate or no channels";
        return false;
    }
    if (shine_check_config(o.sample_rate, o.bitrate_kbps) < 0)
    {
        error = "MP3 has no such rate and bitrate together";
        return false;
    }
    const std::vector<float> in = convert(pcm, frames, rate, channels, o.sample_rate, ch);
    const size_t             n  = in.size() / (size_t)ch;

    shine_config_t config;
    shine_set_config_mpeg_defaults(&config.mpeg);
    config.wave.channels   = ch == 2 ? PCM_STEREO : PCM_MONO;
    config.wave.samplerate = o.sample_rate;
    config.mpeg.mode       = ch == 2 ? JOINT_STEREO : MONO;
    config.mpeg.bitr       = o.bitrate_kbps;
    shine_t s = shine_initialise(&config);
    if (!s)
    {
        error = "the MP3 encoder could not start";
        return false;
    }
    const int            per = shine_samples_per_pass(s);   // frames per call
    std::vector<int16_t> buf((size_t)per * ch);
    std::string          out;
    for (size_t at = 0; at < n; at += (size_t)per)
    {
        std::fill(buf.begin(), buf.end(), (int16_t)0);
        const size_t take = std::min((size_t)per, n - at);
        for (size_t i = 0; i < take * (size_t)ch; ++i)
        {
            const float v = std::max(-1.0f, std::min(1.0f, in[at * ch + i]));
            buf[i]        = (int16_t)(v * 32767.0f);
        }
        int            written = 0;
        unsigned char* data    = shine_encode_buffer_interleaved(s, buf.data(), &written);
        if (data && written > 0)
            out.append((const char*)data, (size_t)written);
    }
    int            written = 0;
    unsigned char* data    = shine_flush(s, &written);
    if (data && written > 0)
        out.append((const char*)data, (size_t)written);
    shine_close(s);
    mp3.swap(out);
    return true;
}

} // namespace audio
} // namespace dil
