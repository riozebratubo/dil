// dil::audio encoders, and decoding a whole file at once.
//
//   encode_opus   PCM -> Ogg Opus (RFC 7845), on the vendored libopus.
//                 `dil_app(... AUDIO opus)`, which also lets Player, Clip and
//                 the elements play .opus files.
//   encode_mp3    PCM -> MP3 (MPEG-1/2 layer III, no ID3), on the vendored
//                 shine encoder (LGPL-2.0). `dil_app(... AUDIO mp3enc)`.
//   decode_all    any file this build decodes -> PCM, in one call.
//
// PCM is interleaved float in [-1, 1]. Both encoders resample to a rate their
// codec takes (dil::audio's windowed-sinc resampler) and mix down or up to the
// channels asked for. Any thread; nothing here touches the audio device.
#pragma once

#include "dil/audio/dil_audio.h"

#include <cstddef>
#include <string>
#include <vector>

namespace dil {
namespace audio {

struct OpusOptions
{
    int  bitrate     = 24000;   // bits per second
    int  channels    = 1;       // 1 or 2, what the file holds
    int  coding_rate = 16000;   // 8000, 12000, 16000, 24000 or 48000: what the input is resampled to,
                                // and the bandwidth the encoder keeps (16000 is wideband speech)
    bool voice       = true;    // OPUS_APPLICATION_VOIP, else _AUDIO
    int  complexity  = 10;      // 0..10
};

// Ogg Opus bytes for `frames` frames of `channels`-channel PCM at `rate`.
// False, with `error`, when the build has no Opus or the encoder refused.
bool encode_opus(const float* pcm, size_t frames, int rate, int channels, const OpusOptions& options,
                 std::string& ogg, std::string& error);

struct Mp3Options
{
    int bitrate_kbps = 32;      // as MPEG allows for the rate: 32 is a good voice rate at 16 kHz
    int channels     = 1;       // 1 or 2
    int sample_rate  = 16000;   // an MPEG rate: 8000..48000 (16000, 22050, 24000 are MPEG-2)
};

bool encode_mp3(const float* pcm, size_t frames, int rate, int channels, const Mp3Options& options,
                std::string& mp3, std::string& error);

// The whole of a sound, decoded: what Player plays, as one block.
bool decode_all(std::unique_ptr<Reader> source, std::vector<float>& pcm, int& rate, int& channels,
                std::string& error);

// `frames` frames of `channels`-channel PCM at `in_rate` as `out_channels` at
// `out_rate` (the same windowed-sinc resampler the mixer uses). Empty for a
// rate or a channel count below 1.
std::vector<float> convert(const float* pcm, size_t frames, int in_rate, int channels, int out_rate,
                           int out_channels);

} // namespace audio
} // namespace dil
