#include "dil/runtime/dil_wav.h"

// open_local(): a UTF-8 path on Windows too (an AudioRecorder's outputLocation
// under a non-ASCII user name; std::fopen read it in the code page).
#include "dil/runtime/dil_local_path.h"

#include <cstring>

#include <sys/stat.h>
#include <sys/types.h>

namespace dil {

namespace {

void put_u16(std::vector<uint8_t>& b, uint16_t v)
{
    b.push_back(uint8_t(v & 0xFF));
    b.push_back(uint8_t((v >> 8) & 0xFF));
}
void put_u32(std::vector<uint8_t>& b, uint32_t v)
{
    b.push_back(uint8_t(v & 0xFF));
    b.push_back(uint8_t((v >> 8) & 0xFF));
    b.push_back(uint8_t((v >> 16) & 0xFF));
    b.push_back(uint8_t((v >> 24) & 0xFF));
}
uint16_t read_u16(const uint8_t* p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
uint32_t read_u32(const uint8_t* p)
{
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

constexpr uint16_t kFormatPcm        = 1;
constexpr uint16_t kFormatFloat      = 3;
constexpr uint16_t kFormatExtensible = 0xFFFE;

// The most data a RIFF file can describe: its size field (36 + data + the pad
// byte) is 32 bits.
constexpr uint64_t kMaxData = 0xFFFFFFFFull - 36 - 1;

// KSDATAFORMAT_SUBTYPE_PCM / _IEEE_FLOAT past their first two bytes, which
// are the plain format tag.
const uint8_t kSubtypeTail[14] = { 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80,
                                   0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 };

// What the chunk walk found: the fmt chunk's fields and the data chunk's
// place. Every bound is checked by subtraction, so a chunk size near 4 GB
// cannot wrap a 32-bit size_t past the end of the file (it did on armv7:
// review 2026-11-02h).
// Places and sizes are 64-bit: a file on disk is walked through the same
// fields, and a WAV of up to 4 GB is past a 32-bit size_t (armv7) and past
// ftell()'s long on Windows.
struct Chunks
{
    uint16_t format_tag      = 0;
    uint16_t channels        = 0;
    uint32_t sample_rate     = 0;
    uint16_t bits_per_sample = 0;
    bool     have_fmt        = false;
    uint64_t data_at         = 0;
    uint64_t data_bytes      = 0;
    bool     have_data       = false;
};

// The fmt chunk's body, `n` bytes of it (at least 16).
void read_fmt(const uint8_t* body, size_t n, Chunks& c)
{
    c.format_tag      = read_u16(body);
    c.channels        = read_u16(body + 2);
    c.sample_rate     = read_u32(body + 4);
    c.bits_per_sample = read_u16(body + 14);
    c.have_fmt        = true;
    // WAVE_FORMAT_EXTENSIBLE: cbSize 22, then valid bits, the channel
    // mask and the subformat GUID, whose first two bytes are the tag.
    if (c.format_tag == kFormatExtensible)
        c.format_tag = n >= 40 && std::memcmp(body + 26, kSubtypeTail, 14) == 0 ? read_u16(body + 24) : 0;
}

bool walk(const uint8_t* bytes, size_t size, Chunks& c)
{
    if (!bytes || size < 12 || std::memcmp(bytes, "RIFF", 4) != 0 || std::memcmp(bytes + 8, "WAVE", 4) != 0)
        return false;
    size_t pos = 12;
    while (size - pos >= 8)
    {
        const uint8_t* id   = bytes + pos;
        const size_t   body = pos + 8;
        size_t         n    = read_u32(bytes + pos + 4);
        if (n > size - body)
            n = size - body;   // a truncated last chunk: take what is there

        if (std::memcmp(id, "fmt ", 4) == 0 && n >= 16)
            read_fmt(bytes + body, n, c);
        else if (std::memcmp(id, "data", 4) == 0 && !c.have_data)
        {
            c.data_at    = body;
            c.data_bytes = n;
            c.have_data  = true;
        }
        // Chunks are word-aligned; past the end, the walk is over.
        const size_t step = n + (n & 1);
        if (step >= size - body)
            break;
        pos = body + step;
    }
    return true;
}

// ---- a file on disk, walked without reading what its chunks hold ------------

uint64_t file_size(FILE* f)
{
#if defined(_WIN32)
    struct _stat64 st;
    if (_fstat64(_fileno(f), &st) != 0 || st.st_size < 0)
        return 0;
    return (uint64_t)st.st_size;
#else
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || st.st_size < 0)
        return 0;
    return (uint64_t)st.st_size;
#endif
}

// To byte `at` from the file's start. Past 2 GB without a 64-bit fseek: in
// steps a long holds.
bool seek_to(FILE* f, uint64_t at)
{
#if defined(_WIN32)
    return _fseeki64(f, (long long)at, SEEK_SET) == 0;
#else
    if (std::fseek(f, 0, SEEK_SET) != 0)
        return false;
    while (at > 0)
    {
        const long step = at > 0x40000000u ? 0x40000000L : (long)at;
        if (std::fseek(f, step, SEEK_CUR) != 0)
            return false;
        at -= (uint64_t)step;
    }
    return true;
#endif
}

bool read_at(FILE* f, uint64_t at, void* into, size_t n)
{
    return seek_to(f, at) && std::fread(into, 1, n, f) == n;
}

// walk() over a file: only the headers and the fmt chunk are read
// (review 2026-11-21c: the whole file was read to answer what its header says).
bool walk_file(FILE* f, Chunks& c)
{
    const uint64_t size = file_size(f);
    uint8_t        head[12];
    if (size < 12 || !read_at(f, 0, head, 12) || std::memcmp(head, "RIFF", 4) != 0 ||
        std::memcmp(head + 8, "WAVE", 4) != 0)
        return false;
    uint64_t pos = 12;
    while (size - pos >= 8)
    {
        uint8_t ch[8];
        if (!read_at(f, pos, ch, 8))
            break;
        const uint64_t body = pos + 8;
        uint64_t       n    = read_u32(ch + 4);
        if (n > size - body)
            n = size - body;

        if (std::memcmp(ch, "fmt ", 4) == 0 && n >= 16)
        {
            uint8_t      fmt[40] = {};
            const size_t take    = n < sizeof fmt ? (size_t)n : sizeof fmt;
            if (!read_at(f, body, fmt, take))
                return false;
            read_fmt(fmt, take, c);
        }
        else if (std::memcmp(ch, "data", 4) == 0 && !c.have_data)
        {
            c.data_at    = body;
            c.data_bytes = n;
            c.have_data  = true;
        }
        const uint64_t step = n + (n & 1);
        if (step >= size - body)
            break;
        pos = body + step;
    }
    return true;
}

// How the stored samples become what the reader hands back: as they are, or
// widened into one of the three formats the rest of DIL plays (review
// 2026-11-21c: 8-bit and 32-bit integer files were refused outright).
enum class Convert : uint8_t { None, U8ToPcm16, S32ToFloat };

struct WavLayout
{
    WavInfo  info;
    Convert  convert      = Convert::None;
    int      stored_bytes = 0;   // per sample, in the file
};

WavLayout layout_of(const Chunks& c)
{
    WavLayout l;
    if (!c.have_fmt || !c.have_data || c.channels == 0 || c.sample_rate == 0)
        return l;
    WavSampleFormat fmt;
    if (c.format_tag == kFormatPcm && c.bits_per_sample == 16)
        fmt = WavSampleFormat::PCM16;
    else if (c.format_tag == kFormatPcm && c.bits_per_sample == 24)
        fmt = WavSampleFormat::PCM24;
    else if (c.format_tag == kFormatFloat && c.bits_per_sample == 32)
        fmt = WavSampleFormat::PCM32F;
    else if (c.format_tag == kFormatPcm && c.bits_per_sample == 8)
        fmt = WavSampleFormat::PCM16, l.convert = Convert::U8ToPcm16;
    else if (c.format_tag == kFormatPcm && c.bits_per_sample == 32)
        // 32-bit integers, and 24 valid bits in a 32-bit container (an
        // EXTENSIBLE file's), whose low byte is zero: the same samples.
        fmt = WavSampleFormat::PCM32F, l.convert = Convert::S32ToFloat;
    else
        return l;   // an encoding this reader does not know
    l.stored_bytes       = c.bits_per_sample / 8;
    l.info.ok            = true;
    l.info.channels      = c.channels;
    l.info.sample_rate   = int(c.sample_rate);
    l.info.format        = fmt;
    l.info.frame_count   = c.data_bytes / (uint64_t)(c.channels * l.stored_bytes);
    return l;
}

// The data chunk's bytes as the reader hands them back: whole frames only.
std::vector<uint8_t> converted(const uint8_t* p, uint64_t frames, int channels, const WavLayout& l)
{
    const size_t samples = (size_t)(frames * (uint64_t)channels);
    switch (l.convert)
    {
    case Convert::None:
        return std::vector<uint8_t>(p, p + samples * (size_t)l.stored_bytes);
    case Convert::U8ToPcm16:
    {
        std::vector<uint8_t> out(samples * 2);
        for (size_t i = 0; i < samples; ++i)
        {
            const int16_t v = (int16_t)(((int)p[i] - 128) * 256);
            out[2 * i]      = uint8_t((uint16_t)v & 0xFF);
            out[2 * i + 1]  = uint8_t((uint16_t)v >> 8);
        }
        return out;
    }
    case Convert::S32ToFloat:
    {
        std::vector<uint8_t> out(samples * 4);
        for (size_t i = 0; i < samples; ++i)
        {
            const int32_t v = (int32_t)read_u32(p + 4 * i);
            const float   s = (float)v / 2147483648.0f;
            std::memcpy(&out[4 * i], &s, 4);   // little-endian hosts, as every DIL target is
        }
        return out;
    }
    }
    return {};
}

} // namespace

int wav_bytes_per_sample(WavSampleFormat format)
{
    switch (format)
    {
        case WavSampleFormat::PCM16:  return 2;
        case WavSampleFormat::PCM24:  return 3;
        case WavSampleFormat::PCM32F: return 4;
    }
    return 2;
}

WavWriter::~WavWriter() { close(); }

WavWriter::WavWriter(WavWriter&& other) noexcept
    : f_(other.f_), channels_(other.channels_), sample_rate_(other.sample_rate_),
      format_(other.format_), data_bytes_(other.data_bytes_)
{
    other.f_ = nullptr;
}

WavWriter& WavWriter::operator=(WavWriter&& other) noexcept
{
    if (this != &other)
    {
        close();
        f_           = other.f_;
        channels_    = other.channels_;
        sample_rate_ = other.sample_rate_;
        format_      = other.format_;
        data_bytes_  = other.data_bytes_;
        other.f_     = nullptr;
    }
    return *this;
}

bool WavWriter::open(const std::string& path, int channels, int sample_rate, WavSampleFormat format)
{
    close();
    if (channels < 1 || sample_rate <= 0)
        return false;
    FILE* f = dil::open_local(path, "wb");
    if (!f)
        return false;

    channels_    = channels;
    sample_rate_ = sample_rate;
    format_      = format;
    data_bytes_  = 0;

    const int      bytes_per_sample = wav_bytes_per_sample(format);
    const uint16_t block_align      = uint16_t(channels * bytes_per_sample);
    const uint32_t byte_rate        = uint32_t(sample_rate) * block_align;
    const uint16_t bits_per_sample  = uint16_t(bytes_per_sample * 8);
    const uint16_t format_tag       = format == WavSampleFormat::PCM32F ? kFormatFloat : kFormatPcm;

    std::vector<uint8_t> header;
    header.reserve(44);
    header.insert(header.end(), { 'R', 'I', 'F', 'F' });
    put_u32(header, 36); // patched at close()
    header.insert(header.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    put_u32(header, 16);
    put_u16(header, format_tag);
    put_u16(header, uint16_t(channels));
    put_u32(header, uint32_t(sample_rate));
    put_u32(header, byte_rate);
    put_u16(header, block_align);
    put_u16(header, bits_per_sample);
    header.insert(header.end(), { 'd', 'a', 't', 'a' });
    put_u32(header, 0); // patched at close()

    if (std::fwrite(header.data(), 1, header.size(), f) != header.size())
    {
        std::fclose(f);
        return false;
    }
    f_ = f;
    return true;
}

bool WavWriter::write(const void* data, size_t frames)
{
    if (!f_ || frames == 0)
        return f_ != nullptr;
    const uint64_t per   = (uint64_t)channels_ * (uint64_t)wav_bytes_per_sample(format_);
    if ((uint64_t)frames > (kMaxData - data_bytes_) / per)
        return false;   // past what a RIFF size can say
    const size_t bytes = (size_t)(frames * per);
    if (std::fwrite(data, 1, bytes, f_) != bytes)
        return false;
    data_bytes_ += bytes;
    return true;
}

bool WavWriter::close()
{
    if (!f_)
        return true;
    // An odd data chunk is followed by a pad byte, which the RIFF size counts
    // and the data size does not (24-bit mono, an odd number of frames).
    bool         ok  = true;
    const size_t pad = (size_t)(data_bytes_ & 1);
    if (pad)
        ok = std::fputc(0, f_) != EOF;
    // Patch the RIFF size (36 + data + pad) and the data chunk size now that
    // the total is known -- both were written as placeholders in open().
    std::vector<uint8_t> sz;
    put_u32(sz, uint32_t(36 + data_bytes_ + pad));
    ok = ok && std::fseek(f_, 4, SEEK_SET) == 0 && std::fwrite(sz.data(), 1, 4, f_) == 4;
    sz.clear();
    put_u32(sz, uint32_t(data_bytes_));
    ok = ok && std::fseek(f_, 40, SEEK_SET) == 0 && std::fwrite(sz.data(), 1, 4, f_) == 4;
    ok = (std::fclose(f_) == 0) && ok;
    f_ = nullptr;
    return ok;
}

std::vector<uint8_t> encode_wav(const void* data, size_t frames, int channels, int sample_rate,
                                 WavSampleFormat format)
{
    if (channels < 1 || sample_rate <= 0)
        return {};
    const int      bytes_per_sample = wav_bytes_per_sample(format);
    const uint64_t per              = (uint64_t)channels * (uint64_t)bytes_per_sample;
    if ((uint64_t)frames > kMaxData / per || (uint64_t)frames * per > (uint64_t)SIZE_MAX - 45)
        return {};
    const size_t data_bytes = (size_t)(frames * per);
    const size_t pad        = data_bytes & 1;

    std::vector<uint8_t> out;
    out.reserve(44 + data_bytes + pad);
    out.insert(out.end(), { 'R', 'I', 'F', 'F' });
    put_u32(out, uint32_t(36 + data_bytes + pad));
    out.insert(out.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    put_u32(out, 16);
    put_u16(out, format == WavSampleFormat::PCM32F ? kFormatFloat : kFormatPcm);
    put_u16(out, uint16_t(channels));
    put_u32(out, uint32_t(sample_rate));
    put_u32(out, uint32_t(sample_rate) * channels * bytes_per_sample);
    put_u16(out, uint16_t(channels * bytes_per_sample));
    put_u16(out, uint16_t(bytes_per_sample * 8));
    out.insert(out.end(), { 'd', 'a', 't', 'a' });
    put_u32(out, uint32_t(data_bytes));
    if (data_bytes > 0)
    {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        out.insert(out.end(), p, p + data_bytes);
    }
    if (pad)
        out.push_back(0);
    return out;
}

bool write_wav_file(const std::string& path, const void* data, size_t frames, int channels,
                     int sample_rate, WavSampleFormat format)
{
    WavWriter w;
    if (!w.open(path, channels, sample_rate, format))
        return false;
    const bool ok = w.write(data, frames);
    return w.close() && ok;
}

WavInfo read_wav_info(const uint8_t* bytes, size_t size)
{
    Chunks c;
    if (!walk(bytes, size, c))
        return WavInfo();
    return layout_of(c).info;
}

std::vector<uint8_t> read_wav_pcm(const uint8_t* bytes, size_t size, WavInfo* out_info)
{
    Chunks          c;
    const WavLayout l = walk(bytes, size, c) ? layout_of(c) : WavLayout();
    if (out_info)
        *out_info = l.info;
    if (!l.info.ok)
        return {};
    return converted(bytes + (size_t)c.data_at, l.info.frame_count, l.info.channels, l);
}

WavInfo read_wav_info_file(const std::string& path)
{
    FILE* f = dil::open_local(path, "rb");
    if (!f)
        return WavInfo();
    Chunks     c;
    const bool ok = walk_file(f, c);
    std::fclose(f);
    return ok ? layout_of(c).info : WavInfo();
}

std::vector<uint8_t> read_wav_pcm_file(const std::string& path, WavInfo* out_info)
{
    if (out_info)
        *out_info = WavInfo();
    FILE* f = dil::open_local(path, "rb");
    if (!f)
        return {};
    // Only the data chunk is read, and only once: the whole file was read,
    // and then copied out of (review 2026-11-21c).
    Chunks          c;
    const WavLayout l = walk_file(f, c) ? layout_of(c) : WavLayout();
    const uint64_t  bytes =
        l.info.ok ? l.info.frame_count * (uint64_t)l.info.channels * (uint64_t)l.stored_bytes : 0;
    std::vector<uint8_t> raw;
    bool                 ok = l.info.ok && bytes <= (uint64_t)SIZE_MAX;
    if (ok && bytes > 0)
    {
        raw.resize((size_t)bytes);
        ok = read_at(f, c.data_at, raw.data(), raw.size());
    }
    std::fclose(f);
    if (!ok)
        return {};
    if (out_info)
        *out_info = l.info;
    if (l.convert == Convert::None)
        return raw;
    return converted(raw.data(), l.info.frame_count, l.info.channels, l);
}

} // namespace dil
