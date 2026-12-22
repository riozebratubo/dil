// DIL - a WAV writer and reader, DIL's own, next to dil_encode.h's PNG/JPEG.
//
//     dil::WavWriter w;
//     w.open("take.wav", 2, 48000, dil::WavSampleFormat::PCM16);
//     w.write(frames, frame_count);   // may be called more than once
//     w.close();                      // patches the RIFF/data sizes
//
//     auto bytes = dil::encode_wav(frames, frame_count, 2, 48000, dil::WavSampleFormat::PCM16);
//
// `encode_wav`/`write_wav_file` are `open()` + one `write()` + `close()`, for
// a caller holding the whole buffer already (a decoded loop track, say) with
// no streaming of its own to do. The streaming writer is the one both go
// through, so an app that downloads or renders audio incrementally can push
// each chunk straight to disk instead of holding the whole take in memory.
//
// PCM16/PCM24/PCM32F only (format tags 1 and 3 in the fmt chunk) -- nothing
// here needs ADPCM or another codec, and encoding one would belong beside
// whatever produces it, not in a generic writer. Samples are interleaved,
// little-endian, exactly as every other platform's PCM buffers are.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace dil {

enum class WavSampleFormat : uint8_t { PCM16, PCM24, PCM32F };

// Bytes per sample of one channel: 2, 3, 4.
int wav_bytes_per_sample(WavSampleFormat format);

// A streaming writer: `open()` writes a placeholder header, `write()` appends
// already-interleaved sample bytes any number of times, `close()` seeks back
// and patches the RIFF and data chunk sizes now that the total is known.
// Move-only (owns a FILE*); the destructor closes if still open.
class WavWriter
{
public:
    WavWriter() = default;
    ~WavWriter();
    WavWriter(const WavWriter&)            = delete;
    WavWriter& operator=(const WavWriter&) = delete;
    WavWriter(WavWriter&& other) noexcept;
    WavWriter& operator=(WavWriter&& other) noexcept;

    bool open(const std::string& path, int channels, int sample_rate, WavSampleFormat format);
    // `frames` is a frame count; `data` holds frames * channels *
    // wav_bytes_per_sample(format) bytes, already in the writer's own format.
    bool write(const void* data, size_t frames);
    bool is_open() const { return f_ != nullptr; }
    // Patches the header and closes the file. Safe to call more than once,
    // and called by the destructor if the caller does not. False when the
    // header could not be patched or the file not flushed (a full disk):
    // the file is then not a WAV to trust. write() refuses what would take
    // the data past 4 GB, which a RIFF size cannot say.
    bool close();

private:
    FILE*           f_           = nullptr;
    int             channels_    = 0;
    int             sample_rate_ = 0;
    WavSampleFormat format_      = WavSampleFormat::PCM16;
    uint64_t        data_bytes_  = 0;
};

// One call: an interleaved buffer wrapped in a WAV file image, in memory.
std::vector<uint8_t> encode_wav(const void* data, size_t frames, int channels, int sample_rate,
                                 WavSampleFormat format);

// The same, written straight to a file. False on a write failure (the path
// cannot be created, or the disk is full).
bool write_wav_file(const std::string& path, const void* data, size_t frames, int channels,
                     int sample_rate, WavSampleFormat format);

// --- reader ------------------------------------------------------------------

struct WavInfo
{
    bool            ok          = false;
    int             channels    = 0;
    int             sample_rate = 0;
    WavSampleFormat format      = WavSampleFormat::PCM16;
    uint64_t        frame_count = 0;
};

// Parses the RIFF/WAVE/fmt /data chunks, skipping any other chunk in
// between (as a real recorder's LIST/JUNK/fact chunks do). PCM (format tag 1,
// 8/16/24/32-bit) and IEEE float (tag 3, 32-bit) are recognised, plainly or
// as WAVE_FORMAT_EXTENSIBLE (0xFFFE, whose subformat says which -- what most
// 24-bit, float and multichannel files are written as); anything else, or a
// file that is not RIFF/WAVE at all, answers `!ok`. A chunk claiming more
// than the file holds is taken as what is there. `format` is what
// read_wav_pcm() hands back: 8-bit PCM comes back as PCM16, and 32-bit
// integer PCM (24 valid bits in a 32-bit container too) as PCM32F.
// The _file variants read only the headers, and the data chunk when asked
// for it, so a recording of any size up to RIFF's 4 GB can be read.
WavInfo read_wav_info(const uint8_t* bytes, size_t size);
WavInfo read_wav_info_file(const std::string& path);

// The `data` chunk's whole frames, as stored for PCM16/PCM24/PCM32F files
// and widened for 8-bit and 32-bit integer ones (see above). Empty, with
// `info->ok` false, on a file this reader does not recognise.
std::vector<uint8_t> read_wav_pcm(const uint8_t* bytes, size_t size, WavInfo* info = nullptr);
std::vector<uint8_t> read_wav_pcm_file(const std::string& path, WavInfo* info = nullptr);

} // namespace dil
